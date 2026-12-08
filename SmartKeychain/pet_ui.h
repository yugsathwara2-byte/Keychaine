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
  uint8_t clockStyle = 0;  // 0=Cyber Ring, 1=Classic Analog, 2=Minimal Bold, 3=Retro Neon
  bool dimming = false;
  uint32_t lastStepFlashMs = 0;

  // Pet state
  PetMood mood = MOOD_NORMAL;
  uint32_t moodUntilMs = 0;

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

  // Forces gallery image reload on next render
  void invalidateImageCache();

private:
  void renderPet(const ImuData& imu, UiState& state, uint32_t nowMs);
  void renderClock(const ImuData& imu, const UiState& state, uint32_t nowMs);
  void renderSteps(const UiState& state, uint32_t nowMs);
  void renderGallery(UiState& state, uint32_t nowMs);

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
