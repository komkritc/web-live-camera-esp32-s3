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
- Flash and PSRAM use internal pins (GPIO 26 to 37 on octal-PSRAM modules). Don't use them for anything else.
- If you use a different board, check its pin map first. A wrong pin gives "Camera init failed" or a black image.
- For USB programming, the board's native USB port is `/dev/ttyACM0` (Linux). To enter the bootloader, hold **BOOT**, tap **RESET**, release BOOT. After flashing you may need to tap **RESET** once to run the new firmware.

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
