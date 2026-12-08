# ESP32 Classic Node | Audio Hub Stage 6.9.5

راهنمای یکپارچه، پروتکل UART، محدودیت‌ها و تست‌ها در فایل [`../README_FA.md`](../README_FA.md) قرار دارد.

Build: `pio run -e esp32dev`

Upload: `pio run -e esp32dev -t upload`

Environment: `espressif32@8.0.0`، ESP32-A2DP v1.8.12.

این Node مسئول Bluetooth A2DP/AVRCP و ارسال metadata/Album Art به S3 است. حالت `AH_GRAPHICS_ONLY=1` و `ENABLE_I2S_OUTPUT=false` به این معنی است که مسیر صدای PCM به S3 در این Stage هنوز فعال نیست. `ENABLE_RGB=false` تا تأیید سخت‌افزار WS2812 حفظ شده است.


## Stage 6.9.5 responsibilities
- Classic owns A2DP Sink/AVRCP, one-time AVRCP UTF-8 metadata normalization and CoverArt source CRC/chunk packetization.
- CoverArt uses 224 image bytes + 6 header bytes per UART frame (230 bytes <= 256-byte protocol max), every 26ms.
- S3 owns the display-side JPEG decode/resampling, Backdrop, glass composition and TFT output.
- Host tests cover metadata normalization and cover chunk sizing.
