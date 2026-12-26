# Firmware Build Instructions

These files apply cleanly on top of upstream [`78/xiaozhi-esp32`](https://github.com/78/xiaozhi-esp32) tag **`v2.6.1`** using **ESP-IDF v6.1** (`esp32c3`).

## 1. Apply onto upstream `xiaozhi-esp32 v2.6.1`

```bash
git clone --branch v2.6.1 --depth 1 https://github.com/78/xiaozhi-esp32.git xiaozhi-esp32-v2.6.1
cd xiaozhi-esp32-v2.6.1

# Apply core patch (protocol.cc, mcp_server.cc, board.h, application.cc, ai_passport_board.cc, config.json)
git apply /path/to/pocket-eye-companion/firmware/xiaozhi-v2.6.1-core.patch

# Copy custom board headers & SFX assets
cp /path/to/pocket-eye-companion/firmware/board/folotoy/ai-passport/passport_*.h \
   main/boards/folotoy/ai-passport/
cp /path/to/pocket-eye-companion/firmware/assets/common/sfx_*.ogg \
   main/assets/common/
```

## 2. Build (Traditional Chinese default)

```bash
idf.py set-target esp32c3
idf.py build merge-bin
```

Output: `build/merged-binary.bin` (flash at offset `0x0`, 8 MB flash, DIO, 80 MHz).

For an **English default (`en-US`)** build, switch `CONFIG_LANGUAGE_EN_US=y` (disable `CONFIG_LANGUAGE_ZH_TW`) in `main/boards/folotoy/ai-passport/config.json` / `sdkconfig`, and localize the UI strings in `passport_wifi_picker.h`, `passport_eye_display.h`, and `ai_passport_board.cc`.

## 3. Flash

```bash
esptool --chip esp32c3 -p <PORT> -b 460800 write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 8MB \
  0x0 build/merged-binary.bin
```

To update app code only without erasing NVS Wi-Fi settings or `0x600000` assets/fonts:

```bash
esptool --chip esp32c3 -p <PORT> -b 460800 write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 8MB \
  0x20000 build/xiaozhi.bin
```

## 4. Regenerating Custom SFX

Requires Python 3 and `ffmpeg` with `libopus`:

```bash
uv run --no-project python firmware/tools/gen_sfx_boot.py
```
