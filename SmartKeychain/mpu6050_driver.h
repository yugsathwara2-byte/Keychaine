#pragma once
#include <Arduino.h>
#include <Wire.h>

struct ImuData {
  // Accelerometer in g
  float ax = 0.0f;
  float ay = 0.0f;
  float az = 1.0f;
  float accelMag = 1.0f;

  // Gyroscope in deg/s
  float gx = 0.0f;
  float gy = 0.0f;
  float gz = 0.0f;

  // Filtered orientation angles in degrees (-90..90)
  float pitch = 0.0f;
  float roll  = 0.0f;

  // Die temperature in Celsius
  float tempC = 25.0f;

  // Instantaneous gesture flags (cleared each update or read)
  bool shook = false;
  bool doubleTapped = false;
  bool stepDetected = false;
  bool activeMotion = false;
};

class Mpu6050Driver {
public:
  bool begin(int8_t sda, int8_t scl, int8_t intPin);
  bool isConnected() const { return _connected; }

  // Polls sensor (~50 Hz recommended), updates tilt, gestures & pedometer
  void update(uint32_t nowMs);

  // Configures hardware Motion Interrupt for ESP32-S3 deep sleep
  void enterLowPowerMotionWake(uint8_t motThreshold, uint8_t motDurationMs = 1);

  // Puts MPU-6050 into true hardware SLEEP (~5 uA) for Charging Sleep Mode
  void enterDeepOffSleep();

  // Clears latched hardware interrupt pin
  void clearInterrupt();

  const ImuData& data() const { return _data; }
  uint32_t lastMotionMs() const { return _lastMotionMs; }

private:
  bool writeReg(uint8_t reg, uint8_t val);
  bool readRegs(uint8_t reg, uint8_t count, uint8_t* dest);
  uint8_t readReg(uint8_t reg);

  void processPedometer(float magG, uint32_t nowMs);
  void processGestures(float magG, float gyroMag, uint32_t nowMs);

  uint8_t _addr = 0x68;
  uint8_t _whoAmI = 0x68;
  int8_t  _intPin = -1;
  bool    _connected = false;

  ImuData  _data;
  uint32_t _lastSampleMs = 0;
  uint32_t _lastMotionMs = 0;

  // Pedometer state (band-passed magnitude peak detector)
  float    _lpMag = 1.0f;
  float    _hpMag = 0.0f;
  float    _prevHp = 0.0f;
  bool     _stepArmed = false;
  uint32_t _lastStepMs = 0;

  // Shake & double-tap state
  uint32_t _lastShakeMs = 0;
  uint8_t  _shakeHits = 0;
  uint32_t _firstTapMs = 0;
  uint32_t _lastTapCooldownMs = 0;
  float    _prevMag = 1.0f;
};
