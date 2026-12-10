# Desk Bot Keychain (14-Pin XIAO ESP32-S3 + GC9A01 + MPU-6050)

A pocket **Desk Bot / Keychain companion** over **Bluetooth Low Energy (BLE)** so your Android phone stays connected to its normal Wi-Fi / 4G / 5G internet while controlling your Desk Bot!

### Features
1. **Mochi-style Desk Bot Pet** — Tilt-tracking eyes, natural blinking, dizzy/happy/love/sleepy reactions (boots directly into Desk Bot mode or resumes your last screen).
2. **Desk Clock Gallery + Custom Clock Designer** — Switch between **Cyber Ring**, **Classic Analog**, **Minimal Bold**, **Retro Neon**, and your **Custom Clock Face** (Digital / Analog / Hybrid layout, accent color, bezel ring style, global **12h AM/PM or 24h** format, Date/Steps/Seconds toggles, and optional **Photo Wallpaper** background). Time persists across deep sleep (hardware RTC) and reboots (NVS flash checkpoints).
3. **Stopwatch & Countdown Timer** — Built-in stopwatch and quick countdown timers (`1m`, `3m`, `5m`, `10m`) controllable from both the keychain (`BOOT` / shake) and the Android app.
4. **Alerts & Find Bot** — Push custom reminder/alert banners from your phone or flash the screen (`Find Bot`).
5. **Fitness Step Counter** — Real-time MPU-6050 pedometer with circular daily goal ring, distance (km), calories, and milestone celebrations.
6. **Custom Round Photo Gallery** — Upload multiple 240×240 images over BLE directly from the Android app (crop/zoom/pan), switch between them, set one as your custom clock background, or delete them.
7. **Deep Sleep + Motion Wake** — Enters deep sleep after 35s of stillness when disconnected (while keeping the internal RTC clock running); wakes instantly when picked up via MPU-6050 hardware `INT` (`D3` / `GPIO4`).

---

## 1. Wiring Diagram

See [wiring_diagram.png](wiring_diagram.png) and [perfboard_layout.png](perfboard_layout.png).

### GC9A01 7-Pin 1.28" Round TFT Display -> 14-Pin XIAO ESP32-S3 (`D0–D10`)
| GC9A01 Pin | Board Pin Label | ESP32-S3 GPIO | Notes |
|---|---|---|---|
| `GND` | `GND` | Ground | Common Ground |
| `VCC` | `3V3` | 3.3V | Power (also powers backlight on 7-pin display) |
| `SCL` (SCK) | `D8` | `GPIO 7` | SPI Clock |
| `SDA` (MOSI) | `D10` | `GPIO 9` | SPI Data |
| `RES` (RST) | `D1` | `GPIO 2` | Display Reset |
| `DC` | `D2` | `GPIO 3` | Data / Command |
| `CS` | `D9` | `GPIO 8` | Chip Select |

### MPU-6050 (GY-521) -> 14-Pin XIAO ESP32-S3 (`D0–D10`)
| MPU-6050 Pin | Board Pin Label | ESP32-S3 GPIO | Notes |
|---|---|---|---|
| `VCC` | `3V3` | 3.3V | Power (3.3V) |
| `GND` | `GND` | Ground | Common Ground |
| `SDA` | `D4` | `GPIO 5` | I2C Data |
| `SCL` | `D5` | `GPIO 6` | I2C Clock |
| `INT` | `D3` | `GPIO 4` | RTC GPIO4 — wakes ESP32-S3 from deep sleep |

### Optional Touch Sensor / Action Button -> 14-Pin XIAO ESP32-S3 (`D0`)
You have a completely free RTC/Touch pin **`D0` (`GPIO 1` / `T1`)**! Default in `config.h` is **Option B (TTP223 module)**, or change `TOUCH_SENSOR_MODE`:
- **Option A (Built-in ESP32-S3 Capacitive Touch — `TOUCH_SENSOR_MODE = 0`):** Solder a wire from **`D0`** to a small copper foil tape pad, brass screw, or metal keychain ring.
- **Option B (TTP223 Touch Module — `TOUCH_SENSOR_MODE = 1`):** `VCC -> 3V3`, `GND -> GND`, `I/O -> D0`.
- **Option C (Mini Tactile Push Button — `TOUCH_SENSOR_MODE = 2`):** Wire button between **`D0`** and **`GND`**.

### LiPo Battery (3.7V Single-Cell) + Slide Switch
- Solder LiPo **`–` (Black)** to **`BAT-`** on the underside of the board.
- Solder LiPo **`+` (Red)** to the **middle pin (COM)** of your 3-pin slide switch, and one outer switch pin to **`BAT+`** on the underside of the board.

---

## 2. Firmware Upload (Arduino IDE)

1. Install **`Adafruit GC9A01A`**, **`Adafruit GFX Library`**, and **`Adafruit BusIO`** in Library Manager *(all BLE & LittleFS libraries are built into the ESP32 core)*.
2. Open [SmartKeychain.ino](SmartKeychain/SmartKeychain.ino).
3. Select **Board: `XIAO_ESP32S3`**, **USB CDC On Boot: `Enabled`**, **Partition Scheme: `Default 8M with spiffs`** (or `4M with spiffs`).
4. Click **Upload**.

---

## 3. Android App Options

### Option A: Native Android Kotlin App (`AndroidApp/`)
- Open `AndroidApp/` in **Android Studio**, connect your Android phone via USB debugging, and click **Run** to install the native APK (`Smart Keychain`).
- Or push this repo to GitHub—the included [.github/workflows/build-apk.yml](.github/workflows/build-apk.yml) workflow automatically builds `app-debug.apk`.

### Option B: Instant Web Bluetooth Android App (`WebBleApp/`)
- Host `WebBleApp/` on any HTTPS URL (e.g. GitHub Pages or Netlify) and open it in **Android Chrome** -> tap **Connect BLE** -> optionally tap **Add to Home Screen** to install as an app.

---

## 4. Physical, Touch (`D0`) & Motion Controls
- **Touch Sensor (`D0` / `GPIO 1`) — Single Touch**:
  - Alert / Timer Alarm active: Dismiss immediately.
  - In **Desk Bot** mode: **Pet Mochi!** (triggers heart-eyes + rosy blush reaction).
  - In **Clock** mode: Cycle through all **5 Clock Faces** (including your Custom Clock Face).
  - In **Timer / Stopwatch** mode: **Instant Start / Pause**.
  - In **Steps** mode: Open Stopwatch / Timer.
  - In **Photos** mode: Next uploaded image.
- **Touch Sensor (`D0`) — Double Touch**: Cycle **Desk Bot → Clock → Steps → Timer/Stopwatch → Photos**.
- **Touch Sensor (`D0`) — Long Hold (~0.85s)**:
  - In **Timer / Stopwatch** mode: Reset, or toggle **Stopwatch ↔ Countdown Timer** when stopped at zero.
  - In **Clock** mode: Toggle **12h AM/PM ↔ 24h** format.
  - In **Desk Bot / Steps / Photos**: Jump straight into **Stopwatch / Timer**.
- **Double-tap case (MPU-6050)** *(or short-press `BOOT`)*: Dismiss alert/alarm, or cycle **Desk Bot → Clock → Steps → Timer/Stopwatch → Photos**.
- **Shake**: Dizzy reaction (Desk Bot), next Clock Face (Clock), Start/Pause (Timer/Stopwatch), next photo (Photos).
- **Long-press `BOOT` (~1.0s)**: Cycle Clock Face (in Clock mode), Reset Stopwatch/Timer (in Timer mode), or show Bluetooth status.
- **Charging Sleep Mode (Hold `BOOT` ~2.6s OR tap `Enter Charging Sleep Mode` in App)**: Sleeps Display (`SLPIN`), MPU-6050 (`5 µA`), BLE, and ESP32-S3 while plugged in to charge; press `BOOT` or tap the TTP223 (`D0`) to wake.
