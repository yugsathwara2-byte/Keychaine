#include "pet_ui.h"
#include <LittleFS.h>
#include <time.h>
#include <math.h>

// Custom RGB565 Palette
static constexpr uint16_t COL_BG        = 0x0000;
static constexpr uint16_t COL_CYAN      = 0x07FF;
static constexpr uint16_t COL_SKY       = 0x3EBF;
static constexpr uint16_t COL_PINK      = 0xF996;
static constexpr uint16_t COL_MINT      = 0x2F54;
static constexpr uint16_t COL_AMBER     = 0xFD20;
static constexpr uint16_t COL_VIOLET    = 0x99DF;
static constexpr uint16_t COL_DARK_RING = 0x2104;
static constexpr uint16_t COL_MUTED     = 0x7BEF;
static constexpr uint16_t COL_WHITE     = 0xFFFF;

bool PetUi::begin() {
  SPI.begin(PIN_TFT_SCK, PIN_TFT_MISO, PIN_TFT_MOSI, -1);

  _display = new Adafruit_GC9A01A(&SPI, PIN_TFT_DC, PIN_TFT_CS, PIN_TFT_RST);
  _display->begin(TFT_SPI_FREQ);
  _display->setRotation(TFT_ROTATION);

  _canvas = new GFXcanvas16(SCREEN_W, SCREEN_H);
  if (!_canvas || !_canvas->getBuffer()) {
    Serial.println("[UI] GFXcanvas16 allocation failed!");
    return false;
  }

  // Configure PWM backlight compatible with both ESP32 Arduino Core 2.x and 3.x
  if (PIN_TFT_BL >= 0) {
#if defined(ESP_ARDUINO_VERSION) && (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
    ledcAttach(PIN_TFT_BL, 5000, 8);
#else
    ledcSetup(0, 5000, 8);
    ledcAttachPin(PIN_TFT_BL, 0);
#endif
    setBrightness(DEFAULT_BRIGHTNESS);
  }

  _canvas->fillScreen(COL_BG);
  flushCanvas();
  return true;
}

void PetUi::flushCanvas() {
  if (!_display || !_canvas) return;
  _display->startWrite();
  _display->setAddrWindow(0, 0, SCREEN_W, SCREEN_H);
  _display->writePixels(_canvas->getBuffer(), (uint32_t)SCREEN_W * SCREEN_H, true, false);
  _display->endWrite();
}

void PetUi::setBrightness(uint8_t level) {
  if (PIN_TFT_BL < 0) return;
#if defined(ESP_ARDUINO_VERSION) && (ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0))
  ledcWrite(PIN_TFT_BL, level);
#else
  ledcWrite(0, level);
#endif
}

void PetUi::triggerMood(PetMood mood, uint32_t durationMs) {
  // Handled via UiState in main loop, kept here if needed for animation reset
  (void)mood;
  (void)durationMs;
}

void PetUi::invalidateImageCache() {
  _cachedImgPath = "";
  _cachedImgLoaded = false;
}

void PetUi::render(const ImuData& imu, UiState& state, uint32_t nowMs) {
  if (!_canvas) return;

  if (state.mood != MOOD_NORMAL && state.moodUntilMs > 0 && nowMs > state.moodUntilMs) {
    state.mood = MOOD_NORMAL;
  }

  switch (state.mode) {
    case MODE_CLOCK:
      renderClock(imu, state, nowMs);
      break;
    case MODE_STEPS:
      renderSteps(state, nowMs);
      break;
    case MODE_STOPWATCH:
      renderStopwatch(state, nowMs);
      break;
    case MODE_PET:
      renderPet(imu, state, nowMs);
      break;
    case MODE_GALLERY:
      renderGallery(state, nowMs);
      break;
    default:
      renderClock(imu, state, nowMs);
      break;
  }

  if (state.alertUntilMs > nowMs) {
    renderAlertOverlay(state, nowMs);
  } else if (state.findWatchFlash) {
    state.findWatchFlash = false;
  }

  if (state.touchVisualActive) {
    _canvas->fillCircle(120, 224, 5, COL_CYAN);
    _canvas->drawCircle(120, 224, 8, COL_WHITE);
  }

  flushCanvas();
}

void PetUi::renderPet(const ImuData& imu, UiState& state, uint32_t nowMs) {
  _canvas->fillScreen(COL_BG);

  // Subtle outer ambient ring
  uint16_t eyeCol = COL_SKY;
  if (state.mood == MOOD_HAPPY || state.mood == MOOD_LOVE) eyeCol = COL_PINK;
  else if (state.mood == MOOD_DIZZY) eyeCol = COL_AMBER;
  else if (state.mood == MOOD_SLEEPY || state.dimming) eyeCol = 0x52AA;

  _canvas->drawCircle(120, 120, 117, 0x1082);

  // Smooth tilt-tracking eye offset (-18..+18 px) + gentle idle breathing
  float targetX = constrain(imu.roll * 0.45f * EYE_DIR_X, -18.0f, 18.0f);
  float targetY = constrain(-imu.pitch * 0.40f * EYE_DIR_Y, -14.0f, 14.0f);
  if (state.mood == MOOD_NORMAL || state.mood == MOOD_HAPPY || state.mood == MOOD_LOVE) {
    targetY += sinf(nowMs * 0.0026f) * 2.2f;
  }
  if (state.mood == MOOD_DIZZY) {
    targetX = sinf(nowMs * 0.02f) * 10.0f;
    targetY = cosf(nowMs * 0.025f) * 8.0f;
  }
  _eyeOffsetX = _eyeOffsetX * 0.72f + targetX * 0.28f;
  _eyeOffsetY = _eyeOffsetY * 0.72f + targetY * 0.28f;

  // Natural blinking timer
  if (!_blinking && nowMs >= _nextBlinkMs && state.mood == MOOD_NORMAL) {
    _blinking = true;
    _blinkStartMs = nowMs;
    _nextBlinkMs = nowMs + random(2600, 5200);
  }
  float openFactor = 1.0f;
  if (_blinking) {
    uint32_t elapsed = nowMs - _blinkStartMs;
    if (elapsed < 90) {
      openFactor = 1.0f - (elapsed / 90.0f);
    } else if (elapsed < 180) {
      openFactor = (elapsed - 90) / 90.0f;
    } else {
      _blinking = false;
      openFactor = 1.0f;
    }
  }
  if (state.mood == MOOD_SLEEPY) openFactor = 0.25f;

  int16_t lx = 74 + (int16_t)_eyeOffsetX;
  int16_t rx = 166 + (int16_t)_eyeOffsetX;
  int16_t ey = 112 + (int16_t)_eyeOffsetY;

  if (state.mood == MOOD_HAPPY) {
    // Happy ^ ^ arch eyes
    for (int i = -3; i <= 3; i++) {
      _canvas->drawCircleHelper(lx, ey + 10 + i, 22, 0x1, eyeCol);
      _canvas->drawCircleHelper(lx, ey + 10 + i, 22, 0x2, eyeCol);
      _canvas->drawCircleHelper(rx, ey + 10 + i, 22, 0x1, eyeCol);
      _canvas->drawCircleHelper(rx, ey + 10 + i, 22, 0x2, eyeCol);
    }
    // Rosy cheeks
    _canvas->fillRoundRect(lx - 26, ey + 20, 22, 10, 5, 0xA108);
    _canvas->fillRoundRect(rx + 4,  ey + 20, 22, 10, 5, 0xA108);
  } else if (state.mood == MOOD_LOVE) {
    // Heart eyes + rosy blush when petted
    auto drawHeart = [&](int16_t hx, int16_t hy, uint16_t col) {
      _canvas->fillCircle(hx - 10, hy - 6, 11, col);
      _canvas->fillCircle(hx + 10, hy - 6, 11, col);
      _canvas->fillTriangle(hx - 21, hy - 2, hx + 21, hy - 2, hx, hy + 20, col);
    };
    drawHeart(lx, ey, COL_PINK);
    drawHeart(rx, ey, COL_PINK);
    _canvas->fillRoundRect(lx - 26, ey + 24, 20, 9, 4, 0xA108);
    _canvas->fillRoundRect(rx + 6,  ey + 24, 20, 9, 4, 0xA108);
    if (state.petPatUntilMs > nowMs) {
      drawCenteredText("*pat pat*", 176, 1, COL_PINK);
    }
  } else if (state.mood == MOOD_DIZZY) {
    // >< dizzy eyes
    auto drawCrossEye = [&](int16_t cx, int16_t cy) {
      for (int t = -2; t <= 2; t++) {
        _canvas->drawLine(cx - 16, cy - 14 + t, cx + 16, cy + 14 + t, eyeCol);
        _canvas->drawLine(cx - 16, cy + 14 + t, cx + 16, cy - 14 + t, eyeCol);
      }
    };
    drawCrossEye(lx, ey);
    drawCrossEye(rx, ey);
  } else {
    // Classic Mochi rounded glowing rectangle eyes
    int16_t ew = 44;
    int16_t eh = max((int16_t)6, (int16_t)(54 * openFactor));
    int16_t rad = min((int16_t)16, (int16_t)(eh / 2));

    _canvas->fillRoundRect(lx - ew / 2, ey - eh / 2, ew, eh, rad, eyeCol);
    _canvas->fillRoundRect(rx - ew / 2, ey - eh / 2, ew, eh, rad, eyeCol);

    if (eh > 20) {
      // Cute specular highlights
      int16_t gx = (int16_t)(_eyeOffsetX * 0.2f);
      int16_t gy = (int16_t)(_eyeOffsetY * 0.2f);
      _canvas->fillCircle(lx - 8 + gx, ey - eh / 4 + gy, 6, COL_WHITE);
      _canvas->fillCircle(rx - 8 + gx, ey - eh / 4 + gy, 6, COL_WHITE);
      _canvas->fillCircle(lx + 8 + gx, ey + eh / 6 + gy, 3, COL_WHITE);
      _canvas->fillCircle(rx + 8 + gx, ey + eh / 6 + gy, 3, COL_WHITE);
    }

    if (state.mood == MOOD_SLEEPY) {
      // Floating Zzz
      uint8_t phase = (nowMs / 450) % 3;
      _canvas->setTextColor(COL_MUTED);
      _canvas->setTextSize(1);
      _canvas->setCursor(182, 54 - phase * 6);
      _canvas->print("z");
      _canvas->setTextSize(2);
      _canvas->setCursor(192, 42 - phase * 6);
      _canvas->print("Z");
    }
  }

  // Cute tiny cat/mochi mouth
  int16_t mx = 120 + (int16_t)(_eyeOffsetX * 0.6f);
  int16_t my = 154 + (int16_t)(_eyeOffsetY * 0.6f);
  if (state.mood == MOOD_DIZZY) {
    _canvas->drawCircle(mx, my + 2, 7, eyeCol);
  } else {
    _canvas->drawCircleHelper(mx - 6, my, 6, 0x4, eyeCol);
    _canvas->drawCircleHelper(mx - 6, my, 6, 0x8, eyeCol);
    _canvas->drawCircleHelper(mx + 6, my, 6, 0x4, eyeCol);
    _canvas->drawCircleHelper(mx + 6, my, 6, 0x8, eyeCol);
  }

  // Subtle top mini clock + BLE indicator
  struct tm tmNow;
  if (getLocalTime(&tmNow, 0) && state.timeSynced) {
    const char* ampm = "";
    int h = state.use12h ? (tmNow.tm_hour % 12 ? tmNow.tm_hour % 12 : 12) : tmNow.tm_hour;
    if (state.use12h) ampm = (tmNow.tm_hour >= 12) ? "PM" : "AM";
    char buf[14];
    if (state.use12h) snprintf(buf, sizeof(buf), "%d:%02d %s", h, tmNow.tm_min, ampm);
    else snprintf(buf, sizeof(buf), "%02d:%02d", h, tmNow.tm_min);
    drawCenteredText(buf, 22, 2, COL_MUTED);
  }
  drawBleBadge(120, 44, state.bleConnected);

  // Subtle bottom step pill
  char stepBuf[16];
  snprintf(stepBuf, sizeof(stepBuf), "%lu steps", (unsigned long)state.steps);
  drawCenteredText(stepBuf, 200, 1, COL_MUTED);
}

void PetUi::renderClock(const ImuData& imu, const UiState& state, uint32_t nowMs) {
  (void)imu;
  _canvas->fillScreen(COL_BG);

  struct tm tmNow;
  bool hasTime = getLocalTime(&tmNow, 0) && state.timeSynced;
  if (!hasTime) {
    _canvas->drawCircle(120, 120, 114, COL_DARK_RING);
    uint32_t s = nowMs / 1000;
    char upBuf[12];
    snprintf(upBuf, sizeof(upBuf), "%02lu:%02lu", (unsigned long)((s / 60) % 100), (unsigned long)(s % 60));
    drawCenteredText("SYNC CLOCK", 66, 2, COL_AMBER);
    drawCenteredText(upBuf, 98, 5, COL_WHITE);
    drawCenteredText("Connect BLE App", 150, 1, COL_MUTED);
    drawBleBadge(120, 40, state.bleConnected);
    return;
  }

  uint8_t style = state.clockStyle % 5;
  if (style == 4) {
    renderCustomClock(tmNow, state, nowMs);
    return;
  }
  char dateBuf[20];
  strftime(dateBuf, sizeof(dateBuf), "%a %b %d", &tmNow);
  for (int i = 0; dateBuf[i]; i++) dateBuf[i] = toupper(dateBuf[i]);

  const char* ampm = (tmNow.tm_hour >= 12) ? "PM" : "AM";
  int dispHour = state.use12h ? (tmNow.tm_hour % 12 ? tmNow.tm_hour % 12 : 12) : tmNow.tm_hour;

  if (style == 1) {
    // STYLE 1: Classic Analog Watch Face
    _canvas->drawCircle(120, 120, 116, COL_MUTED);
    for (int i = 0; i < 12; i++) {
      float ang = (i * 30.0f - 90.0f) * 0.0174533f;
      int16_t r1 = (i % 3 == 0) ? 98 : 105;
      _canvas->drawLine(120 + cosf(ang) * r1, 120 + sinf(ang) * r1,
                        120 + cosf(ang) * 114, 120 + sinf(ang) * 114, COL_WHITE);
    }
    drawCenteredText(dateBuf, 152, 1, COL_SKY);

    float hrAng  = (((tmNow.tm_hour % 12) + tmNow.tm_min / 60.0f) * 30.0f - 90.0f) * 0.0174533f;
    float minAng = ((tmNow.tm_min + tmNow.tm_sec / 60.0f) * 6.0f - 90.0f) * 0.0174533f;
    float secAng = (tmNow.tm_sec * 6.0f - 90.0f) * 0.0174533f;

    // Thick Hour & Minute Hands
    for (int w = -2; w <= 2; w++) {
      _canvas->drawLine(120 + w, 120, 120 + w + cosf(hrAng) * 56, 120 + sinf(hrAng) * 56, COL_WHITE);
    }
    for (int w = -1; w <= 1; w++) {
      _canvas->drawLine(120 + w, 120, 120 + w + cosf(minAng) * 86, 120 + sinf(minAng) * 86, COL_CYAN);
    }
    _canvas->drawLine(120, 120, 120 + cosf(secAng) * 96, 120 + sinf(secAng) * 96, COL_PINK);
    _canvas->fillCircle(120, 120, 6, COL_WHITE);
  } else if (style == 2) {
    // STYLE 2: Minimal Bold Stacked HH / MM
    float secSweep = (tmNow.tm_sec / 60.0f) * 360.0f;
    drawArcRing(120, 120, 112, 5, -90.0f, secSweep, COL_MINT);

    char hhBuf[4], mmBuf[4];
    if (state.use12h) snprintf(hhBuf, sizeof(hhBuf), "%d", dispHour);
    else snprintf(hhBuf, sizeof(hhBuf), "%02d", dispHour);
    snprintf(mmBuf, sizeof(mmBuf), "%02d", tmNow.tm_min);
    drawCenteredText(hhBuf, 44, 6, COL_WHITE);
    if (state.use12h) {
      _canvas->setTextSize(2);
      _canvas->setTextColor(COL_AMBER);
      _canvas->setCursor(166, 66);
      _canvas->print(ampm);
    }
    drawCenteredText(mmBuf, 102, 6, COL_MINT);
    drawCenteredText(dateBuf, 162, 2, COL_MUTED);
  } else if (style == 3) {
    // STYLE 3: Retro Neon Ring
    _canvas->drawCircle(120, 120, 116, COL_VIOLET);
    _canvas->drawCircle(120, 120, 110, COL_PINK);
    float secSweep = (tmNow.tm_sec / 60.0f) * 360.0f;
    drawArcRing(120, 120, 102, 6, -90.0f, secSweep, COL_CYAN);

    drawCenteredText(dateBuf, 62, 2, COL_PINK);
    char timeBuf[10];
    if (state.use12h) snprintf(timeBuf, sizeof(timeBuf), "%d:%02d", dispHour, tmNow.tm_min);
    else snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", dispHour, tmNow.tm_min);
    drawCenteredText(timeBuf, 96, 5, COL_CYAN);
    char secBuf[10];
    if (state.use12h) snprintf(secBuf, sizeof(secBuf), ":%02d %s", tmNow.tm_sec, ampm);
    else snprintf(secBuf, sizeof(secBuf), ":%02d", tmNow.tm_sec);
    drawCenteredText(secBuf, 146, 2, COL_AMBER);
  } else {
    // STYLE 0: Cyber Ring (Default)
    for (int i = 0; i < 60; i++) {
      float ang = (i * 6.0f - 90.0f) * 0.0174533f;
      bool major = (i % 5 == 0);
      int16_t r1 = major ? 105 : 111;
      int16_t r2 = 117;
      _canvas->drawLine(120 + cosf(ang) * r1, 120 + sinf(ang) * r1,
                        120 + cosf(ang) * r2, 120 + sinf(ang) * r2,
                        major ? COL_MUTED : COL_DARK_RING);
    }
    float secSweep = (tmNow.tm_sec / 60.0f) * 360.0f;
    drawArcRing(120, 120, 100, 4, -90.0f, secSweep, COL_CYAN);
    float secAng = (tmNow.tm_sec * 6.0f - 90.0f) * 0.0174533f;
    _canvas->fillCircle(120 + cosf(secAng) * 100, 120 + sinf(secAng) * 100, 4, COL_WHITE);

    drawCenteredText(dateBuf, 64, 2, COL_SKY);
    char timeBuf[10];
    if (state.use12h) snprintf(timeBuf, sizeof(timeBuf), "%d:%02d", dispHour, tmNow.tm_min);
    else snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", dispHour, tmNow.tm_min);
    drawCenteredText(timeBuf, 98, 5, COL_WHITE);
    char secBuf[10];
    if (state.use12h) snprintf(secBuf, sizeof(secBuf), ":%02d %s", tmNow.tm_sec, ampm);
    else snprintf(secBuf, sizeof(secBuf), ":%02d", tmNow.tm_sec);
    drawCenteredText(secBuf, 146, 2, COL_CYAN);
  }

  // Bottom step pill
  _canvas->fillRoundRect(68, 184, 104, 22, 11, 0x10A2);
  char stepBuf[16];
  snprintf(stepBuf, sizeof(stepBuf), "%lu STP", (unsigned long)state.steps);
  drawCenteredText(stepBuf, 191, 1, COL_MINT);

  drawBleBadge(120, 34, state.bleConnected);
}

bool PetUi::loadImageToCanvas(const String& path) {
  if (path.isEmpty()) return false;
  File f = LittleFS.open(path, "r");
  if (!f || f.size() != (size_t)(SCREEN_W * SCREEN_H * 2)) {
    if (f) f.close();
    return false;
  }
  uint16_t* dst = _canvas->getBuffer();
  constexpr int16_t CHUNK_ROWS = 10;
  for (int16_t y = 0; y < SCREEN_H; y += CHUNK_ROWS) {
    size_t bytesNeeded = (size_t)SCREEN_W * CHUNK_ROWS * 2;
    f.read((uint8_t*)(dst + (size_t)y * SCREEN_W), bytesNeeded);
  }
  f.close();
  return true;
}

void PetUi::renderCustomClock(const struct tm& tmNow, const UiState& state, uint32_t nowMs) {
  (void)nowMs;
  const CustomClockConfig& cfg = state.customClock;
  bool hasBg = false;
  if (cfg.useBgImage && !state.currentImagePath.isEmpty()) {
    hasBg = loadImageToCanvas(state.currentImagePath);
    if (hasBg) {
      _cachedImgLoaded = false; // Canvas buffer was overwritten by custom clock
      _canvas->drawCircle(120, 120, 119, COL_BG);
    }
  }
  if (!hasBg) {
    _canvas->fillScreen(COL_BG);
  }

  uint16_t acc = cfg.accent565;

  // Ring / bezel style: 0=None, 1=60-Tick, 2=Second Arc, 3=Neon Double
  if (cfg.ringStyle == 1) {
    for (int i = 0; i < 60; i++) {
      float ang = (i * 6.0f - 90.0f) * 0.0174533f;
      bool major = (i % 5 == 0);
      _canvas->drawLine(120 + cosf(ang) * (major ? 105 : 111), 120 + sinf(ang) * (major ? 105 : 111),
                        120 + cosf(ang) * 117, 120 + sinf(ang) * 117, major ? acc : COL_DARK_RING);
    }
  } else if (cfg.ringStyle == 2) {
    float secSweep = (tmNow.tm_sec / 60.0f) * 360.0f;
    drawArcRing(120, 120, 110, 5, -90.0f, secSweep, acc);
  } else if (cfg.ringStyle == 3) {
    _canvas->drawCircle(120, 120, 116, acc);
    _canvas->drawCircle(120, 120, 111, COL_WHITE);
    float secSweep = (tmNow.tm_sec / 60.0f) * 360.0f;
    drawArcRing(120, 120, 104, 4, -90.0f, secSweep, acc);
  }

  // Format hour (12h vs 24h)
  bool use12 = cfg.is12h || state.use12h;
  int dispHour = tmNow.tm_hour;
  const char* ampm = "";
  if (use12) {
    ampm = (dispHour >= 12) ? "PM" : "AM";
    dispHour %= 12;
    if (dispHour == 0) dispHour = 12;
  }

  char dateBuf[20];
  strftime(dateBuf, sizeof(dateBuf), "%a %b %d", &tmNow);
  for (int i = 0; dateBuf[i]; i++) dateBuf[i] = toupper(dateBuf[i]);

  // Layout: 0=Digital, 1=Analog, 2=Hybrid (Analog + Digital pill)
  if (cfg.layout == 1 || cfg.layout == 2) {
    // Subtle 12-hour markers for clean analog legibility
    for (int i = 0; i < 12; i++) {
      float a = (i * 30.0f - 90.0f) * 0.0174533f;
      int16_t mx = 120 + (int16_t)(cosf(a) * 96);
      int16_t my = 120 + (int16_t)(sinf(a) * 96);
      if (hasBg) _canvas->fillCircle(mx, my, (i % 3 == 0) ? 4 : 2, COL_BG);
      _canvas->fillCircle(mx, my, (i % 3 == 0) ? 3 : 1, (i % 3 == 0) ? acc : COL_MUTED);
    }
    if (hasBg) _canvas->fillCircle(120, 120, 7, COL_BG);
    float hrAng  = (((tmNow.tm_hour % 12) + tmNow.tm_min / 60.0f) * 30.0f - 90.0f) * 0.0174533f;
    float minAng = ((tmNow.tm_min + tmNow.tm_sec / 60.0f) * 6.0f - 90.0f) * 0.0174533f;
    float secAng = (tmNow.tm_sec * 6.0f - 90.0f) * 0.0174533f;

    if (hasBg) {
      for (int w = -3; w <= 3; w++) {
        _canvas->drawLine(120 + w, 120, 120 + w + cosf(hrAng) * 53, 120 + sinf(hrAng) * 53, COL_BG);
      }
      for (int w = -2; w <= 2; w++) {
        _canvas->drawLine(120 + w, 120, 120 + w + cosf(minAng) * 83, 120 + sinf(minAng) * 83, COL_BG);
      }
    }
    for (int w = -2; w <= 2; w++) {
      _canvas->drawLine(120 + w, 120, 120 + w + cosf(hrAng) * 52, 120 + sinf(hrAng) * 52, COL_WHITE);
    }
    for (int w = -1; w <= 1; w++) {
      _canvas->drawLine(120 + w, 120, 120 + w + cosf(minAng) * 82, 120 + sinf(minAng) * 82, acc);
    }
    if (cfg.showSeconds) {
      _canvas->drawLine(120, 120, 120 + cosf(secAng) * 94, 120 + sinf(secAng) * 94, COL_PINK);
    }
    _canvas->fillCircle(120, 120, 5, COL_WHITE);

    if (cfg.layout == 2) {
      _canvas->fillRoundRect(74, 144, 92, 22, 11, COL_BG);
      _canvas->drawRoundRect(74, 144, 92, 22, 11, acc);
      char tbuf[12];
      if (use12) snprintf(tbuf, sizeof(tbuf), "%d:%02d%s", dispHour, tmNow.tm_min, ampm);
      else snprintf(tbuf, sizeof(tbuf), "%02d:%02d", dispHour, tmNow.tm_min);
      drawCenteredText(tbuf, 151, 1, COL_WHITE);
    }
    if (cfg.showDate) {
      if (hasBg) _canvas->fillRoundRect(58, 52, 124, 18, 9, COL_BG);
      drawCenteredText(dateBuf, 57, 1, acc);
    }
  } else {
    // Digital Layout
    if (hasBg) {
      _canvas->fillRoundRect(34, 62, 172, 110, 18, COL_BG);
      _canvas->drawRoundRect(34, 62, 172, 110, 18, acc);
    }
    int16_t timeY = cfg.showDate ? 98 : 88;
    if (cfg.showDate) {
      drawCenteredText(dateBuf, 70, 2, acc);
    }
    char timeBuf[10];
    if (use12) snprintf(timeBuf, sizeof(timeBuf), "%d:%02d", dispHour, tmNow.tm_min);
    else snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", dispHour, tmNow.tm_min);
    drawCenteredText(timeBuf, timeY, 5, COL_WHITE);

    if (cfg.showSeconds || use12) {
      char subBuf[12];
      if (cfg.showSeconds && use12) snprintf(subBuf, sizeof(subBuf), ":%02d %s", tmNow.tm_sec, ampm);
      else if (cfg.showSeconds) snprintf(subBuf, sizeof(subBuf), ":%02d", tmNow.tm_sec);
      else snprintf(subBuf, sizeof(subBuf), "%s", ampm);
      drawCenteredText(subBuf, timeY + 48, 2, acc);
    }
  }

  if (cfg.showSteps) {
    _canvas->fillRoundRect(68, 184, 104, 22, 11, COL_BG);
    char stepBuf[16];
    snprintf(stepBuf, sizeof(stepBuf), "%lu STP", (unsigned long)state.steps);
    drawCenteredText(stepBuf, 191, 1, COL_MINT);
  }
  drawBleBadge(120, 34, state.bleConnected);
}

void PetUi::renderStopwatch(const UiState& state, uint32_t nowMs) {
  _canvas->fillScreen(COL_BG);

  if (state.timerMode) {
    bool alertPulse = state.timerDone && ((nowMs / 250) % 2 == 0);
    uint16_t col = state.timerDone ? (alertPulse ? COL_AMBER : COL_PINK) : (state.swRunning ? COL_CYAN : COL_MUTED);
    if (state.timerDone) {
      _canvas->drawCircle(120, 120, 118, col);
    }
    drawArcRing(120, 120, 108, 10, 0, 360, COL_DARK_RING);
    float pct = state.timerSetMs > 0 ? (float)state.timerLeftMs / (float)state.timerSetMs : 0.0f;
    if (pct > 0.0f) drawArcRing(120, 120, 108, 10, -90.0f, pct * 360.0f, col);

    drawCenteredText(state.timerDone ? "TIME UP!" : "TIMER", 54, 2, col);
    uint32_t setSec = state.timerSetMs / 1000;
    char setBuf[16];
    snprintf(setBuf, sizeof(setBuf), "SET %02lu:%02lu", (unsigned long)(setSec / 60), (unsigned long)(setSec % 60));
    drawCenteredText(setBuf, 76, 1, COL_MUTED);
    uint32_t totalSec = (state.timerLeftMs + 999) / 1000;
    char tbuf[12];
    snprintf(tbuf, sizeof(tbuf), "%02lu:%02lu", (unsigned long)(totalSec / 60), (unsigned long)(totalSec % 60));
    drawCenteredText(tbuf, 100, 4, COL_WHITE);
    drawCenteredText(state.swRunning ? "Touch/Shake: Pause" : "Touch/Shake: Start", 160, 1, COL_MUTED);
    drawCenteredText("Hold D0: Reset/Swap", 176, 1, COL_MUTED);
  } else {
    uint16_t col = state.swRunning ? COL_MINT : COL_CYAN;
    drawArcRing(120, 120, 108, 8, 0, 360, COL_DARK_RING);
    float secSweep = ((state.swElapsedMs % 60000) / 60000.0f) * 360.0f;
    drawArcRing(120, 120, 108, 8, -90.0f, secSweep, col);

    drawCenteredText("STOPWATCH", 58, 2, col);
    uint32_t tenths = (state.swElapsedMs / 100) % 10;
    uint32_t totalSec = state.swElapsedMs / 1000;
    char sbuf[16];
    snprintf(sbuf, sizeof(sbuf), "%02lu:%02lu.%lu", (unsigned long)((totalSec / 60) % 100), (unsigned long)(totalSec % 60), (unsigned long)tenths);
    drawCenteredText(sbuf, 104, 3, COL_WHITE);
    drawCenteredText(state.swRunning ? "Touch/Shake: Pause" : "Touch/Shake: Start", 160, 1, COL_MUTED);
    drawCenteredText("Hold D0: Reset/Timer", 178, 1, COL_MUTED);
  }
  drawBleBadge(120, 34, state.bleConnected);
}

void PetUi::renderAlertOverlay(const UiState& state, uint32_t nowMs) {
  bool flash = state.findWatchFlash && ((nowMs / 200) % 2 == 0);
  uint16_t borderCol = flash ? COL_AMBER : COL_CYAN;
  _canvas->drawCircle(120, 120, 116, borderCol);
  _canvas->drawCircle(120, 120, 113, borderCol);

  _canvas->fillRoundRect(26, 68, 188, 104, 16, COL_BG);
  _canvas->drawRoundRect(26, 68, 188, 104, 16, borderCol);

  drawCenteredText(state.alertTitle.length() ? state.alertTitle : String("ALERT"), 84, 2, borderCol);
  String body = state.alertBody;
  if (body.length() > 18) body = body.substring(0, 18);
  drawCenteredText(body, 120, 2, COL_WHITE);
  drawCenteredText("Tap to dismiss", 150, 1, COL_MUTED);
}

void PetUi::renderSteps(const UiState& state, uint32_t nowMs) {
  _canvas->fillScreen(COL_BG);

  // Track background ring
  drawArcRing(120, 120, 106, 12, 0, 360, COL_DARK_RING);

  float pct = state.stepGoal > 0 ? (float)state.steps / (float)state.stepGoal : 0.0f;
  if (pct > 1.0f) pct = 1.0f;

  uint16_t ringCol = COL_CYAN;
  if (pct >= 1.0f) ringCol = COL_AMBER;
  else if (pct >= 0.6f) ringCol = COL_MINT;

  if (pct > 0.0f) {
    drawArcRing(120, 120, 106, 12, -90.0f, pct * 360.0f, ringCol);
  }

  // Step pulse indicator
  bool stepPulse = (nowMs - state.lastStepFlashMs) < 350;
  _canvas->fillCircle(120, 44, stepPulse ? 7 : 4, stepPulse ? COL_MINT : COL_MUTED);
  drawCenteredText("STEPS", 58, 2, COL_MUTED);

  char stepBuf[12];
  snprintf(stepBuf, sizeof(stepBuf), "%lu", (unsigned long)state.steps);
  drawCenteredText(stepBuf, 90, stepBuf[4] ? 4 : 5, COL_WHITE);

  // Goal & Distance/Calories estimate (avg 0.72m stride, ~0.04 kcal/step)
  float distKm = (state.steps * 0.72f) / 1000.0f;
  uint32_t kcal = (uint32_t)(state.steps * 0.04f);

  char goalBuf[24];
  snprintf(goalBuf, sizeof(goalBuf), "GOAL %lu (%d%%)", (unsigned long)state.stepGoal, (int)(pct * 100));
  drawCenteredText(goalBuf, 146, 1, ringCol);

  char statBuf[28];
  snprintf(statBuf, sizeof(statBuf), "%.2f km | %lu kcal", distKm, (unsigned long)kcal);
  drawCenteredText(statBuf, 170, 1, COL_SKY);

  drawBleBadge(120, 198, state.bleConnected);
}

void PetUi::renderGallery(UiState& state, uint32_t nowMs) {
  if (state.galleryCount == 0 || state.currentImagePath.isEmpty()) {
    _canvas->fillScreen(COL_BG);
    _canvas->drawCircle(120, 120, 114, COL_VIOLET);
    drawCenteredText("NO IMAGES YET", 76, 2, COL_VIOLET);
    drawCenteredText("Connect via App:", 112, 1, COL_MUTED);
    drawCenteredText(BLE_DEVICE_NAME, 130, 2, COL_CYAN);
    drawCenteredText("Bluetooth BLE", 160, 1, COL_MINT);
    return;
  }

  bool wantOverlay = (nowMs < state.imageOverlayUntilMs);
  if (_overlayVisible && !wantOverlay) {
    // Overlay just expired -> redraw clean image once without the pill
    state.imageDirty = true;
  }

  // Only decode from LittleFS if the active image path changed or overlay cleared
  if (state.imageDirty || _cachedImgPath != state.currentImagePath || !_cachedImgLoaded) {
    if (loadImageToCanvas(state.currentImagePath)) {
      _cachedImgPath = state.currentImagePath;
      _cachedImgLoaded = true;
      state.imageDirty = false;
    } else {
      _canvas->fillScreen(COL_BG);
      drawCenteredText("IMAGE ERROR", 104, 2, COL_AMBER);
      _cachedImgLoaded = false;
      _cachedImgPath = "";
    }
  }

  // Clean circular bezel frame
  _canvas->drawCircle(120, 120, 119, COL_BG);
  _canvas->drawCircle(120, 120, 118, 0x2104);

  // Brief index overlay right after switching images
  _overlayVisible = wantOverlay;
  if (wantOverlay) {
    _canvas->fillRoundRect(58, 188, 124, 24, 12, COL_BG);
    _canvas->drawRoundRect(58, 188, 124, 24, 12, COL_CYAN);
    char label[24];
    snprintf(label, sizeof(label), "%d/%d", state.galleryIndex + 1, state.galleryCount);
    drawCenteredText(label, 196, 1, COL_WHITE);
  }
}

void PetUi::showSplash(const char* title, const char* line1, const char* line2, uint16_t accent) {
  if (!_canvas) return;
  _canvas->fillScreen(COL_BG);
  _canvas->drawCircle(120, 120, 114, accent);
  drawCenteredText(title, 76, 2, accent);
  if (line1) drawCenteredText(line1, 112, 2, COL_WHITE);
  if (line2) drawCenteredText(line2, 146, 1, COL_MUTED);
  flushCanvas();
  invalidateImageCache();
}

void PetUi::sleepDisplay() {
  if (!_display || !_canvas) return;
  _canvas->fillScreen(COL_BG);
  flushCanvas();
  _display->sendCommand(GC9A01A_DISPOFF);
  _display->sendCommand(GC9A01A_SLPIN);
  delay(80);
}

void PetUi::drawArcRing(int16_t cx, int16_t cy, int16_t r, int16_t thickness,
                        float startDeg, float sweepDeg, uint16_t color) {
  if (sweepDeg <= 0.0f) return;
  if (sweepDeg > 360.0f) sweepDeg = 360.0f;

  // Step 2 degrees for smooth rounded arc
  int16_t halfT = thickness / 2;
  float step = 2.5f;
  for (float a = 0.0f; a <= sweepDeg; a += step) {
    float rad = (startDeg + a) * 0.0174533f;
    int16_t px = cx + (int16_t)roundf(cosf(rad) * r);
    int16_t py = cy + (int16_t)roundf(sinf(rad) * r);
    _canvas->fillCircle(px, py, halfT, color);
  }
}

void PetUi::drawCenteredText(const String& text, int16_t y, uint8_t size, uint16_t color) {
  _canvas->setTextSize(size);
  _canvas->setTextColor(color);
  int16_t x1, y1;
  uint16_t w, h;
  _canvas->getTextBounds(text, 0, y, &x1, &y1, &w, &h);
  int16_t x = (SCREEN_W - (int16_t)w) / 2;
  _canvas->setCursor(x, y);
  _canvas->print(text);
}

void PetUi::drawBleBadge(int16_t cx, int16_t cy, bool connected) {
  if (!connected) return;
  _canvas->fillCircle(cx, cy, 4, COL_SKY);
  _canvas->drawCircle(cx, cy, 8, COL_SKY);
}
