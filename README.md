# ARCADE OS — CYD (`ESP32-2432S028R`)

A full-color 320×240 touchscreen arcade console and utility suite built for the **ESP32 Cheap Yellow Display (CYD)** dual-USB variant (`ESP32-2432S028R`, ILI9341 + XPT2046 resistive touch).

Ported and upgraded from a MicroPython SSD1306 OLED arcade console (`esp32-oled-console`) with a modern carousel UI, dedicated on-screen D-pad for Snake, flicker-free dirty-rect rendering, and persistent NVS storage for high scores and touch calibration.

---

## Apps & Features

| App | Controls | Details |
|---|---|---|
| **SNAKE** | On-screen D-Pad (right side) | 20×20 checkerboard grid, pulsing apple, directional eyes, speed scaling, best-score card |
| **PONG** | Touch & drag vertically | First to 5 vs CPU AI, angled paddle bounces |
| **BREAKOUT** | Touch & drag horizontally | 8×4 color-coded bricks, levels, 3 heart lives |
| **FLAPPY** | Tap anywhere to start & flap | Input-latched flap (no dropped taps), idle bobbing, smooth clipped pipes |
| **SPACE** | Touch & drag to pilot (auto-fire) | Scrolling starfield, animated thruster, enemy waves, 3 lives |
| **CALC** | Touch keypad | `+`, `-`, `*`, `/`, `%`, decimals, unary `-`, `BS`, `C`, `=`, `EX`, operator precedence, `Err`/`Div0` handling |
| **CALIB** | Tap 5 crosshairs | Auto-detects axis swap & inversion, saves permanently to ESP32 NVS, includes draw-to-verify pad |

**Extras:**
- Persistent **high scores** and **touch calibration** via ESP32 `Preferences` (NVS flash)
- Non-blocking onboard **RGB LED** feedback (score / hit / navigation)
- Boot splash screen (tap to skip)
- Shared `< MENU` header pill and `PLAY` / `MENU` Game Over cards built with `TFT_eWidget`

---

## Hardware & Pinout

Designed for the **ESP32-2432S028R** (Cheap Yellow Display — **dual-USB / CYD2USB**, ILI9341 driver, resistive touch).

No external wiring or soldering is required — just connect the CYD to your PC with a USB data cable (Micro-USB or USB-C).

| Subsystem | Bus | Pin | Signal | Notes |
|---|---|---|---|---|
| **TFT Display** | HSPI | `IO12` | `TFT_MISO` (`SDO`) | Configured in `TFT_eSPI/User_Setup.h` |
| | HSPI | `IO13` | `TFT_MOSI` (`SDI`) | |
| | HSPI | `IO14` | `TFT_SCLK` (`SCK`) | |
| | HSPI | `IO15` | `TFT_CS` | |
| | — | `IO2` | `TFT_DC` (`RS`) | |
| | — | `-1` | `TFT_RST` | Tied to ESP32 RST |
| | — | `IO21` | `TFT_BL` | Backlight (`HIGH` = ON) |
| **Touchscreen (`XPT2046`)** | VSPI | `IO25` | `XPT2046_CLK` | Separate `SPIClass(VSPI)` bus |
| | VSPI | `IO39` | `XPT2046_MISO` | Input-only GPIO |
| | VSPI | `IO32` | `XPT2046_MOSI` | |
| | VSPI | `IO33` | `XPT2046_CS` | |
| | — | `IO36` | `XPT2046_IRQ` | Optional (code polls `ts.touched()`) |
| **RGB LED** | — | `IO4` / `IO16` / `IO17` | R / G / B | Active-low (`LOW` = ON) |
| **SD Card** | VSPI | `IO5` / `IO18` / `IO19` / `IO23` | SS / SCK / MISO / MOSI | Unused by this sketch |
| **Speaker Amp** | — | `IO26` | DAC / Amp | Unused by this sketch |
| **LDR Sensor** | — | `IO34` | Light sensor | Unused by this sketch |

Pinout reference: [witnessmenow/ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display)

### USB-to-Serial Driver
The CYD uses the **CH340** USB-to-UART chip. If your PC doesn't show a COM port when plugged in, install the [CH340 driver](https://learn.sparkfun.com/tutorials/how-to-install-ch340-drivers/all).

---

## Binary vs Source Code — When to Use Each

| Option | Use When… |
|---|---|
| **Pre-built Binary (`build/*.bin`)** | You want the **fastest flash** with zero Arduino setup — no libraries, no `User_Setup.h` editing, no waiting for ESP32 core compilation. Ideal if you have the same `ESP32-2432S028R` (ILI9341, inverted colors ON, resistive touch). |
| **Source Code (`CYD_ArcadeOS/CYD_ArcadeOS.ino`)** | You want to **customize** games/colors/controls, add features, **or** your dual-USB CYD has a different display controller (e.g., **ST7789** instead of **ILI9341**) or doesn't need `TFT_INVERSION_ON`. |

---

## Option 1: Upload the Exported Binary (Fastest)

Clone or download this repository first:
```powershell
git clone https://github.com/supremeyuvraj4/Cheap-Yellow-Display-Arcade.git
cd Cheap-Yellow-Display-Arcade
```

The `build/` folder contains the pre-compiled ESP32 binaries exported with `arduino-cli` (`esp32:esp32` `3.3.12`):

- `CYD_ArcadeOS.ino.merged.bin` — **single all-in-one image** (flash to `0x0`, recommended)
- `CYD_ArcadeOS.ino.bootloader.bin` — bootloader (`0x1000`)
- `CYD_ArcadeOS.ino.partitions.bin` — partition table (`0x8000`)
- `CYD_ArcadeOS.ino.bin` — app firmware only (`0x10000`)

Replace `COM3` below with your board's serial port (find it with `arduino-cli board list` or Device Manager). Close any open Serial Monitor first.

### Using `esptool` (Single Merged Binary — Recommended)
```powershell
esptool --chip esp32 --port COM3 --baud 921600 write-flash 0x0 build\CYD_ArcadeOS.ino.merged.bin
```

*(If `esptool` is installed as a Python module instead, use `python -m esptool`.)*

### Using `esptool` (Split Binaries)
```powershell
esptool --chip esp32 --port COM3 --baud 921600 write-flash `
  0x1000  build\CYD_ArcadeOS.ino.bootloader.bin `
  0x8000  build\CYD_ArcadeOS.ino.partitions.bin `
  0x10000 build\CYD_ArcadeOS.ino.bin
```

*(If using the older `esptool` v4 syntax, change `write-flash` to `write_flash`.)*

### Using `arduino-cli` (App Binary)
```powershell
arduino-cli upload -p COM3 --fqbn esp32:esp32:esp32 --input-file build\CYD_ArcadeOS.ino.bin
```

*(If upload fails or disconnects, drop `--baud` / upload speed to `115200` and hold the `BOOT` button while connecting.)*

---

## Option 2: Compile & Upload from Source

### 1. Requirements
- [Arduino CLI](https://arduino.github.io/arduino-cli/) (or Arduino IDE 2.x)
- **Board core:** `esp32:esp32` (tested on `3.3.12`)
- **Libraries:**
  - `TFT_eSPI` (tested on `2.5.43`)
  - `TFT_eWidget` (tested on `0.0.5`)
  - `XPT2046_Touchscreen` (tested on `1.4`)

```powershell
arduino-cli core install esp32:esp32
arduino-cli lib install "TFT_eSPI" "TFT_eWidget" "XPT2046_Touchscreen"
```

### 2. Configure `TFT_eSPI` (`User_Setup.h`)
Copy `DisplayConfig/User_Setup.h` from [witnessmenow/ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display) into `libraries\TFT_eSPI\User_Setup.h`, and make sure these defines are active for the **dual-USB ILI9341 CYD**:

```cpp
#define ILI9341_2_DRIVER
#define TFT_WIDTH  240
#define TFT_HEIGHT 320
#define TFT_INVERSION_ON          // Fixes inverted colors on dual-USB ILI9341 panels
#define TFT_BL 21
#define TFT_BACKLIGHT_ON HIGH
#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1
#define USE_HSPI_PORT             // Keeps display on HSPI, separate from VSPI touch
#define SPI_FREQUENCY       40000000
#define SPI_READ_FREQUENCY  20000000
#define SPI_TOUCH_FREQUENCY  2500000
```

> **Note for ST7789 dual-USB boards:** If the screen stays blank or shows garbage, use `DisplayConfig/CYD2USB/User_Setup.h` (`ST7789_DRIVER`, `TFT_RGB_ORDER TFT_BGR`, `TFT_INVERSION_OFF`) from the `witnessmenow` repo instead and recompile from source.

### 3. Compile & Upload
Run from the repository root folder (`Cheap-Yellow-Display-Arcade`):

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32 CYD_ArcadeOS
arduino-cli upload -p COM3 --fqbn esp32:esp32:esp32 CYD_ArcadeOS
```

To re-export binaries into `build/`:
```powershell
arduino-cli compile --fqbn esp32:esp32:esp32 --output-dir build CYD_ArcadeOS
```

---

## First-Time Setup After Flashing

1. On the Home Carousel, browse to **`CALIB`** (coral crosshair icon) and tap it.
2. Tap each of the **5 yellow crosshairs** one by one, holding steady until it turns green.
3. Verify accuracy on the draw pad, then tap **`< MENU`**.
4. Your calibration is now saved permanently in ESP32 NVS — you won't need to recalibrate after rebooting.

---

## Troubleshooting

- **Colors are inverted (white background, orange instead of blue):** Ensure `#define TFT_INVERSION_ON` is enabled in `TFT_eSPI/User_Setup.h` (already included in the pre-built binary).
- **Red and blue are swapped:** Enable `#define TFT_RGB_ORDER TFT_BGR` in `User_Setup.h` and rebuild from source.
- **Occasional stuck/noisy pixels:** Keep `SPI_FREQUENCY` at `40000000` (40 MHz) instead of `55000000` or `80000000`.
- **Touch is offset or mirrored:** Open **`CALIB`** from the Home Menu and complete the 5-point calibration.
- **Upload fails (`COM3` busy or timeout):** Close any open Serial Monitor (`Ctrl+C`), check your port via `arduino-cli board list`, and try `115200` baud if needed.
- **Blank screen after flashing binary:** Your board likely has the ST7789 panel instead of ILI9341 — switch to `CYD2USB/User_Setup.h` and compile from source.
- **Serial Monitor:**
  ```powershell
  arduino-cli monitor -p COM3 --config baudrate=115200
  ```

---

## Repository Structure

```text
Cheap-Yellow-Display-Arcade/
├── CYD_ArcadeOS/
│   └── CYD_ArcadeOS.ino          # Main Arduino sketch
├── build/
│   ├── CYD_ArcadeOS.ino.merged.bin      # All-in-one binary (flash at 0x0)
│   ├── CYD_ArcadeOS.ino.bootloader.bin  # Bootloader (0x1000)
│   ├── CYD_ArcadeOS.ino.partitions.bin  # Partitions (0x8000)
│   └── CYD_ArcadeOS.ino.bin             # App firmware (0x10000)
├── LICENSE                       # GPL-3.0
└── README.md
```

## Credits
- Display config & CYD pinout: [witnessmenow/ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display)
- Libraries: [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI), [TFT_eWidget](https://github.com/Bodmer/TFT_eWidget), [XPT2046_Touchscreen](https://github.com/PaulStoffregen/XPT2046_Touchscreen)
