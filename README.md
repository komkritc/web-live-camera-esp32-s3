# ESP32-S3 Live Camera

Live web camera for the **Freenove ESP32-S3-WROOM CAM (N16R8)** with an **OV5640** sensor. The board serves everything itself, so there is no cloud and no app: open `http://esp32s3-cam.local/` in a browser.

| Live view | Settings |
|---|---|
| ![Live view](docs/images/live-view.png) | ![Settings](docs/images/settings.png) |

*(Screenshots have the video replaced by a placeholder and the network details masked.)*

## Features
- Live MJPEG stream, snapshot, save-frame and full-screen, in a macOS-style UI (light and dark).
- Resolution from 320x240 up to 5MP, plus quality, brightness, contrast, saturation, mirror and flip.
- **Settings page** (`/settings`): Wi-Fi scan and setup, hostname, firmware upload, reboot, factory reset.
- **OTA updates** over Wi-Fi, with two firmware slots, so a failed upload leaves the running firmware untouched.
- **mDNS**: reachable as `esp32s3-cam.local` (hostname is configurable).
- **Setup hotspot**: if the saved Wi-Fi can't be reached, the board opens `esp32s3-cam-setup` and redirects to `/settings`.

## Hardware
| Item | Detail |
|---|---|
| Board | Freenove ESP32-S3-WROOM CAM, module **N16R8** (16 MB flash, 8 MB octal PSRAM) |
| Camera | OV5640 (5 MP, 24-pin DVP ribbon) |
| Power | USB-C, 5 V |

### Pin connections
Verified against Freenove's own source: `camera_pins.h` in [Freenove_ESP32_S3_WROOM_Board](https://github.com/Freenove/Freenove_ESP32_S3_WROOM_Board) (`CAMERA_MODEL_ESP32S3_EYE`, `PWDN`/`RESET` = -1) and their [official pinout](https://github.com/Freenove/Freenove_ESP32_S3_WROOM_Board/blob/main/ESP32S3_Pinout.png). All 14 camera pins and the two -1 values are identical to ours. Freenove's sample runs XCLK at 10 MHz; this project uses 20 MHz, which works on our board.

The camera is wired to the board on the PCB, so there's nothing to solder when you use the Freenove board. These are the ESP32-S3 pins the code uses. They are the same in `esp32s3_cam.ino` and `camera.yaml`.

![Pinout](docs/images/pinout.svg)

| Signal | GPIO | What it does |
|---|---|---|
| XCLK | 15 | Clock the ESP32 supplies to the sensor (20 MHz) |
| SIOD / SIOC | 4 / 5 | SCCB (I²C-like) control bus: sensor settings such as exposure and resolution |
| VSYNC | 6 | Pulses once per frame |
| HREF | 7 | High while a line of pixels is valid |
| PCLK | 13 | Pixel clock: the ESP32 reads one data byte on each tick |
| D0 to D7 | 11, 9, 8, 10, 12, 18, 17, 16 | 8-bit parallel pixel data (JPEG bytes) |
| PWDN / RESET | not used (-1) | Power-down and reset lines are not wired on this board |

How it fits together: the ESP32 clocks the sensor on XCLK and configures it over SCCB. The sensor compresses each frame to JPEG and sends it as bytes on D0-D7, timed by PCLK and framed by VSYNC and HREF. The ESP32's camera peripheral writes the bytes into PSRAM, and the web server streams them out over Wi-Fi.

Notes:
- Flash and PSRAM use internal pins (GPIO 26 to 37 on octal-PSRAM modules, not all broken out). Don't use them for anything else.
- If you use a different board, check its pin map first. A wrong pin gives "Camera init failed" or a black image.
- For USB programming, the board's native USB port is `/dev/ttyACM0` (Linux). To enter the bootloader, hold **BOOT**, tap **RESET**, release BOOT. After flashing you may need to tap **RESET** once to run the new firmware.

## Free pins for your own add-ons
Pins this project does **not** use, from Freenove's pinout and sketches. Serial/logging goes over the native USB port (GPIO19/20), so the UART0 pins are not needed for it.

**Safe, use these first**

| GPIO | Notes |
|---|---|
| **1** | Plain GPIO. ADC1 channel 0 and touch 1, so analog reads still work while Wi-Fi is on. |
| **14** | Plain GPIO. It is ADC2, and ADC2 does **not** work with Wi-Fi on, so use it for digital I/O only. |
| **21** | Plain GPIO, no special function. |
| **47** | Plain GPIO, no special function. |

**Usable, with a trade-off**

| GPIO | Trade-off |
|---|---|
| 2 | Drives the on-board LED (Freenove's Blink sketch uses it). Fine as an output, but the LED lights with it. ADC1, so analog works with Wi-Fi. |
| 48 | On-board WS2812 RGB LED. Free if you want to drive that LED, or leave it unused. |
| 38, 39, 40 | The on-board SD card slot (SD_CMD, SD_CLK, SD_D0). Free **only if you don't use an SD card**. |
| 41, 42 | JTAG pins (MTDI, MTMS). Free unless you debug with JTAG. |
| 43, 44 | UART0 TX/RX. Free for your own serial device, but the boot ROM prints a few bytes on TX at startup. |

**Avoid**

| GPIO | Why |
|---|---|
| 0, 3, 45, 46 | Strapping pins (boot mode, JTAG source, flash voltage, ROM log). GPIO0 is also the BOOT button. A wrong level at reset can stop the board from booting. |
| 19, 20 | Native USB (D-, D+): programming and serial. |
| 35, 36, 37 | Octal PSRAM. |
| 4 to 13, 15 to 18 | Camera (the table above). |

Tips:
- Camera streaming already uses most of the CPU and Wi-Fi bandwidth. Keep add-on code light (no long `delay()` or blocking calls in `loop()`).
- The camera uses LEDC timer 0 / channel 0 for XCLK. If you add PWM, let the Arduino core pick the channel, or avoid channel 0.
- A second I2C device is best on its own pins, for example `Wire.begin(21, 47)`. I haven't tested sharing the camera's control bus on GPIO4/5.
- Everything here comes from Freenove's documents. I have not wired up or tested any of these pins on the board.

## Build and flash
Requires the Arduino ESP32 core 3.x and `arduino-cli`.

```bash
cp esp32s3_cam/secrets.h.example esp32s3_cam/secrets.h   # set your Wi-Fi (first boot only)
FQBN=esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB
arduino-cli compile --fqbn $FQBN esp32s3_cam
arduino-cli upload -p /dev/ttyACM0 --fqbn $FQBN esp32s3_cam      # first flash over USB
```

Board options that matter: **PSRAM = OPI**, **Flash = 16 MB**, and a **partition scheme with two OTA slots** (`app3M_fat9M_16MB`). The same scheme must be used for OTA to work.

## OTA updates
After the first USB flash, update over Wi-Fi. Any of these:

```bash
# 1. curl (simplest)
curl --data-binary @esp32s3_cam.ino.bin http://esp32s3-cam.local/update

# 2. ArduinoOTA
python3 ~/.arduino15/packages/esp32/hardware/esp32/3.3.12/tools/espota.py -r -i esp32s3-cam.local -p 3232 -f esp32s3_cam.ino.bin
```
or use **Choose File** and **Upload & flash** on the Settings page. The compiled binary is `esp32s3_cam.ino.bin` (find it with `arduino-cli compile --show-properties` or in `~/.cache/arduino/sketches/`).

## HTTP endpoints
| URL | Purpose |
|---|---|
| `/` | Live view UI |
| `:81/stream` | MJPEG stream |
| `/capture` | Single JPEG |
| `/status` | JSON status |
| `/control?var=…&val=…` | Change one camera setting |
| `/settings`, `/api/settings`, `/api/scan`, `/api/save` | Settings page and its API |
| `/update` | POST the firmware `.bin` |

## ESPHome variant
`camera.yaml` (+ `secrets.yaml.example`, `cam-panel.js`) is an ESPHome equivalent with the same pins. It has not been compiled or flashed.

## Security
OTA and the Settings page have **no password**, by design, to keep them simple. Anyone on the same network can reflash the board, change its Wi-Fi or erase it, and the setup hotspot is open. The video has no login either. Use it on a trusted network only, and don't expose it to the internet.

## Project layout
```
esp32s3_cam/esp32s3_cam.ino   Arduino firmware (web UI is embedded)
esp32s3_cam/secrets.h.example Wi-Fi seed (copy to secrets.h)
camera.yaml, cam-panel.js     ESPHome variant
index.html                    Standalone viewer page (for the ESPHome variant)
docs/images/                  Screenshots and pinout
```
