#include <Arduino.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include <driver/rtc_io.h>
#include <sys/time.h>
#include <time.h>
#include "config.h"
#include "mpu6050_driver.h"
#include "pet_ui.h"
#include "ble_service.h"

// ============================================================
// RTC Memory (preserved across ESP32-S3 deep sleep)
// ============================================================
RTC_DATA_ATTR uint32_t rtcSteps       = 0;
RTC_DATA_ATTR uint8_t  rtcMode        = MODE_PET;
RTC_DATA_ATTR uint8_t  rtcClockStyle  = 0;
RTC_DATA_ATTR bool     rtcUse12h      = false;
RTC_DATA_ATTR CustomClockConfig rtcCustomClock;
RTC_DATA_ATTR int16_t  rtcGalleryIdx  = 0;
RTC_DATA_ATTR bool     rtcTimeSynced  = false;
RTC_DATA_ATTR uint32_t rtcBootMagic   = 0;

static constexpr uint32_t BOOT_MAGIC = 0x5A3C19F2;

// ============================================================
// Core Modules & State
// ============================================================
Mpu6050Driver  imu;
PetUi          ui;
BleService     ble;
Preferences    prefs;

UiState        uiState;
PortalSettings settings;

uint32_t lastActivityMs   = 0;
uint32_t lastFrameMs      = 0;
uint32_t lastStepSaved    = 0;
uint32_t lastTimeSavedMs  = 0;
uint32_t splashUntilMs    = 0;

// Button debounce / long-press tracking (GPIO0 BOOT button)
bool     btnWasDown       = false;
uint32_t btnDownMs        = 0;
bool     btnLongHandled   = false;
bool     btnChargeHandled = false;
bool     pendingChargeSleep = false;

// Touch Sensor / External Button tracking (D0 / GPIO1)
uint32_t touchBaseline    = 25000;
int      touchActiveLevel = HIGH;
bool     touchIsDown      = false;
uint8_t  touchDebCnt      = 0;
uint32_t touchDownMs      = 0;
bool     touchLongHandled = false;
bool     touchPendingTap  = false;
uint32_t touchLastTapMs   = 0;
uint32_t touchLastPollMs  = 0;
volatile bool touchIsrPulse = false;

void IRAM_ATTR onTouchPinIsr() {
  if (digitalRead(PIN_TOUCH_BTN) == touchActiveLevel) {
    touchIsrPulse = true;
  }
}

void saveToNvs() {
  prefs.begin("keychain", false);
  prefs.putUInt("steps", uiState.steps);
  prefs.putUInt("goal", settings.stepGoal);
  prefs.putUChar("bri", settings.brightness);
  prefs.putUChar("mode", (uint8_t)uiState.mode);
  prefs.putUChar("cstyle", settings.clockStyle);
  prefs.putBool("fmt12", settings.use12h);
  prefs.putBytes("cclk", &settings.customClock, sizeof(CustomClockConfig));
  prefs.putShort("gidx", uiState.galleryIndex);
  time_t nowSec = time(nullptr);
  if (nowSec >= 1700000000) {
    prefs.putULong64("epoch", (uint64_t)nowSec);
  }
  prefs.end();
}

time_t getCompileEpoch() {
  const char* months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char monStr[4] = {0};
  int day = 1, year = 2026, hh = 0, mm = 0, ss = 0;
  sscanf(__DATE__, "%3s %d %d", monStr, &day, &year);
  sscanf(__TIME__, "%d:%d:%d", &hh, &mm, &ss);

  const char* mPtr = strstr(months, monStr);
  int month = mPtr ? (int)((mPtr - months) / 3) : 0;

  struct tm t = {};
  t.tm_year = year - 1900;
  t.tm_mon  = month;
  t.tm_mday = day;
  t.tm_hour = hh;
  t.tm_min  = mm;
  t.tm_sec  = ss;
  t.tm_isdst = -1;
  return mktime(&t);
}

// Restores the newest valid time from either NVS flash or firmware compile timestamp
void restoreBestTime(uint64_t nvsEpoch) {
  if (time(nullptr) >= 1700000000) {
    uiState.timeSynced = true;
    return;
  }
  time_t compEp = getCompileEpoch();
  time_t best = ((time_t)nvsEpoch > compEp) ? (time_t)nvsEpoch : compEp;
  if (best > 1700000000) {
    struct timeval tv = { .tv_sec = best, .tv_usec = 0 };
    settimeofday(&tv, nullptr);
    uiState.timeSynced = true;
    Serial.printf("[Time] Restored from %s: %ld\n", ((time_t)nvsEpoch > compEp) ? "NVS" : "Compile", (long)best);
  }
}

void syncRtcFromState() {
  rtcSteps       = uiState.steps;
  rtcMode        = (uint8_t)uiState.mode;
  rtcClockStyle  = settings.clockStyle;
  rtcUse12h      = settings.use12h;
  rtcCustomClock = settings.customClock;
  rtcGalleryIdx  = uiState.galleryIndex;
  rtcTimeSynced  = uiState.timeSynced;
  rtcBootMagic   = BOOT_MAGIC;
}

void enterDeepSleep(bool chargingMode = false) {
  Serial.printf("[Power] Entering deep sleep (%s)...\n", chargingMode ? "CHARGING" : "IDLE");
  syncRtcFromState();
  saveToNvs();

  if (chargingMode) {
    ui.showSplash("CHARGING", "Components Sleep", "Press BOOT to wake", 0x2F54);
    delay(1100);
    imu.enterDeepOffSleep();
  } else {
    ui.showSplash("SLEEPING", "Move or BOOT", "to wake up", 0x52AA);
    delay(450);
    imu.enterLowPowerMotionWake(DEFAULT_MOT_THRESHOLD, 1);
  }

  ble.stop();
  delay(80); // Let power rail settle after BLE radio shutdown

  ui.setBrightness(0);
  ui.sleepDisplay();

  // Wait until BOOT button is released (plus debounce) before arming wakeups
  while (digitalRead(PIN_BTN_MODE) == LOW) delay(15);
  delay(40);

  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);

  // Built-in BOOT button (GPIO0 = LOW) wakes both Idle Sleep and Charging Mode
  rtc_gpio_init((gpio_num_t)PIN_BTN_MODE);
  rtc_gpio_set_direction((gpio_num_t)PIN_BTN_MODE, RTC_GPIO_MODE_INPUT_ONLY);
  rtc_gpio_pullup_en((gpio_num_t)PIN_BTN_MODE);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BTN_MODE);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_MODE, 0);

  // Only enable MPU-6050 motion wake in normal Idle Sleep (disabled in Charging Mode!)
  if (!chargingMode && imu.isConnected()) {
    delay(15);
    if (digitalRead(PIN_MPU_INT) == LOW) {
      rtc_gpio_init((gpio_num_t)PIN_MPU_INT);
      rtc_gpio_set_direction((gpio_num_t)PIN_MPU_INT, RTC_GPIO_MODE_INPUT_ONLY);
      rtc_gpio_pulldown_en((gpio_num_t)PIN_MPU_INT);
      rtc_gpio_pullup_dis((gpio_num_t)PIN_MPU_INT);
      esp_sleep_enable_ext1_wakeup(1ULL << PIN_MPU_INT, ESP_EXT1_WAKEUP_ANY_HIGH);
    } else {
      Serial.println("[Power] Skipped MPU INT wake (pin stayed HIGH)");
    }
  }

  Serial.flush();
  esp_deep_sleep_start();
}

void handleLongPress() {
  if (uiState.mode == MODE_CLOCK) {
    settings.clockStyle = (settings.clockStyle + 1) % 5;
    uiState.clockStyle = settings.clockStyle;
    syncRtcFromState();
    saveToNvs();
    ble.notifyStatus();
  } else if (uiState.mode == MODE_STOPWATCH) {
    uiState.swRunning = false;
    uiState.timerDone = false;
    if (uiState.timerMode) uiState.timerLeftMs = uiState.timerSetMs;
    else uiState.swElapsedMs = 0;
  } else {
    ui.showSplash("BLUETOOTH", BLE_DEVICE_NAME, ble.isConnected() ? "Connected" : "Ready to Pair", 0x3EBF);
    splashUntilMs = millis() + 2000;
  }
  lastActivityMs = millis();
}

void handleButton(uint32_t nowMs) {
  bool down = (digitalRead(PIN_BTN_MODE) == LOW);

  if (down && !btnWasDown) {
    btnWasDown = true;
    btnDownMs = nowMs;
    btnLongHandled = false;
    btnChargeHandled = false;
    lastActivityMs = nowMs;
  } else if (down && btnWasDown) {
    if (!btnLongHandled && (nowMs - btnDownMs >= 1000)) {
      btnLongHandled = true;
      handleLongPress();
    } else if (!btnChargeHandled && (nowMs - btnDownMs >= 2600)) {
      // Holding BOOT ~2.6s from any screen puts everything into Charging Sleep Mode
      btnChargeHandled = true;
      enterDeepSleep(true);
    }
  } else if (!down && btnWasDown) {
    btnWasDown = false;
    if (!btnLongHandled && (nowMs - btnDownMs >= 35)) {
      // Short press cycles UI modes
      uiState.mode = (KeychainMode)((uiState.mode + 1) % MODE_COUNT);
      if (uiState.mode == MODE_GALLERY) {
        uiState.imageDirty = true;
        uiState.imageOverlayUntilMs = nowMs + 2000;
      }
      if (uiState.mode == MODE_PET) {
        uiState.mood = MOOD_HAPPY;
        uiState.moodUntilMs = nowMs + 1400;
      }
      syncRtcFromState();
      lastActivityMs = nowMs;
    }
  }
}

void initTouchSensor() {
  if (TOUCH_SENSOR_MODE == 1) {
    touchActiveLevel = TTP223_ACTIVE_LOW ? LOW : HIGH;
    pinMode(PIN_TOUCH_BTN, TTP223_ACTIVE_LOW ? INPUT_PULLUP : INPUT_PULLDOWN);
    attachInterrupt(digitalPinToInterrupt(PIN_TOUCH_BTN), onTouchPinIsr, CHANGE);
    Serial.printf("[Touch] TTP223 ready on D0 (GPIO%d, active=%s, rawNow=%d)\n",
                  PIN_TOUCH_BTN, touchActiveLevel == HIGH ? "HIGH" : "LOW",
                  digitalRead(PIN_TOUCH_BTN));
  } else if (TOUCH_SENSOR_MODE == 2) {
    touchActiveLevel = LOW;
    pinMode(PIN_TOUCH_BTN, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(PIN_TOUCH_BTN), onTouchPinIsr, CHANGE);
  } else {
    uint64_t sum = 0;
    for (int i = 0; i < 16; i++) {
      sum += touchRead(PIN_TOUCH_BTN);
      delay(3);
    }
    touchBaseline = (uint32_t)(sum / 16);
    Serial.printf("[Touch] Capacitive D0 baseline=%lu\n", (unsigned long)touchBaseline);
  }
}

bool readTouchSample() {
  if (TOUCH_SENSOR_MODE == 1) return digitalRead(PIN_TOUCH_BTN) == touchActiveLevel;
  if (TOUCH_SENSOR_MODE == 2) return digitalRead(PIN_TOUCH_BTN) == LOW;

  uint32_t val = (uint32_t)touchRead(PIN_TOUCH_BTN);
  uint32_t margin = max<uint32_t>(7500, touchBaseline / 4);
  if (!touchIsDown && val < touchBaseline + margin / 2) {
    touchBaseline = (touchBaseline * 31 + val) / 32;
  }
  uint32_t trig = touchIsDown ? (touchBaseline + margin / 2) : (touchBaseline + margin);
  return val > trig;
}

void cycleModeNext(uint32_t nowMs) {
  uiState.mode = (KeychainMode)((uiState.mode + 1) % MODE_COUNT);
  if (uiState.mode == MODE_GALLERY) {
    uiState.imageDirty = true;
    uiState.imageOverlayUntilMs = nowMs + 2000;
  } else if (uiState.mode == MODE_PET) {
    uiState.mood = MOOD_HAPPY;
    uiState.moodUntilMs = nowMs + 1500;
  }
  syncRtcFromState();
  ble.notifyStatus();
}

void onTouchSingleTap(uint32_t nowMs) {
  lastActivityMs = nowMs;
  if (uiState.alertUntilMs > nowMs || uiState.timerDone) {
    uiState.alertUntilMs = 0;
    uiState.findWatchFlash = false;
    uiState.timerDone = false;
    return;
  }

  switch (uiState.mode) {
    case MODE_PET:
      // Pet Mochi!
      uiState.mood = MOOD_LOVE;
      uiState.moodUntilMs = nowMs + 2600;
      uiState.petPatUntilMs = nowMs + 2200;
      break;
    case MODE_CLOCK:
      settings.clockStyle = (settings.clockStyle + 1) % 5;
      uiState.clockStyle = settings.clockStyle;
      syncRtcFromState();
      saveToNvs();
      ble.notifyStatus();
      break;
    case MODE_STEPS:
      // Quick jump from Steps to Stopwatch/Timer
      uiState.mode = MODE_STOPWATCH;
      syncRtcFromState();
      ble.notifyStatus();
      break;
    case MODE_STOPWATCH:
      uiState.swRunning = !uiState.swRunning;
      uiState.swLastTickMs = nowMs;
      ble.notifyStatus();
      break;
    case MODE_GALLERY:
      if (uiState.galleryCount > 1) {
        ble.selectGalleryIndex(uiState.galleryIndex + 1);
        uiState.imageOverlayUntilMs = nowMs + 2200;
        syncRtcFromState();
        ble.notifyStatus();
      } else {
        cycleModeNext(nowMs);
      }
      break;
    default:
      cycleModeNext(nowMs);
      break;
  }
}

void onTouchLongHold(uint32_t nowMs) {
  lastActivityMs = nowMs;
  if (uiState.mode == MODE_STOPWATCH) {
    bool hasProgress = uiState.swRunning || uiState.timerDone
                    || (!uiState.timerMode && uiState.swElapsedMs > 0)
                    || (uiState.timerMode && uiState.timerLeftMs != uiState.timerSetMs);
    if (hasProgress) {
      uiState.swRunning = false;
      uiState.timerDone = false;
      if (uiState.timerMode) uiState.timerLeftMs = uiState.timerSetMs;
      else uiState.swElapsedMs = 0;
    } else {
      uiState.timerMode = !uiState.timerMode;
      uiState.timerLeftMs = uiState.timerSetMs;
      uiState.swElapsedMs = 0;
    }
    ble.notifyStatus();
  } else if (uiState.mode == MODE_CLOCK) {
    settings.use12h = !settings.use12h;
    settings.customClock.is12h = settings.use12h;
    uiState.use12h = settings.use12h;
    uiState.customClock.is12h = settings.use12h;
    syncRtcFromState();
    saveToNvs();
    ble.notifyStatus();
  } else {
    // Hold D0 from Bot / Steps / Photos jumps straight into Stopwatch!
    uiState.mode = MODE_STOPWATCH;
    syncRtcFromState();
    ble.notifyStatus();
  }
}

void handleTouchSensor(uint32_t nowMs) {
  if (nowMs - touchLastPollMs < 10) return;
  touchLastPollMs = nowMs;

  bool raw = readTouchSample();
  bool fastIsrHit = touchIsrPulse;
  touchIsrPulse = false;

  // Catch ultra-brief taps that rose and fell during a slow SPI LCD flush
  if (!touchIsDown && !raw && fastIsrHit) {
    Serial.printf("[Touch] FAST PULSE D0=%d\n", digitalRead(PIN_TOUCH_BTN));
    lastActivityMs = nowMs;
    if (uiState.dimming) {
      uiState.dimming = false;
      ui.setBrightness(settings.brightness);
    }
    if (uiState.mode == MODE_STOPWATCH) {
      onTouchSingleTap(nowMs);
    } else if (touchPendingTap && (nowMs - touchLastTapMs <= 280)) {
      touchPendingTap = false;
      cycleModeNext(nowMs);
    } else {
      touchPendingTap = true;
      touchLastTapMs = nowMs;
    }
    lastFrameMs = 0;
    return;
  }

  if (raw != touchIsDown) {
    touchIsDown = raw;
    uiState.touchVisualActive = touchIsDown;
    lastFrameMs = 0; // Immediate UI feedback on touch press/release

    if (touchIsDown) {
      Serial.printf("[Touch] DOWN (D0=%d)\n", digitalRead(PIN_TOUCH_BTN));
      touchDownMs = nowMs;
      touchLongHandled = false;
      lastActivityMs = nowMs;
      if (uiState.dimming) {
        uiState.dimming = false;
        ui.setBrightness(settings.brightness);
      }
    } else if (!touchLongHandled && (nowMs - touchDownMs >= 10)) {
      if (uiState.mode == MODE_STOPWATCH) {
        // Instant 0ms Start/Pause on tap; double-tap still switches mode cleanly
        if (touchPendingTap && (nowMs - touchLastTapMs <= 280)) {
          touchPendingTap = false;
          uiState.swRunning = !uiState.swRunning; // undo 1st tap toggle
          cycleModeNext(nowMs);
        } else {
          touchPendingTap = true;
          touchLastTapMs = nowMs;
          onTouchSingleTap(nowMs);
        }
      } else {
        if (touchPendingTap && (nowMs - touchLastTapMs <= 280)) {
          touchPendingTap = false;
          Serial.println("[Touch] DOUBLE TAP -> Next Mode");
          cycleModeNext(nowMs);
        } else {
          touchPendingTap = true;
          touchLastTapMs = nowMs;
        }
      }
    }
  } else {
    touchDebCnt = 0;
    if (touchIsDown && !touchLongHandled && (nowMs - touchDownMs >= 800)) {
      touchLongHandled = true;
      touchPendingTap = false;
      Serial.println("[Touch] HOLD");
      onTouchLongHold(nowMs);
      lastFrameMs = 0;
    }
  }

  if (touchPendingTap && !touchIsDown && (nowMs - touchLastTapMs > 280)) {
    touchPendingTap = false;
    if (uiState.mode != MODE_STOPWATCH) {
      Serial.println("[Touch] SINGLE TAP");
      onTouchSingleTap(nowMs);
      lastFrameMs = 0;
    }
  }
}

void handleImuEvents(uint32_t nowMs) {
  imu.update(nowMs);
  const ImuData& d = imu.data();

  if (d.activeMotion) {
    lastActivityMs = nowMs;
    if (uiState.dimming) {
      uiState.dimming = false;
      ui.setBrightness(settings.brightness);
    }
  }

  if (d.stepDetected) {
    uiState.steps++;
    uiState.lastStepFlashMs = nowMs;
    rtcSteps = uiState.steps;

    // Celebrate every 1000-step milestone or hitting daily goal!
    if (uiState.steps == settings.stepGoal || (uiState.steps > 0 && uiState.steps % 1000 == 0)) {
      uiState.mood = MOOD_LOVE;
      uiState.moodUntilMs = nowMs + 3000;
    }

    if (uiState.steps - lastStepSaved >= 50) {
      lastStepSaved = uiState.steps;
      saveToNvs();
    }
  }

  if (d.shook) {
    lastActivityMs = nowMs;
    if (uiState.mode == MODE_GALLERY && uiState.galleryCount > 1) {
      ble.selectGalleryIndex(uiState.galleryIndex + 1);
      uiState.imageOverlayUntilMs = nowMs + 2200;
      syncRtcFromState();
      ble.notifyStatus();
    } else if (uiState.mode == MODE_CLOCK) {
      settings.clockStyle = (settings.clockStyle + 1) % 5;
      uiState.clockStyle = settings.clockStyle;
      syncRtcFromState();
      ble.notifyStatus();
    } else if (uiState.mode == MODE_STOPWATCH) {
      if (uiState.timerDone) {
        uiState.timerDone = false;
        uiState.timerLeftMs = uiState.timerSetMs;
        uiState.swRunning = false;
      } else {
        uiState.swRunning = !uiState.swRunning;
        uiState.swLastTickMs = nowMs;
      }
    } else if (uiState.mode == MODE_PET) {
      uiState.mood = MOOD_DIZZY;
      uiState.moodUntilMs = nowMs + 2400;
    }
  }

  if (d.doubleTapped) {
    lastActivityMs = nowMs;
    if (uiState.alertUntilMs > nowMs) {
      // Double-tap dismisses an active alert / find-watch banner
      uiState.alertUntilMs = 0;
      uiState.findWatchFlash = false;
      return;
    }
    // Double-tap cycles modes: Desk Bot -> Clock -> Steps -> Timer -> Photos
    uiState.mode = (KeychainMode)((uiState.mode + 1) % MODE_COUNT);
    if (uiState.mode == MODE_GALLERY) {
      uiState.imageDirty = true;
      uiState.imageOverlayUntilMs = nowMs + 2000;
    } else if (uiState.mode == MODE_PET) {
      uiState.mood = MOOD_HAPPY;
      uiState.moodUntilMs = nowMs + 1500;
    }
    syncRtcFromState();
  }
}

void setup() {
  Serial.begin(115200);
  delay(80);

  // Configure local timezone (e.g. IST-5:30) consistently across boot, NTP, and Web UI
  setenv("TZ", TIMEZONE_POSIX, 1);
  tzset();

  // Release RTC IO hold/mux on wake GPIOs so standard digitalRead works reliably
  rtc_gpio_deinit((gpio_num_t)PIN_BTN_MODE);
  rtc_gpio_deinit((gpio_num_t)PIN_TOUCH_BTN);
  rtc_gpio_deinit((gpio_num_t)PIN_MPU_INT);

  pinMode(PIN_BTN_MODE, INPUT_PULLUP);

  esp_sleep_wakeup_cause_t wakeCause = esp_sleep_get_wakeup_cause();
  bool wokeFromSleep = (wakeCause == ESP_SLEEP_WAKEUP_EXT0 ||
                        wakeCause == ESP_SLEEP_WAKEUP_EXT1 ||
                        wakeCause == ESP_SLEEP_WAKEUP_TOUCHPAD);
  Serial.printf("[Boot] wakeCause=%d (wokeFromSleep=%d)\n", (int)wakeCause, wokeFromSleep ? 1 : 0);

  // Load persisted settings from NVS flash
  prefs.begin("keychain", true);
  uint32_t nvsSteps = prefs.getUInt("steps", 0);
  settings.stepGoal = prefs.getUInt("goal", DEFAULT_STEP_GOAL);
  settings.brightness = prefs.getUChar("bri", DEFAULT_BRIGHTNESS);
  settings.clockStyle = prefs.getUChar("cstyle", 0);
  settings.use12h     = prefs.getBool("fmt12", false);
  if (prefs.getBytesLength("cclk") == sizeof(CustomClockConfig)) {
    prefs.getBytes("cclk", &settings.customClock, sizeof(CustomClockConfig));
  }
  settings.customClock.is12h = settings.use12h;
  uint8_t nvsMode = prefs.getUChar("mode", MODE_PET);
  int16_t nvsGidx = prefs.getShort("gidx", 0);
  uint64_t nvsEpoch = prefs.getULong64("epoch", 0);
  prefs.end();

  if (wokeFromSleep && rtcBootMagic == BOOT_MAGIC) {
    uiState.steps        = rtcSteps;
    uiState.mode         = (KeychainMode)(rtcMode < MODE_COUNT ? rtcMode : MODE_PET);
    settings.clockStyle  = rtcClockStyle;
    settings.use12h      = rtcUse12h;
    settings.customClock = rtcCustomClock;
    settings.customClock.is12h = rtcUse12h;
    uiState.galleryIndex = rtcGalleryIdx;
    uiState.timeSynced   = rtcTimeSynced;
  } else {
    uiState.steps        = nvsSteps;
    uiState.mode         = (KeychainMode)(nvsMode < MODE_COUNT ? nvsMode : MODE_PET);
    uiState.galleryIndex = nvsGidx;
    restoreBestTime(nvsEpoch);
    syncRtcFromState();
  }
  uiState.stepGoal    = settings.stepGoal;
  uiState.clockStyle  = settings.clockStyle;
  uiState.use12h      = settings.use12h;
  uiState.customClock = settings.customClock;
  lastStepSaved       = uiState.steps;

  // Initialize Display
  if (!ui.begin()) {
    Serial.println("[Boot] Display init failed!");
  }
  ui.setBrightness(settings.brightness);

  // Initialize MPU-6050 IMU & D0 Touch Sensor
  imu.begin(PIN_I2C_SDA, PIN_I2C_SCL, PIN_MPU_INT);
  initTouchSensor();

  // Initialize LittleFS & BLE GATT Service
  ble.begin(&uiState, &settings);
  ble.onSettingsChanged = []() {
    syncRtcFromState();
    saveToNvs();
  };
  ble.onResetSteps = []() {
    uiState.steps = 0;
    lastStepSaved = 0;
    syncRtcFromState();
    saveToNvs();
  };
  ble.onBrightnessChanged = [](uint8_t b) {
    uiState.dimming = false;
    ui.setBrightness(b);
  };
  ble.onImageChanged = []() {
    ui.invalidateImageCache();
    syncRtcFromState();
    saveToNvs();
  };
  ble.onChargingSleepRequested = []() {
    pendingChargeSleep = true;
  };

  if (!wokeFromSleep) {
    ui.showSplash("DESK BOT", BLE_DEVICE_NAME, "Bluetooth Ready", 0x3EBF);
    splashUntilMs = millis() + 2000;
  } else {
    uiState.mood = MOOD_HAPPY;
    uiState.moodUntilMs = millis() + 1400;
  }

  lastActivityMs = millis();
  lastFrameMs = millis();
  lastTimeSavedMs = millis();
  Serial.println("[Boot] Desk Bot Keychain Ready (BLE)!");
}

void updateStopwatch(uint32_t nowMs) {
  if (!uiState.swRunning) return;
  uint32_t dt = nowMs - uiState.swLastTickMs;
  uiState.swLastTickMs = nowMs;

  if (uiState.timerMode) {
    if (uiState.timerLeftMs > dt) {
      uiState.timerLeftMs -= dt;
    } else {
      uiState.timerLeftMs = 0;
      uiState.swRunning = false;
      uiState.timerDone = true;
      uiState.alertTitle = "TIMER";
      uiState.alertBody = "Time is up!";
      uiState.alertUntilMs = nowMs + 6000;
    }
    lastActivityMs = nowMs; // Stay awake while countdown timer runs
  } else {
    uiState.swElapsedMs += dt;
    lastActivityMs = nowMs; // Stay awake while stopwatch runs
  }
}

void loop() {
  uint32_t nowMs = millis();

  ble.update(nowMs);
  if (pendingChargeSleep) {
    pendingChargeSleep = false;
    enterDeepSleep(true);
  }
  if (uiState.timeSynced && !rtcTimeSynced) {
    rtcTimeSynced = true;
  }
  updateStopwatch(nowMs);
  handleButton(nowMs);
  handleTouchSensor(nowMs);
  handleImuEvents(nowMs);

  // Checkpoint current epoch to NVS every 60s so cold boots retain recent time
  if (nowMs - lastTimeSavedMs >= 60000) {
    lastTimeSavedMs = nowMs;
    time_t nowSec = time(nullptr);
    if (nowSec >= 1700000000) {
      prefs.begin("keychain", false);
      prefs.putULong64("epoch", (uint64_t)nowSec);
      prefs.end();
    }
  }

  // Render UI (~20 FPS when BLE connected, ~30 FPS standalone; 5 FPS for static photo/bg)
  uint32_t frameInterval = 33;
  if (uiState.mode == MODE_GALLERY && !uiState.imageDirty && nowMs > uiState.imageOverlayUntilMs && uiState.alertUntilMs <= nowMs) {
    frameInterval = 200;
  } else if (uiState.mode == MODE_CLOCK && uiState.clockStyle == 4 && uiState.customClock.useBgImage) {
    frameInterval = 200;
  } else if (ble.isConnected()) {
    frameInterval = 50;
  }
  if (!ble.isUploading() && nowMs >= splashUntilMs && (nowMs - lastFrameMs >= frameInterval)) {
    lastFrameMs = nowMs;
    ui.render(imu.data(), uiState, nowMs);
  }

  // Power management when no phone is connected over BLE
  if (!ble.isConnected() && !ble.isUploading()) {
    uint32_t idleMs = nowMs - lastActivityMs;
    if (!uiState.dimming && idleMs >= DEFAULT_DIM_MS) {
      uiState.dimming = true;
      uiState.mood = MOOD_SLEEPY;
      uiState.moodUntilMs = 0;
      ui.setBrightness(28);
    }
    if (idleMs >= DEFAULT_SLEEP_MS) {
      enterDeepSleep();
    }
  }

  delay(5);
}
