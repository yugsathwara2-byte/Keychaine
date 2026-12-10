#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <functional>
#include "config.h"
#include "pet_ui.h"

struct PortalSettings {
  uint8_t brightness = DEFAULT_BRIGHTNESS;
  uint32_t stepGoal  = DEFAULT_STEP_GOAL;
  uint8_t clockStyle = 0;
  bool use12h        = false;
  CustomClockConfig customClock;
};

class BleService {
public:
  void begin(UiState* uiState, PortalSettings* settings);
  void update(uint32_t nowMs);
  void stop();

  bool isConnected() const { return _connected; }
  bool isUploading() const { return _uploadingUntilMs > millis(); }

  void refreshGalleryList();
  void selectGalleryIndex(int16_t index);
  void notifyStatus();

  // Internal hooks invoked by BLE callbacks (Core 0)
  void onBleConnect();
  void onBleDisconnect();
  void enqueueCommand(const char* cmd, size_t len);
  void handleImagePacket(const uint8_t* data, size_t len);

  std::function<void()> onSettingsChanged;
  std::function<void()> onResetSteps;
  std::function<void(uint8_t)> onBrightnessChanged;
  std::function<void()> onImageChanged;
  std::function<void()> onChargingSleepRequested;

private:
  void processCommand(const String& cmd);
  void processImagePacket(const uint8_t* data, size_t len);
  String buildStatusJson();
  String sanitizeFilename(const String& raw);

  UiState* _ui = nullptr;
  PortalSettings* _settings = nullptr;

  bool _started = false;
  bool _fsMounted = false;
  volatile bool _connected = false;
  volatile bool _needStatusNotify = false;
  volatile bool _needImageRefresh = false;
  volatile uint32_t _uploadingUntilMs = 0;
  uint32_t _lastNotifyMs = 0;

  // Fixed-size command queue (zero heap alloc inside critical sections)
  static constexpr int CMD_QUEUE_CAP = 8;
  static constexpr int CMD_MAX_LEN   = 80;
  char _cmdQueue[CMD_QUEUE_CAP][CMD_MAX_LEN] = {};
  volatile int _cmdHead = 0;
  volatile int _cmdTail = 0;
  portMUX_TYPE _cmdMux = portMUX_INITIALIZER_UNLOCKED;

  // Binary image packet ring buffer from BLE task (Core 0) -> loop() (Core 1)
  struct ImgPkt {
    uint16_t len;
    uint8_t  data[260];
  };
  static constexpr int IMG_QUEUE_CAP = 12;
  ImgPkt* _imgQueue = nullptr;
  volatile int _imgHead = 0;
  volatile int _imgTail = 0;
  portMUX_TYPE _imgMux = portMUX_INITIALIZER_UNLOCKED;

  // 4 KB RAM staging buffer (writes aligned 4 KB blocks to LittleFS on Core 1, saving >110 KB RAM)
  static constexpr size_t STAGE_BUF_SIZE = 4096;
  uint8_t* _stageBuf = nullptr;
  size_t   _stageLen = 0;
  File     _uploadFile;
  String   _uploadPath;
  size_t   _expectedSize = 0;
  size_t   _receivedSize = 0;
};
