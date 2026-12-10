#include "mpu6050_driver.h"
#include <math.h>

// MPU-6050 Register Map
static constexpr uint8_t REG_SMPLRT_DIV    = 0x19;
static constexpr uint8_t REG_CONFIG        = 0x1A;
static constexpr uint8_t REG_GYRO_CONFIG   = 0x1B;
static constexpr uint8_t REG_ACCEL_CONFIG  = 0x1C;
static constexpr uint8_t REG_ACCEL_CONFIG2 = 0x1D;
static constexpr uint8_t REG_MOT_THR       = 0x1F;
static constexpr uint8_t REG_MOT_DUR       = 0x20;
static constexpr uint8_t REG_INT_PIN_CFG   = 0x37;
static constexpr uint8_t REG_INT_ENABLE    = 0x38;
static constexpr uint8_t REG_INT_STATUS    = 0x3A;
static constexpr uint8_t REG_ACCEL_XOUT_H  = 0x3B;
static constexpr uint8_t REG_MOT_DETECT_CT = 0x69;
static constexpr uint8_t REG_PWR_MGMT_1    = 0x6B;
static constexpr uint8_t REG_PWR_MGMT_2    = 0x6C;
static constexpr uint8_t REG_WHO_AM_I      = 0x75;

bool Mpu6050Driver::begin(int8_t sda, int8_t scl, int8_t intPin) {
  _intPin = intPin;
  if (_intPin >= 0) {
    pinMode(_intPin, INPUT_PULLDOWN);
  }

  Wire.begin(sda, scl);
  Wire.setClock(400000);

  // Probe 0x68 (AD0=LOW) then 0x69 (AD0=HIGH)
  _connected = false;
  for (uint8_t candidate : { uint8_t(0x68), uint8_t(0x69) }) {
    Wire.beginTransmission(candidate);
    if (Wire.endTransmission() == 0) {
      _addr = candidate;
      _connected = true;
      break;
    }
  }

  if (!_connected) {
    Serial.println("[MPU6050] Not detected on I2C!");
    return false;
  }

  _whoAmI = readReg(REG_WHO_AM_I);
  Serial.printf("[MPU6050] Detected at 0x%02X (WHO_AM_I=0x%02X)\n", _addr, _whoAmI);

  // Wake from sleep/cycle mode, select PLL X-gyro clock
  writeReg(REG_PWR_MGMT_1, 0x01);
  delay(20);
  writeReg(REG_PWR_MGMT_2, 0x00); // All accel + gyro axes active

  // Sample rate = 1 kHz / (1 + 19) = 50 Hz; DLPF ~21 Hz
  writeReg(REG_CONFIG, 0x04);
  writeReg(REG_SMPLRT_DIV, 19);

  // Gyro ±500 deg/s (65.5 LSB/(deg/s)), Accel ±4g (8192 LSB/g)
  writeReg(REG_GYRO_CONFIG, 0x08);
  writeReg(REG_ACCEL_CONFIG, 0x08);

  // Disable interrupts while active
  writeReg(REG_INT_ENABLE, 0x00);
  clearInterrupt();

  _lastSampleMs = millis();
  _lastMotionMs = millis();
  return true;
}

void Mpu6050Driver::update(uint32_t nowMs) {
  _data.shook = false;
  _data.doubleTapped = false;
  _data.stepDetected = false;
  _data.activeMotion = false;

  if (!_connected) return;
  if (nowMs - _lastSampleMs < 20) return; // 50 Hz

  float dt = (nowMs - _lastSampleMs) * 0.001f;
  if (dt > 0.2f) dt = 0.02f;
  _lastSampleMs = nowMs;

  uint8_t raw[14];
  if (!readRegs(REG_ACCEL_XOUT_H, 14, raw)) return;

  auto s16 = [&](int idx) -> int16_t {
    return (int16_t)((raw[idx] << 8) | raw[idx + 1]);
  };

  // ±4g => 8192 LSB/g ; ±500 dps => 65.5 LSB/dps
  _data.ax = s16(0)  / 8192.0f;
  _data.ay = s16(2)  / 8192.0f;
  _data.az = s16(4)  / 8192.0f;
  _data.tempC = s16(6) / 340.0f + 36.53f;
  _data.gx = s16(8)  / 65.5f;
  _data.gy = s16(10) / 65.5f;
  _data.gz = s16(12) / 65.5f;

  float mag = sqrtf(_data.ax * _data.ax + _data.ay * _data.ay + _data.az * _data.az);
  _data.accelMag = mag;

  // Complementary filter for smooth eye tracking & tilt response
  float accPitch = atan2f(_data.ax, sqrtf(_data.ay * _data.ay + _data.az * _data.az)) * 57.2958f;
  float accRoll  = atan2f(_data.ay, _data.az) * 57.2958f;

  _data.pitch = 0.92f * (_data.pitch + _data.gy * dt) + 0.08f * accPitch;
  _data.roll  = 0.92f * (_data.roll  + _data.gx * dt) + 0.08f * accRoll;
  _data.pitch = constrain(_data.pitch, -89.0f, 89.0f);
  _data.roll  = constrain(_data.roll, -89.0f, 89.0f);

  float gyroMag = sqrtf(_data.gx * _data.gx + _data.gy * _data.gy + _data.gz * _data.gz);

  // Detect any meaningful user handling so screen stays awake
  if (fabsf(mag - 1.0f) > 0.08f || gyroMag > 25.0f) {
    _data.activeMotion = true;
    _lastMotionMs = nowMs;
  }

  processPedometer(mag, nowMs);
  processGestures(mag, gyroMag, nowMs);
}

void Mpu6050Driver::processPedometer(float magG, uint32_t nowMs) {
  // Remove DC gravity via slow exponential average, then smooth high-freq jitter
  _lpMag = 0.90f * _lpMag + 0.10f * magG;
  float hp = magG - _lpMag;
  _hpMag = 0.65f * _hpMag + 0.35f * hp;

  // Step cadence bounds: 260 ms (fast run) to 1800 ms (slow walk)
  constexpr float STEP_ARM_THRESHOLD  = 0.16f;
  constexpr float STEP_FIRE_THRESHOLD = 0.04f;

  if (!_stepArmed && _hpMag > STEP_ARM_THRESHOLD) {
    _stepArmed = true;
  } else if (_stepArmed && _hpMag < STEP_FIRE_THRESHOLD && _prevHp >= STEP_FIRE_THRESHOLD) {
    _stepArmed = false;
    uint32_t elapsed = nowMs - _lastStepMs;
    if (elapsed >= 260) {
      _data.stepDetected = true;
      _lastStepMs = nowMs;
    }
  }
  _prevHp = _hpMag;
}

void Mpu6050Driver::processGestures(float magG, float gyroMag, uint32_t nowMs) {
  float deltaMag = fabsf(magG - _prevMag);
  _prevMag = magG;

  // Shake detection: repeated high acceleration/rotation spikes within 650 ms
  if (magG > 2.05f || gyroMag > 320.0f) {
    if (nowMs - _lastShakeMs < 450) {
      _shakeHits++;
    } else {
      _shakeHits = 1;
    }
    _lastShakeMs = nowMs;

    if (_shakeHits >= 3) {
      _data.shook = true;
      _shakeHits = 0;
    }
  }

  // Double-tap / double-knock detection: two crisp impulses on the case spaced 120–450 ms apart
  // (Suppressed right after a shake so shaking doesn't trigger taps)
  if (nowMs - _lastTapCooldownMs > 600 && _shakeHits < 2) {
    if (deltaMag > 0.48f && gyroMag < 200.0f) {
      if (_firstTapMs == 0) {
        _firstTapMs = nowMs;
      } else {
        uint32_t gap = nowMs - _firstTapMs;
        if (gap >= 120 && gap <= 450) {
          _data.doubleTapped = true;
          _firstTapMs = 0;
          _lastTapCooldownMs = nowMs;
        } else if (gap > 450) {
          _firstTapMs = nowMs;
        }
      }
    }
  }
  if (_firstTapMs != 0 && (nowMs - _firstTapMs > 480)) {
    _firstTapMs = 0;
  }
}

void Mpu6050Driver::enterLowPowerMotionWake(uint8_t motThreshold, uint8_t motDurationMs) {
  if (!_connected) return;

  // 1. Wake sensor cleanly & leave accel running (gyro off)
  writeReg(REG_PWR_MGMT_1, 0x08); // TEMP_DIS = 1, continuous clock
  writeReg(REG_PWR_MGMT_2, 0x07); // Gyro XYZ standby, Accel XYZ active
  delay(20);

  if (_whoAmI == 0x70 || _whoAmI == 0x71) {
    // MPU-6500 / clone variant (WHO_AM_I=0x70): uses ACCEL_INTEL_CTRL (0x69)=0xC0 & WOM_THR (4mg/LSB)
    writeReg(REG_SMPLRT_DIV, 19);    // 50 Hz accel sampling
    writeReg(REG_ACCEL_CONFIG, 0x00);  // ±2g
    writeReg(REG_ACCEL_CONFIG2, 0x05); // 10 Hz accel DLPF
    delay(40);
    writeReg(REG_MOT_THR, max<uint8_t>(8, motThreshold)); // ~32 mg Wake-On-Motion threshold
    writeReg(REG_MOT_DETECT_CT, 0xC0); // ACCEL_INTEL_EN (bit7) | ACCEL_INTEL_MODE compare prev (bit6)
  } else {
    // Classic MPU-6050 (WHO_AM_I=0x68): ±2g + 5 Hz Digital High-Pass Filter
    writeReg(REG_SMPLRT_DIV, 19);
    writeReg(REG_CONFIG, 0x03);
    writeReg(REG_ACCEL_CONFIG, 0x01); // ±2g, ACCEL_HPF = 5 Hz
    delay(55);
    writeReg(REG_MOT_THR, motThreshold);
    writeReg(REG_MOT_DUR, motDurationMs);
    writeReg(REG_MOT_DETECT_CT, 0x15);
  }

  // Latch INT active HIGH until INT_STATUS is read (or ESP32 wakes)
  writeReg(REG_INT_PIN_CFG, 0x20);
  clearInterrupt();
  writeReg(REG_INT_ENABLE, 0x40); // MOT_EN / WOM_EN
  delay(5);
}

void Mpu6050Driver::enterDeepOffSleep() {
  if (!_connected) return;
  writeReg(REG_INT_ENABLE, 0x00);
  clearInterrupt();
  writeReg(REG_PWR_MGMT_1, 0x48); // SLEEP = 1, TEMP_DIS = 1 (~5 uA)
}

void Mpu6050Driver::clearInterrupt() {
  if (!_connected) return;
  (void)readReg(REG_INT_STATUS);
}

bool Mpu6050Driver::writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(_addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool Mpu6050Driver::readRegs(uint8_t reg, uint8_t count, uint8_t* dest) {
  Wire.beginTransmission(_addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;

  uint8_t got = Wire.requestFrom(_addr, count);
  if (got != count) return false;

  for (uint8_t i = 0; i < count; i++) {
    dest[i] = Wire.read();
  }
  return true;
}

uint8_t Mpu6050Driver::readReg(uint8_t reg) {
  uint8_t v = 0;
  readRegs(reg, 1, &v);
  return v;
}
