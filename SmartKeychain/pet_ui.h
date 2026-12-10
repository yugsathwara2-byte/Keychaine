#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>
#include "config.h"
#include "mpu6050_driver.h"

enum PetMood : uint8_t {
  MOOD_NORMAL = 0,
  MOOD_HAPPY,
  MOOD_DIZZY,
  MOOD_SLEEPY,
  MOOD_LOVE
};

struct UiState {
  KeychainMode mode = MODE_PET;
  uint32_t steps = 0;
  uint32_t stepGoal = DEFAULT_STEP_GOAL;
  bool timeSynced = false;
  bool bleConnected = false;
  uint8_t clockStyle = 0;  // 0=Cyber, 1=Analog, 2=Minimal, 3=Retro, 4=Custom Face
  bool use12h = false;     // Global 12-hour (AM/PM) vs 24-hour format
  CustomClockConfig customClock;
  bool dimming = false;
  bool touchVisualActive = false;
  uint32_t lastStepFlashMs = 0;

  // Stopwatch & Timer state
  bool timerMode = false;          // false=Stopwatch, true=Countdown Timer
  bool swRunning = false;
  uint32_t swElapsedMs = 0;
  uint32_t swLastTickMs = 0;
  uint32_t timerSetMs = 60000;     // Default 1-min timer
  uint32_t timerLeftMs = 60000;
  bool timerDone = false;

  // Alert / Watch Notification overlay
  String alertTitle = "";
  String alertBody = "";
  uint32_t alertUntilMs = 0;
  bool findWatchFlash = false;

  // Pet state
  PetMood mood = MOOD_NORMAL;
  uint32_t moodUntilMs = 0;
  uint32_t petPatUntilMs = 0;

  // Gallery state
  int16_t galleryIndex = 0;
  int16_t galleryCount = 0;
  String currentImagePath = "";
  String currentImageName = "";
  uint32_t imageOverlayUntilMs = 0;
  bool imageDirty = true; // Only re-read LittleFS file when image changes
};

class PetUi {
public:
  bool begin();
  void setBrightness(uint8_t level);

  // Trigger transient pet reactions
  void triggerMood(PetMood mood, uint32_t durationMs);

  // Renders current mode onto the off-screen canvas and flushes to GC9A01
  void render(const ImuData& imu, UiState& state, uint32_t nowMs);

  // Shows a brief toast/splash banner (e.g. Wi-Fi info or Going to Sleep)
  void showSplash(const char* title, const char* line1, const char* line2 = nullptr, uint16_t accent = 0x07FF);

  // Clears panel and puts GC9A01 display controller into hardware sleep (SLPIN + DISPOFF)
  void sleepDisplay();

  // Forces gallery image reload on next render
  void invalidateImageCache();

private:
  void renderPet(const ImuData& imu, UiState& state, uint32_t nowMs);
  void renderClock(const ImuData& imu, const UiState& state, uint32_t nowMs);
  void renderCustomClock(const struct tm& tmNow, const UiState& state, uint32_t nowMs);
  void renderSteps(const UiState& state, uint32_t nowMs);
  void renderStopwatch(const UiState& state, uint32_t nowMs);
  void renderGallery(UiState& state, uint32_t nowMs);
  void renderAlertOverlay(const UiState& state, uint32_t nowMs);
  bool loadImageToCanvas(const String& path);

  void drawArcRing(int16_t cx, int16_t cy, int16_t r, int16_t thickness,
                   float startDeg, float sweepDeg, uint16_t color);
  void drawCenteredText(const String& text, int16_t y, uint8_t size, uint16_t color);
  void drawBleBadge(int16_t cx, int16_t cy, bool connected);
  void flushCanvas();

  Adafruit_GC9A01A* _display = nullptr;
  GFXcanvas16*      _canvas  = nullptr;

  // Blinking state
  uint32_t _nextBlinkMs = 2500;
  uint32_t _blinkStartMs = 0;
  bool     _blinking = false;

  // Smooth eye gaze interpolation
  float _eyeOffsetX = 0.0f;
  float _eyeOffsetY = 0.0f;

  // Cached gallery frame flag so static photos aren't re-decoded from flash 30x/sec
  String _cachedImgPath = "";
  bool   _cachedImgLoaded = false;
  bool   _overlayVisible = false;
};
