#include "ble_service.h"
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <esp_bt.h>
#include <sys/time.h>
#include <time.h>
#include <vector>

static BLEServer*         gServer     = nullptr;
static BLECharacteristic* gCharCmd    = nullptr;
static BLECharacteristic* gCharStatus = nullptr;
static BLECharacteristic* gCharImg    = nullptr;
static BleService*        gOwner      = nullptr;

static constexpr size_t EXPECTED_IMG_BYTES = (size_t)SCREEN_W * SCREEN_H * 2; // 115200

class KeychainServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) override {
    (void)pServer;
    if (gOwner) gOwner->onBleConnect();
  }
  void onDisconnect(BLEServer* pServer) override {
    (void)pServer;
    if (gOwner) gOwner->onBleDisconnect();
  }
};

class CmdCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* pChar) override {
    if (!gOwner) return;
#if defined(ESP_ARDUINO_VERSION) && (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
    const uint8_t* data = pChar->getData();
    size_t len = pChar->getLength();
    if (data && len > 0) gOwner->enqueueCommand((const char*)data, len);
#else
    std::string rx = pChar->getValue();
    if (!rx.empty()) gOwner->enqueueCommand(rx.data(), rx.length());
#endif
  }
};

class ImgCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* pChar) override {
    if (!gOwner) return;
#if defined(ESP_ARDUINO_VERSION) && (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
    const uint8_t* data = pChar->getData();
    size_t len = pChar->getLength();
#else
    std::string rx = pChar->getValue();
    const uint8_t* data = (const uint8_t*)rx.data();
    size_t len = rx.length();
#endif
    if (data && len > 0) {
      gOwner->handleImagePacket(data, len);
    }
  }
};

void BleService::begin(UiState* uiState, PortalSettings* settings) {
  _ui = uiState;
  _settings = settings;
  gOwner = this;

  if (!_imgQueue) {
    _imgQueue = (ImgPkt*)calloc(IMG_QUEUE_CAP, sizeof(ImgPkt));
  }
  if (!_stageBuf) {
    _stageBuf = (uint8_t*)malloc(STAGE_BUF_SIZE);
  }

  _fsMounted = LittleFS.begin(true);
  if (!_fsMounted) {
    LittleFS.format();
    _fsMounted = LittleFS.begin(true);
  }
  if (_fsMounted) {
    if (!LittleFS.exists("/imgs")) LittleFS.mkdir("/imgs");
    refreshGalleryList();
  }

  BLEDevice::init(BLE_DEVICE_NAME);
  BLEDevice::setMTU(517);

  // Moderate BLE TX power (+3 dBm) prevents current-spike brownouts on LiPo/USB
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, ESP_PWR_LVL_P3);
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, ESP_PWR_LVL_P3);
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_CONN_HDL0, ESP_PWR_LVL_P3);

  gServer = BLEDevice::createServer();
  gServer->setCallbacks(new KeychainServerCallbacks());

  BLEService* svc = gServer->createService(BLE_SERVICE_UUID);

  gCharCmd = svc->createCharacteristic(
    BLE_CHAR_CMD_UUID,
    BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
  );
  gCharCmd->setCallbacks(new CmdCallbacks());

  gCharStatus = svc->createCharacteristic(
    BLE_CHAR_STATUS_UUID,
    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
  );
  gCharStatus->addDescriptor(new BLE2902());

  gCharImg = svc->createCharacteristic(
    BLE_CHAR_IMG_UUID,
    BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
  );
  gCharImg->setCallbacks(new ImgCallbacks());

  String initialJson = buildStatusJson();
  gCharStatus->setValue(initialJson.c_str());

  svc->start();

  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(BLE_SERVICE_UUID);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  adv->setMaxPreferred(0x12);
  BLEDevice::startAdvertising();

  _started = true;
  Serial.printf("[BLE] Advertising as '%s' (freeHeap=%u)\n", BLE_DEVICE_NAME, (unsigned)ESP.getFreeHeap());
}

void BleService::stop() {
  if (!_started) return;
  BLEDevice::deinit(false);
  _started = false;
  _connected = false;
  if (_ui) _ui->bleConnected = false;
}

void BleService::onBleConnect() {
  _connected = true;
  if (_ui) _ui->bleConnected = true;
  _needStatusNotify = true;
}

void BleService::onBleDisconnect() {
  _connected = false;
  if (_ui) _ui->bleConnected = false;
  _uploadingUntilMs = 0;
  _receivedSize = 0;
  _stageLen = 0;
  portENTER_CRITICAL(&_imgMux);
  _imgHead = 0;
  _imgTail = 0;
  portEXIT_CRITICAL(&_imgMux);
  BLEDevice::startAdvertising();
}

void BleService::enqueueCommand(const char* cmd, size_t len) {
  if (!cmd || len == 0) return;
  size_t copyLen = len < (CMD_MAX_LEN - 1) ? len : (CMD_MAX_LEN - 1);

  portENTER_CRITICAL(&_cmdMux);
  int next = (_cmdTail + 1) % CMD_QUEUE_CAP;
  if (next != _cmdHead) {
    memcpy(_cmdQueue[_cmdTail], cmd, copyLen);
    _cmdQueue[_cmdTail][copyLen] = '\0';
    _cmdTail = next;
  }
  portEXIT_CRITICAL(&_cmdMux);
}

void BleService::update(uint32_t nowMs) {
  // 1. Drain fixed-buffer command queue safely on Core 1
  while (true) {
    char buf[CMD_MAX_LEN];
    portENTER_CRITICAL(&_cmdMux);
    bool empty = (_cmdHead == _cmdTail);
    if (!empty) {
      memcpy(buf, _cmdQueue[_cmdHead], CMD_MAX_LEN);
      _cmdHead = (_cmdHead + 1) % CMD_QUEUE_CAP;
    }
    portEXIT_CRITICAL(&_cmdMux);
    if (empty) break;
    processCommand(String(buf));
  }

  // 2. Drain image packet queue safely on Core 1
  int processed = 0;
  while (processed < 12) {
    ImgPkt pkt;
    portENTER_CRITICAL(&_imgMux);
    bool empty = (_imgHead == _imgTail);
    if (!empty) {
      pkt = _imgQueue[_imgHead];
      _imgHead = (_imgHead + 1) % IMG_QUEUE_CAP;
    }
    portEXIT_CRITICAL(&_imgMux);
    if (empty) break;
    processImagePacket(pkt.data, pkt.len);
    processed++;
  }

  // Close stale upload file if phone disconnected mid-transfer
  if (!_connected && _uploadFile) {
    _uploadFile.close();
    if (!_uploadPath.isEmpty()) LittleFS.remove(_uploadPath);
    _uploadPath = "";
    _stageLen = 0;
  }

  if (_needImageRefresh) {
    _needImageRefresh = false;
    refreshGalleryList();
    if (!_uploadPath.isEmpty()) {
      File dir = LittleFS.open("/imgs");
      int16_t idx = 0;
      if (dir && dir.isDirectory()) {
        File entry = dir.openNextFile();
        while (entry) {
          if (!entry.isDirectory()) {
            String n = String(entry.name());
            int slash = n.lastIndexOf('/');
            if (slash >= 0) n = n.substring(slash + 1);
            if (("/imgs/" + n) == _uploadPath) {
              entry.close();
              break;
            }
            if (n.endsWith(".rgb565")) idx++;
          }
          entry = dir.openNextFile();
        }
        dir.close();
      }
      selectGalleryIndex(idx);
      _uploadPath = "";
    }
    _ui->mode = MODE_GALLERY;
    _ui->imageOverlayUntilMs = nowMs + 2500;
    if (onImageChanged) onImageChanged();
    _needStatusNotify = true;
  }

  if (_connected && (_needStatusNotify || (nowMs - _lastNotifyMs > 3000))) {
    if (!isUploading()) {
      _needStatusNotify = false;
      _lastNotifyMs = nowMs;
      notifyStatus();
    }
  }
}

void BleService::notifyStatus() {
  if (!gCharStatus) return;
  String json = buildStatusJson();
  gCharStatus->setValue(json.c_str());
  if (_connected) {
    gCharStatus->notify();
  }
}

void BleService::processCommand(const String& raw) {
  String cmd = raw;
  cmd.trim();
  Serial.printf("[BLE] CMD: %s\n", cmd.c_str());

  if (cmd.startsWith("TIME:")) {
    time_t ep = (time_t)strtoull(cmd.substring(5).c_str(), nullptr, 10);
    if (ep > 1700000000) {
      setenv("TZ", TIMEZONE_POSIX, 1);
      tzset();
      struct timeval tv = { .tv_sec = ep, .tv_usec = 0 };
      settimeofday(&tv, nullptr);
      _ui->timeSynced = true;
      if (onSettingsChanged) onSettingsChanged();
    }
  } else if (cmd.startsWith("MODE:")) {
    int m = cmd.substring(5).toInt();
    if (m >= 0 && m < MODE_COUNT) {
      _ui->mode = (KeychainMode)m;
      if (_ui->mode == MODE_GALLERY) {
        _ui->imageDirty = true;
        _ui->imageOverlayUntilMs = millis() + 2000;
      }
      if (onSettingsChanged) onSettingsChanged();
    }
  } else if (cmd.startsWith("CLOCK:")) {
    int c = cmd.substring(6).toInt();
    _settings->clockStyle = (uint8_t)(constrain(c, 0, 4));
    _ui->clockStyle = _settings->clockStyle;
    _ui->mode = MODE_CLOCK;
    if (onSettingsChanged) onSettingsChanged();
  } else if (cmd.startsWith("CUSTOM_CLK:")) {
    // CUSTOM_CLK:layout,color565,ring,12h,date,steps,secs,useBg
    int lay = 0, ring = 2, i12 = 0, sDate = 1, sStp = 1, sSec = 1, uBg = 0;
    unsigned int col = 0x07FF;
    if (sscanf(cmd.substring(11).c_str(), "%d,%u,%d,%d,%d,%d,%d,%d",
               &lay, &col, &ring, &i12, &sDate, &sStp, &sSec, &uBg) >= 3) {
      _settings->customClock.layout      = (uint8_t)constrain(lay, 0, 2);
      _settings->customClock.accent565   = (uint16_t)(col & 0xFFFF);
      _settings->customClock.ringStyle   = (uint8_t)constrain(ring, 0, 3);
      _settings->customClock.is12h       = (i12 != 0);
      _settings->customClock.showDate    = (sDate != 0);
      _settings->customClock.showSteps   = (sStp != 0);
      _settings->customClock.showSeconds = (sSec != 0);
      _settings->customClock.useBgImage  = (uBg != 0);
      _settings->clockStyle = 4;
      _settings->use12h = _settings->customClock.is12h;
      _ui->customClock = _settings->customClock;
      _ui->use12h      = _settings->use12h;
      _ui->clockStyle  = 4;
      _ui->mode        = MODE_CLOCK;
      if (onSettingsChanged) onSettingsChanged();
    }
  } else if (cmd.startsWith("FMT:")) {
    int f = cmd.substring(4).toInt();
    bool is12 = (f == 12 || f == 1);
    _settings->use12h = is12;
    _settings->customClock.is12h = is12;
    _ui->use12h = is12;
    _ui->customClock.is12h = is12;
    if (onSettingsChanged) onSettingsChanged();
  } else if (cmd.startsWith("SW:")) {
    String sub = cmd.substring(3);
    _ui->mode = MODE_STOPWATCH;
    if (sub == "MODE") {
      _ui->timerMode = false;
      _ui->timerDone = false;
    } else if (sub == "START") {
      _ui->timerDone = false;
      _ui->swRunning = true;
      _ui->swLastTickMs = millis();
    } else if (sub == "PAUSE") {
      _ui->swRunning = false;
    } else if (sub == "RESET") {
      _ui->swRunning = false;
      _ui->timerDone = false;
      if (_ui->timerMode) _ui->timerLeftMs = _ui->timerSetMs;
      else _ui->swElapsedMs = 0;
    } else if (sub == "TOGGLE") {
      if (_ui->timerDone) {
        _ui->timerDone = false;
        _ui->timerLeftMs = _ui->timerSetMs;
        _ui->swRunning = false;
      } else {
        _ui->swRunning = !_ui->swRunning;
        _ui->swLastTickMs = millis();
      }
    }
  } else if (cmd.startsWith("TIMER:")) {
    uint32_t secs = (uint32_t)cmd.substring(6).toInt();
    if (secs >= 5 && secs <= 3600) {
      _ui->mode = MODE_STOPWATCH;
      _ui->timerMode = true;
      _ui->timerDone = false;
      _ui->timerSetMs = secs * 1000UL;
      _ui->timerLeftMs = _ui->timerSetMs;
      _ui->swRunning = true;
      _ui->swLastTickMs = millis();
    }
  } else if (cmd.startsWith("ALERT:")) {
    String payload = cmd.substring(6);
    int bar = payload.indexOf('|');
    _ui->alertTitle = (bar >= 0) ? payload.substring(0, bar) : String("ALERT");
    _ui->alertBody  = (bar >= 0) ? payload.substring(bar + 1) : payload;
    _ui->findWatchFlash = false;
    _ui->alertUntilMs = millis() + 6000;
  } else if (cmd == "FIND_WATCH") {
    _ui->alertTitle = "DESK BOT";
    _ui->alertBody  = "I am here!";
    _ui->findWatchFlash = true;
    _ui->alertUntilMs = millis() + 8000;
  } else if (cmd == "DISMISS_ALERT") {
    _ui->alertUntilMs = 0;
    _ui->findWatchFlash = false;
    _ui->timerDone = false;
  } else if (cmd.startsWith("MOOD:")) {
    int v = cmd.substring(5).toInt();
    _ui->mode = MODE_PET;
    _ui->mood = (PetMood)constrain(v, 0, 4);
    _ui->moodUntilMs = millis() + 3500;
  } else if (cmd.startsWith("GOAL:")) {
    uint32_t g = (uint32_t)cmd.substring(5).toInt();
    if (g >= 100 && g <= 100000) {
      _settings->stepGoal = g;
      _ui->stepGoal = g;
      if (onSettingsChanged) onSettingsChanged();
    }
  } else if (cmd == "RESET_STEPS") {
    if (onResetSteps) onResetSteps();
  } else if (cmd == "CHARGE_MODE" || cmd == "SLEEP_NOW") {
    if (onChargingSleepRequested) onChargingSleepRequested();
    return;
  } else if (cmd.startsWith("SHOW:")) {
    int idx = cmd.substring(5).toInt();
    selectGalleryIndex((int16_t)idx);
    _ui->mode = MODE_GALLERY;
    _ui->imageOverlayUntilMs = millis() + 2000;
    if (onImageChanged) onImageChanged();
  } else if (cmd.startsWith("BG:")) {
    int idx = cmd.substring(3).toInt();
    selectGalleryIndex((int16_t)idx);
    if (onImageChanged) onImageChanged();
  } else if (cmd.startsWith("DEL:")) {
    String clean = sanitizeFilename(cmd.substring(4));
    String path = "/imgs/" + clean;
    if (LittleFS.exists(path)) LittleFS.remove(path);
    refreshGalleryList();
    if (onImageChanged) onImageChanged();
  }

  _needStatusNotify = true;
}

void BleService::handleImagePacket(const uint8_t* data, size_t len) {
  if (!_imgQueue || len == 0 || len > sizeof(ImgPkt::data)) return;
  _uploadingUntilMs = millis() + 4000;

  portENTER_CRITICAL(&_imgMux);
  int next = (_imgTail + 1) % IMG_QUEUE_CAP;
  if (next != _imgHead) {
    _imgQueue[_imgTail].len = (uint16_t)len;
    memcpy(_imgQueue[_imgTail].data, data, len);
    _imgTail = next;
  }
  portEXIT_CRITICAL(&_imgMux);
}

void BleService::processImagePacket(const uint8_t* data, size_t len) {
  if (!_fsMounted || !_stageBuf || len == 0) return;

  uint8_t pktType = data[0];
  _uploadingUntilMs = millis() + 4000;

  if (pktType == 0x01) {
    // START packet: [0x01][uint32_le totalBytes][ascii filename]
    if (len < 6) return;
    if (_uploadFile) _uploadFile.close();

    uint32_t total = (uint32_t)data[1]
                   | ((uint32_t)data[2] << 8)
                   | ((uint32_t)data[3] << 16)
                   | ((uint32_t)data[4] << 24);
    String rawName;
    for (size_t i = 5; i < len; i++) {
      if (data[i] == 0) break;
      rawName += (char)data[i];
    }
    String clean = sanitizeFilename(rawName);
    if (!clean.endsWith(".rgb565")) clean += ".rgb565";

    _uploadPath = "/imgs/" + clean;
    _expectedSize = total;
    _receivedSize = 0;
    _stageLen = 0;
    _uploadFile = LittleFS.open(_uploadPath, "w");
    Serial.printf("[BLE-IMG] Start %s (%u bytes)\n", _uploadPath.c_str(), (unsigned)total);
  } else if (pktType == 0x02) {
    // DATA packet -> accumulate in 4 KB staging buffer, flush aligned blocks to LittleFS
    if (!_uploadFile || len <= 1) return;
    const uint8_t* payload = data + 1;
    size_t rem = len - 1;
    while (rem > 0) {
      size_t space = STAGE_BUF_SIZE - _stageLen;
      size_t take = rem < space ? rem : space;
      memcpy(_stageBuf + _stageLen, payload, take);
      _stageLen += take;
      payload += take;
      rem -= take;
      _receivedSize += take;
      if (_stageLen == STAGE_BUF_SIZE) {
        _uploadFile.write(_stageBuf, _stageLen);
        _stageLen = 0;
        yield();
      }
    }
  } else if (pktType == 0x03) {
    // END packet -> flush remaining bytes & verify exact 115,200-byte size
    _uploadingUntilMs = 0;
    if (_uploadFile) {
      if (_stageLen > 0) {
        _uploadFile.write(_stageBuf, _stageLen);
        _stageLen = 0;
      }
      _uploadFile.close();
    }

    File chk = LittleFS.open(_uploadPath, "r");
    size_t finalSz = chk ? chk.size() : 0;
    if (chk) chk.close();

    Serial.printf("[BLE-IMG] End %s: file=%u / rx=%u / exp=%u\n",
                  _uploadPath.c_str(), (unsigned)finalSz, (unsigned)_receivedSize, (unsigned)_expectedSize);

    if (finalSz == EXPECTED_IMG_BYTES) {
      _needImageRefresh = true;
      return;
    }
    if (!_uploadPath.isEmpty()) LittleFS.remove(_uploadPath);
    _uploadPath = "";
    _needStatusNotify = true;
  }
}

String BleService::buildStatusJson() {
  String json = "{";
  json += "\"mode\":" + String((int)_ui->mode) + ",";
  json += "\"clock\":" + String((int)_ui->clockStyle) + ",";
  json += "\"fmt12\":" + String(_ui->use12h ? 1 : 0) + ",";
  uint32_t swMs = _ui->timerMode ? _ui->timerLeftMs : _ui->swElapsedMs;
  json += "\"swRun\":" + String(_ui->swRunning ? 1 : 0) + ",";
  json += "\"tMode\":" + String(_ui->timerMode ? 1 : 0) + ",";
  json += "\"swMs\":" + String(swMs) + ",";
  json += "\"tSet\":" + String(_ui->timerSetMs / 1000) + ",";
  json += "\"cclk\":\"" + String(_settings->customClock.layout) + ","
        + String(_settings->customClock.accent565) + ","
        + String(_settings->customClock.ringStyle) + ","
        + String(_settings->customClock.is12h ? 1 : 0) + ","
        + String(_settings->customClock.showDate ? 1 : 0) + ","
        + String(_settings->customClock.showSteps ? 1 : 0) + ","
        + String(_settings->customClock.showSeconds ? 1 : 0) + ","
        + String(_settings->customClock.useBgImage ? 1 : 0) + "\",";
  json += "\"steps\":" + String(_ui->steps) + ",";
  json += "\"goal\":" + String(_settings->stepGoal) + ",";
  json += "\"gIdx\":" + String(_ui->galleryIndex) + ",";
  json += "\"fsUsed\":" + String(LittleFS.usedBytes() / 1024) + ",";
  json += "\"fsTot\":" + String(LittleFS.totalBytes() / 1024) + ",";
  json += "\"imgs\":[";

  File dir = LittleFS.open("/imgs");
  bool first = true;
  if (dir && dir.isDirectory()) {
    File f = dir.openNextFile();
    while (f) {
      if (!f.isDirectory()) {
        String n = String(f.name());
        int slash = n.lastIndexOf('/');
        if (slash >= 0) n = n.substring(slash + 1);
        if (n.endsWith(".rgb565") && f.size() == EXPECTED_IMG_BYTES) {
          if (!first) json += ",";
          json += "\"" + n + "\"";
          first = false;
        }
      }
      f = dir.openNextFile();
    }
    dir.close();
  }
  json += "]}";
  return json;
}

String BleService::sanitizeFilename(const String& raw) {
  String out;
  for (size_t i = 0; i < raw.length() && out.length() < 24; i++) {
    char c = raw[i];
    if (isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.') {
      out += c;
    }
  }
  if (out.isEmpty() || out == "." || out == "..") out = "img.rgb565";
  return out;
}

void BleService::refreshGalleryList() {
  std::vector<String> files;
  std::vector<String> corrupt;
  File dir = LittleFS.open("/imgs");
  if (dir && dir.isDirectory()) {
    File f = dir.openNextFile();
    while (f) {
      if (!f.isDirectory()) {
        String name = String(f.name());
        int slash = name.lastIndexOf('/');
        if (slash >= 0) name = name.substring(slash + 1);
        if (name.endsWith(".rgb565")) {
          if (f.size() == EXPECTED_IMG_BYTES) {
            files.push_back(name);
          } else {
            corrupt.push_back("/imgs/" + name);
          }
        }
      }
      f = dir.openNextFile();
    }
    dir.close();
  }
  for (const String& bad : corrupt) {
    LittleFS.remove(bad);
  }

  _ui->galleryCount = (int16_t)files.size();
  if (_ui->galleryCount == 0) {
    _ui->galleryIndex = 0;
    _ui->currentImagePath = "";
    _ui->currentImageName = "";
  } else {
    if (_ui->galleryIndex >= _ui->galleryCount || _ui->galleryIndex < 0) {
      _ui->galleryIndex = 0;
    }
    _ui->currentImageName = files[_ui->galleryIndex];
    _ui->currentImagePath = "/imgs/" + _ui->currentImageName;
  }
  _ui->imageDirty = true;
}

void BleService::selectGalleryIndex(int16_t index) {
  std::vector<String> files;
  File dir = LittleFS.open("/imgs");
  if (dir && dir.isDirectory()) {
    File f = dir.openNextFile();
    while (f) {
      if (!f.isDirectory()) {
        String name = String(f.name());
        int slash = name.lastIndexOf('/');
        if (slash >= 0) name = name.substring(slash + 1);
        if (name.endsWith(".rgb565") && f.size() == EXPECTED_IMG_BYTES) {
          files.push_back(name);
        }
      }
      f = dir.openNextFile();
    }
    dir.close();
  }

  _ui->galleryCount = (int16_t)files.size();
  if (_ui->galleryCount == 0) {
    _ui->galleryIndex = 0;
    _ui->currentImagePath = "";
    _ui->currentImageName = "";
    return;
  }

  _ui->galleryIndex = ((index % _ui->galleryCount) + _ui->galleryCount) % _ui->galleryCount;
  _ui->currentImageName = files[_ui->galleryIndex];
  _ui->currentImagePath = "/imgs/" + _ui->currentImageName;
  _ui->imageDirty = true;
}
