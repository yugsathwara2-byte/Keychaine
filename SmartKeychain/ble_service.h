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

  // Internal hooks invoked by BLE callbacks
  void onBleConnect();
  void onBleDisconnect();
  void enqueueCommand(const String& cmd);
  void handleImagePacket(const uint8_t* data, size_t len);

  std::function<void()> onSettingsChanged;
  std::function<void()> onResetSteps;
  std::function<void(uint8_t)> onBrightnessChanged;
  std::function<void()> onImageChanged;

private:
  void processCommand(const String& cmd);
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

  // Thread-safe command queue from BLE task (Core 0) -> loop() (Core 1)
  static constexpr int CMD_QUEUE_CAP = 8;
  String _cmdQueue[CMD_QUEUE_CAP];
  volatile int _cmdHead = 0;
  volatile int _cmdTail = 0;
  portMUX_TYPE _cmdMux = portMUX_INITIALIZER_UNLOCKED;

  // Thread-safe binary image packet ring buffer from BLE task (Core 0) -> loop() (Core 1)
  // Keeps LittleFS flash I/O completely out of Bluedroid's BTC_TASK!
  struct ImgPkt {
    uint16_t len;
    uint8_t  data[512];
  };
  static constexpr int IMG_QUEUE_CAP = 20;
  ImgPkt* _imgQueue = nullptr;
  volatile int _imgHead = 0;
  volatile int _imgTail = 0;
  portMUX_TYPE _imgMux = portMUX_INITIALIZER_UNLOCKED;

  void processImagePacket(const uint8_t* data, size_t len);

  // Active image upload state (accessed only from loop() on Core 1)
  File _uploadFile;
  String _uploadPath;
  size_t _expectedSize = 0;
  size_t _receivedSize = 0;
};
