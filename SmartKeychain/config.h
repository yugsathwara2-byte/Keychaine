#pragma once
#include <Arduino.h>

// ============================================================
// 14-Pin ESP32-S3 Mini / XIAO ESP32S3 Pinout Configuration
// (Pins: D0-D10 + VUSB, GND, 3V3, plus BAT+/BAT- pads)
// ============================================================

// GC9A01 7-Pin 240x240 Round IPS TFT (SPI - FSPI)
constexpr int8_t PIN_TFT_SCK  = 7;   // D8  (GPIO7)  -> Display SCL / SCK
constexpr int8_t PIN_TFT_MOSI = 9;   // D10 (GPIO9)  -> Display SDA / MOSI
constexpr int8_t PIN_TFT_MISO = -1;  // Not used (write-only display)
constexpr int8_t PIN_TFT_CS   = 8;   // D9  (GPIO8)  -> Display CS
constexpr int8_t PIN_TFT_DC   = 3;   // D2  (GPIO3)  -> Display DC / RS
constexpr int8_t PIN_TFT_RST  = 2;   // D1  (GPIO2)  -> Display RES / RST
constexpr int8_t PIN_TFT_BL   = -1;  // 7-pin GC9A01 has no BLK pin (tied to VCC)

// MPU-6050 6-Axis IMU (I2C + RTC Wake Interrupt)
constexpr int8_t PIN_I2C_SDA  = 5;   // D4  (GPIO5)  -> MPU6050 SDA
constexpr int8_t PIN_I2C_SCL  = 6;   // D5  (GPIO6)  -> MPU6050 SCL
constexpr int8_t PIN_MPU_INT  = 4;   // D3  (GPIO4)  -> MPU6050 INT (RTC deep-sleep wake)

// Mode / Action Button (Built-in BOOT button = GPIO0)
constexpr int8_t PIN_BTN_MODE = 0;   // Active LOW with internal pull-up

// Touch Sensor / External Stopwatch & Action Button on D0 (GPIO1 = Touch T1)
// 0 = Built-in ESP32-S3 capacitive touch (just solder a wire / copper pad to D0!)
// 1 = TTP223 capacitive touch module (VCC->3V3, GND->GND, I/O->D0, active HIGH)
// 2 = Physical tactile push button (D0 -> GND, active LOW with INPUT_PULLUP)
constexpr int8_t  PIN_TOUCH_BTN     = 1;
constexpr uint8_t TOUCH_SENSOR_MODE = 1;     // 0=Bare D0 Touch, 1=TTP223 Module, 2=Push Button
constexpr bool    TTP223_ACTIVE_LOW = false; // Set true ONLY if your TTP223 outputs LOW when touched (pad A bridged)

// Display Dimensions & Rotation (0=0°, 1=90°, 2=180°, 3=270°)
constexpr int16_t SCREEN_W     = 240;
constexpr int16_t SCREEN_H     = 240;
constexpr uint8_t TFT_ROTATION = 2;  // 180 degrees rotated

// Pet Eye Tilt Direction (+1 or -1 to match your physical display + MPU-6050 orientation)
constexpr int8_t EYE_DIR_X = -1;
constexpr int8_t EYE_DIR_Y = 1;

// SPI Speed (40 MHz is crisp and stable on short jumper/PCB wires)
constexpr uint32_t TFT_SPI_FREQ = 40000000;

// ============================================================
// Bluetooth LE (BLE) & Real-Time Clock Configuration
// ============================================================
constexpr char BLE_DEVICE_NAME[] = "Keychain-Pet";

constexpr char BLE_SERVICE_UUID[]     = "4fafc201-1fb5-459e-8fcc-c5c9c331914b";
constexpr char BLE_CHAR_CMD_UUID[]    = "beb5483e-36e1-4688-b7f5-ea07361b26a8";
constexpr char BLE_CHAR_STATUS_UUID[] = "1c95d5e3-d8f7-413a-bf3d-7a2e5d7be87e";
constexpr char BLE_CHAR_IMG_UUID[]    = "d4e0e0d0-1a2b-11e9-ab14-d663bd873d93";

// POSIX Timezone string (Note: POSIX signs are inverted, e.g. IST +5:30 = "IST-5:30", UTC = "UTC0")
constexpr char TIMEZONE_POSIX[] = "IST-5:30";

// ============================================================
// Power, Sleep & Gesture Timing Defaults (ms)
// ============================================================
constexpr uint32_t DEFAULT_DIM_MS        = 15000;  // Dim screen after 15s idle
constexpr uint32_t DEFAULT_SLEEP_MS      = 35000;  // Deep sleep after 35s idle (when BLE disconnected)
constexpr uint8_t  DEFAULT_BRIGHTNESS    = 210;    // 0-255
constexpr uint8_t  DEFAULT_MOT_THRESHOLD = 6;      // ~12 mg wake sensitivity (1 LSB ≈ 2 mg)
constexpr uint32_t DEFAULT_STEP_GOAL     = 5000;

// ============================================================
// UI Operating Modes (Desk Bot / Keychain First!)
// ============================================================
enum KeychainMode : uint8_t {
  MODE_PET = 0,
  MODE_CLOCK,
  MODE_STEPS,
  MODE_STOPWATCH,
  MODE_GALLERY,
  MODE_COUNT
};

struct CustomClockConfig {
  uint8_t  layout      = 0;      // 0=Digital, 1=Analog, 2=Hybrid
  uint8_t  ringStyle   = 2;      // 0=None, 1=Ticks, 2=Second Arc, 3=Neon Double
  uint16_t accent565   = 0x07FF; // RGB565 accent color
  bool     is12h       = false;  // 12-hour AM/PM vs 24-hour
  bool     showDate    = true;
  bool     showSteps   = true;
  bool     showSeconds = true;
  bool     useBgImage  = false;  // Overlay clock on current Gallery image
};
