# Pocket Eye Companion (隨身靈動眼夥伴)

A calm, expressive AI companion firmware enhancement and optional desktop bridge for the **FoloToy AI Passport**, built on top of [`xiaozhi-esp32 v2.6.1`](https://github.com/78/xiaozhi-esp32).

將 AI Passport 變成溫潤耐看的隨身靈動眼夥伴：內建四套配色主題（含極簡黑白灰）、柔潤音色與開機彈跳小旋律、可視化倒計時／番茄鐘、動態天氣卡、雙語翻譯大字卡，以及不需手機的三鍵獨立 2.4 GHz Wi-Fi 配網介面。

> Pre-built merged firmware binaries (`.bin` for both Traditional Chinese and English editions) are published under **GitHub Releases**.

<p align="center">
  <img src="docs/assets/pocket_eye_v125_demo.gif" width="360" alt="Pocket Eye Companion v1.2.5 real device preview" />
</p>

---

## Highlights / 功能特色

- **Unified Matte UI & Stability (v1.2.5)**:
  - **4 Cohesive Matte Palettes** (`Slate #0D1117`, `Dusk #25273D`, `Paper #F2EFE9`, `Mono #0A0A0B`) unified across **every screen** — eyes, status bars, boot ring, timer/pomodoro ring, weather card, translation card, full-bleed Desk Clock, and the standalone 3-button Wi-Fi picker/keyboard (zero hardcoded neon hexes!).
  - **OOM-Free Boot & Smooth 20 FPS Audio/Eyes**: Eliminated the `16 kHz ↔ 24 kHz` boot resampler `abort()` crash by unifying all 23 custom SFX files natively to `24 kHz / 60 ms` Opus, playing the `Fmaj9` boot melody cleanly before the SPI flash checksum (doubling `minimal sram` headroom from `16.4 KB` to `34.8+ KB`), adding dirty-rect style caching to eye masks/rings/clouds, and trimming software shadow blur for single-core `ESP32-C3`.
  - **Dedicated Volume UP/DOWN SFX**: Added audible `24 kHz` pitch-cued `sfx_ai_vol_up.ogg` / `sfx_ai_vol_down.ogg` (`25 ms` amp wake-up lead-in) and fixed screen-wake to play the short `kWake` chime.
  - **Hardened Wi-Fi Picker & Notify Server**: Added `scan_running_` guard so cancelled scans never call `esp_wifi_stop()` on a new connection, bounded `HTTPD_SOCK_ERR_TIMEOUT` retries in `/notify`, prevented LAN alerts from interrupting active speech, and made SSID/notification truncation UTF-8 safe.
- **Full-Bleed Matte Desk Clock (v1.2.0)**: Edge-to-edge `240×320` overlay with giant crisp geometric rounded-bar digits (`72×98 px` per digit, stacked `HH` / `MM`), subtle hairline seconds bar, quiet date/battery/weather footer, and 4 calm desaturated matte palettes. Double-click **OK** to toggle; press **OK** to return to eyes; double-click **UP** to preview themes live; or ask aloud via `self.passport.set_clock`.
- **Option C Boot Animation + Melody (v1.1.0)**: Glowing orb bounces twice, splits with elastic squash-and-stretch into twin capsule eyes, blinks, smiles, and blooms a theme-colored halo ring (`2.30 s`), beat-synced to a warm `24 kHz` Opus `Fmaj9` boot melody (`sfx_ai_boot.ogg`, `9.9 KB`). Press any key to skip.
- **4 Eye Visual Themes**: `Slate` (dark blue-gray), `Dusk` (soft dusty lavender cloud), `Paper` (warm matte off-white), and `Mono` (minimal black/white/gray).
- **Ear-Friendly Custom SFX Packs**: Warm low-passed `air` v3 (`24 kHz / 60 ms`, `<= 3.1 kHz` roll-off) and crisp `classic` (`24 kHz / 60 ms`, `<= 3.4 kHz` roll-off) packs, with voice interaction cues (`listen start`, `listen stop`, `reply start`), NVS-persisted toggle and pack selection.
- **Glanceable Everyday Cards**: Countdown & Pomodoro circular arc ring, animated weather card (sunny, partly cloudy, cloudy, rain, storm, snow), and large bilingual translation card (`OK` to dismiss).
- **Standalone 3-Button Wi-Fi Picker**: Scan nearby 2.4 GHz networks and enter passwords directly on the badge using a calm 6x5 4-page soft keyboard (`ab` / `Aa` / `12` / `!@`), alongside the standard `Xiaozhi-xxxx` phone hotspot portal (`http://192.168.4.1`).
- **LAN Notification Server**: Lightweight RFC1918-only HTTP server on port `8787` (`GET /ping`, `POST /notify`) for optional desktop companion alerts.
- **Memory Safety Fix**: Eliminates `std::bad_alloc` reboot loops on no-PSRAM boards via exact `.reserve()` / `.append()` in `Protocol::SendMcpMessage` and `kMaxPayloadSize = 4000` capping.
- **Optional PC Companion (`pc-companion/`)**: `xiaozhi-antigravity-mcp` Python bridge (managed via `uv`) for PC status, media keys, voice notes, OCR screen debugging, and task-completion notifications.

---

## Controls / 按鍵操作

| Button | Click | Double Click | Triple Click | Long Press |
| :--- | :--- | :--- | :--- | :--- |
| **UP** | Volume +10 | Cycle 4 eye themes | Emotion demo | Brightness (`20/50/80/100%`) |
| **DOWN** | Volume -10 | Sleep / wake screen | Flashlight | Mute (or close flashlight) |
| **OK** | Talk / stop / close card | Toggle **Desk Clock** | Reboot (replay boot anim) | **Wi-Fi Setup Menu** |

During boot animation, press **any key** to skip immediately. During soft sleep, the first key press wakes the device without triggering its action.

---

## Wi-Fi Setup (2.4 GHz only) / 配網方式

1. Hold **OK** to open **Wi-Fi Setup**.
2. **`1. Scan & Type`** (no phone needed): Choose a 2.4 GHz network, use `UP`/`DOWN` to move, hold `UP`/`DOWN` to jump rows, `OK` to type / select `GO`, hold `OK` to delete / go back.
3. **`2. Phone Setup`**: Connect your phone to `Xiaozhi-xxxx`, open `http://192.168.4.1`, enter your 2.4 GHz Wi-Fi credentials, and save.

---

## Repository Layout

```text
.
├── firmware/
│   ├── README.md                  # Build & apply instructions
│   ├── xiaozhi-v2.6.1-core.patch  # Diff against upstream xiaozhi-esp32 v2.6.1
│   ├── board/folotoy/ai-passport/ # Custom headers & config.json
│   ├── assets/common/             # 23 custom 24 kHz Opus SFX files (incl. boot + vol up/down)
│   └── tools/                     # Procedural SFX synthesizer scripts
├── pc-companion/                  # Optional desktop MCP bridge (uv, no secrets)
└── docs/
    └── AI-Passport-手冊.md         # Detailed Traditional Chinese user manual
```

---

## Credits & License

- Built on top of [`78/xiaozhi-esp32`](https://github.com/78/xiaozhi-esp32) (`v2.6.1`, MIT License) and the [`FoloToy AI Passport`](https://github.com/FoloToy/ai-passport) board support package.
- All custom changes in this repository are released under the **MIT License**.
