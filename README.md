# ESP32-S3 live camera (Freenove N16R8 + OV5640)

Two firmware variants, same pin map:

- `esp32s3_cam/` - Arduino sketch (live view UI, `/settings` page with Wi-Fi scan, OTA, mDNS `esp32s3-cam.local`)
- `camera.yaml` - ESPHome equivalent (+ `cam-panel.js`, `index.html` standalone page)

## Setup
1. Copy `esp32s3_cam/secrets.h.example` to `esp32s3_cam/secrets.h` and fill in Wi-Fi (first boot only; later change it in Settings).
2. Build/flash (Arduino core 3.x):
   `arduino-cli compile --fqbn esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB esp32s3_cam`
3. First flash over USB (hold BOOT, tap RESET); later updates over Wi-Fi:
   `curl --data-binary @esp32s3_cam.ino.bin http://esp32s3-cam.local/update`

No password on OTA/settings by design: keep it on a trusted LAN.
