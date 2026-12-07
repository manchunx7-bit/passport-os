<div align="center">

<img src="../companion/ui/assets/logo.png" width="96" alt="Passport OS Logo" />

# Passport OS

**Turn a pocket-sized hardware device into a daily tool and interactive desktop companion.**

<p>
  <a href="release-rc63.md"><img src="https://img.shields.io/badge/Version-v0.2.0--rc.63-16a34a?style=flat-square" alt="Version v0.2.0-rc.63" /></a>
  <img src="https://img.shields.io/badge/Platform-ESP32--C3%20%7C%208%20MB%20Flash-2563eb?style=flat-square" alt="ESP32-C3 8 MB Flash" />
  <img src="https://img.shields.io/badge/ESP--IDF-5.5.3-dc2626?style=flat-square" alt="ESP-IDF 5.5.3" />
  <img src="https://img.shields.io/badge/Companion-Windows%2010%2F11-0891b2?style=flat-square" alt="Windows 10/11 Companion" />
  <a href="../LICENSE"><img src="https://img.shields.io/badge/License-MIT-6b7280?style=flat-square" alt="License MIT" /></a>
</p>

[简体中文](../README.md) · **English**

[Overview](#project-overview) · [Latest Release](#latest-release) · [Voice Control](#voice-control-with-xiaozhi) · [Fifteen Apps](#fifteen-apps-and-home-base) · [Themes & Portraits](#five-themes-and-true-color-portraits) · [Windows Companion](#windows-companion-ai-passport-studio) · [Flashing](#flash-prebuilt-firmware) · [Developer Guide](#developer-guide-build-and-customize)

</div>

---

## Project Overview

Thank you to everyone who has enjoyed Passport OS and shared feedback. I started this project to turn the FoloToy AI Passport (ESP32-C3, 8 MB Flash, no PSRAM) into a small device I would actually keep on my desk and carry every day. Through repeated iterations, it has grown into an open-source firmware integrating a **Home screen + 15 everyday apps + 5 visual themes + 26 Xiaozhi voice tools**, paired with **AI Passport Studio**, an open-source Windows desktop companion.

My favorite part is how **Xiaozhi AI** ties the whole device together: while chatting, you can ask to tune a radio station, play a podcast or audiobook, add an item to a to-do list, schedule a recurring reminder, start a Pomodoro focus session, or switch themes and hide apps you rarely use. On your Windows PC, the device doubles as a wireless microphone, a live status widget, and a controller companion with a 3D desktop pet.

> Because everyone uses hardware differently, sharing the full source lets you keep what fits, drop what does not, and build your own custom version.

| On-Device Experience | Voice & Cloud Hub | Windows Companion (Studio) |
| --- | --- | --- |
| Home clock, weather, PM2.5, RGB565 portrait & up to 6 cards; 5 themes, app visibility toggles & offline setup | Global double-press OK to trigger Xiaozhi across **26 MCP tools** for media, tasks, settings & apps | 6-digit X25519 + HMAC pairing, device control, two-way sync, wireless PC mic & 3D desktop pet |

### System Architecture

```mermaid
flowchart LR
  Phone["Phone Browser (http://192.168.4.1)"] -->|"AP setup / portrait / 6 cards / city"| Device

  subgraph Device["FoloToy AI Passport (ESP32-C3 / 8 MB Flash)"]
    Home["Home Base (Clock / Weather / PM2.5 / Portrait / 6 Cards)"]
    Launcher["App Drawer (15 Apps + 5 Themes + App Visibility)"]
    XZ["Xiaozhi Voice Hub (26 MCP Device Tools)"]
    Core["Audio Workspace / LVGL UI / Power Mgmt / NVS"]
    Home --- Launcher --- XZ --- Core
  end

  Device <-->|"Wi-Fi / HTTPS / HLS"| Cloud["Cloud & Media (Xiaozhi / Radio HLS / Podcast & Audiobook / NetEase / Muse / AI News)"]
  Device <-->|"UDP 33334 (X25519 + HMAC control & sync)"| Studio
  Device -->|"UDP 33333 (Session-keyed wireless mic audio)"| Studio

  subgraph Studio["AI Passport Studio for Windows (companion/)"]
    Dash["Overview / Battery & RSSI Trends / App Toggles / Two-Way Sync"]
    Mic["Virtual Mic Engine (VB-CABLE + AGC + Jitter Buffer)"]
    Pet["Three.js 3D Desktop Pet (4 Characters / 16 Looks)"]
  end
```

---

## Latest Release

Current release: **`v0.2.0-rc.63`** (2026-12-07) · [Get the latest firmware](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) · [v0.2.0-rc.63 Release Notes (ZH)](release-rc63.md) · [v0.2.0-rc.62 Notes (ZH)](release-rc62.md)

### Highlights in `v0.2.0-rc.63`

- **AI Passport Studio for Windows (`companion/`)**: View live battery and Wi-Fi signal trends (6 h / 24 h / 7 d), switch or hide device apps, start or end single-turn Xiaozhi chats, mirror the screen, and sync lists, reminders, timers, portraits, and cards. Also turns the device into a wireless PC microphone and ships a 3D desktop pet (`Ctrl+Alt+P`).
- **Pairing authentication**: First-time PC connection requires confirming a **6-digit on-screen code** (X25519 + HMAC-SHA256). Subsequent UDP 33334 control packets and UDP 33333 mic audio are signed and replay-protected; up to 3 PCs can be paired and cleared via `Settings -> Reset`.
- **Steadier HLS radio & daily media rotation**:
  - CNR and QingTing FM streams use 64 kbps HLS segments with a `24 KiB` compressed FIFO (when heap allows), `HTTP 206` Range mid-segment resume, fast `1.5 s` connect retries, and TCP SACK to eliminate repeated buffering; switching stations stops old streams within `0.5 s` (`2–6 ms` measured on device).
  - Non-search Podcast and Audiobook channels rotate daily starting pages (1–12 cycle) by Beijing date (falling back to page 1 before SNTP sync or on empty pages), and Podcast daily themes expand from 4 to 8.
- **App visibility switches & Xiaozhi upgrades**: Hide unused apps from Studio or by voice (hiding Reminders keeps alarms active); ask Xiaozhi for radio by station name alone (e.g., China Voice); AI Voice supports hold-to-talk or tap-to-toggle; Pomodoro and Reminder alert volumes are configured separately; Phone Setup reuses saved Wi-Fi.
- **Pre-release hardening**: Caps JSON nesting at 20 levels with depth pre-checks to prevent malformed LAN packet crashes, protects wireless mic teardown and portrait heap budgets, and locks down the companion Muse proxy to LAN clients and Muse cloud endpoints.

---

## Voice Control with Xiaozhi

Double-press the **OK button** from anywhere (even when the screen is off) to enter Xiaozhi, or launch a single-turn chat from Studio. Across **26 MCP device control tools**, everyday speech triggers real device actions:

| Example request | Device action |
| --- | --- |
| "What are today's AI highlights?" / "Read today's AI briefing" | Fetch live AIHOT trends, daily digests, or keyword-filtered news |
| "Play China Voice" / "Play traffic radio in Shenzhen for 30 minutes" | Search radio by station name or city and start playback with a sleep timer |
| "Play my liked songs" / "Play a tech podcast" / "Check my audiobook shelf" | Control NetEase Music, Podcasts, or Audiobooks with optional sleep timers |
| "Remind me to drink water in 10 minutes" / "Every weekday at 9 am..." | Create, list, update, complete, or delete one-time and recurring reminders |
| "Create a packing list: keys, phone, umbrella" / "Mark umbrella done" | Manage local checklist items and completion status |
| "Start a Pomodoro" / "How much time is left?" / "Pause Pomodoro" | Control 25-minute focus or break sessions and report remaining seconds |
| "Switch to the Obsidian Studio theme" / "Hide Sound Jump" / "Volume 30%" | Switch themes, adjust master/timer/reminder volumes, timeout, or app visibility |
| "Set my signature to Stay Curious" / "Check battery and weather" | Update your Home card text or report battery, active app, weather & PM2.5 |

<details>
<summary><strong>All 26 registered Xiaozhi MCP tools (<code>main/device_control_mcp.cc</code>)</strong></summary>

| Group | Tool IDs |
| --- | --- |
| Status & Settings | `self.device.get_status`, `self.audio.set_volume`, `self.screen.set_brightness`, `self.settings.update`, `self.profile.update` |
| App Launcher | `self.application.open`, `self.application.set_enabled` |
| Media & Shelf | `self.radio.play`, `self.music.play`, `self.music.search`, `self.podcast.play`, `self.audiobook.play`, `self.audiobook.shelf` |
| AI News | `self.news.ai_hot`, `self.news.ai_daily`, `self.news.ai_news` |
| Reminders | `self.reminder.create`, `self.reminder.list`, `self.reminder.update`, `self.reminder.complete`, `self.reminder.delete`, `self.reminder.get_context` |
| Lists & Focus | `self.list.create`, `self.list.read`, `self.list.update`, `self.pomodoro.control` |

</details>

---

## Fifteen Apps and Home Base

Passport OS runs a persistent **Home base** plus **15 registered drawer apps** (unused apps other than Settings can be hidden at any time):

| Entry | Category | What it does | Requirements | Hideable |
| --- | --- | --- | --- | --- |
| **Home** | System Base | Clock, outdoor weather & PM2.5, personal profile, true-color/themed portrait, up to 6 visiting cards/QR codes | Wi-Fi for weather, PM2.5 & SNTP | Always visible |
| **Xiaozhi AI** | Voice Hub | Live face & waveform UI, reading pane, active-chat Wi-Fi boost, 26 device control tools | Wi-Fi & Xiaozhi activation | Yes |
| **City Radio** | Live Audio | Local, province & CNR directory, station-name search, 24 KiB HLS anti-stutter & sleep timer | Wi-Fi & online stations | Yes |
| **NetEase Music** | Streaming | QR login, Liked Songs, daily picks, playlists, keyword search & lyrics/level meter | Wi-Fi & NetEase account | Yes |
| **Podcast** | Spoken Audio | Trending, Daily Topics (8 themes), Business, Stories, Crosstalk, daily starting-page rotation & resume | Wi-Fi & online audio | Yes |
| **Audiobook** | Audiobooks | Four channels, 5-book shelf resume persistence, auto next episode & sleep timer | Wi-Fi & online audio | Yes |
| **AI Voice** | PC Mic / Input | Wireless desktop microphone or PC voice typing; supports hold-to-talk or tap-to-toggle | Same LAN + Studio | Yes |
| **Muse** | AI Chat | Streaming text chat with auto proxy sync from AI Passport Studio | Wi-Fi & personal Muse SDK Token | Yes |
| **Pomodoro** | Focus | 25/5/15-min timers, background counting while screen sleeps, dedicated alert chimes | Offline | Yes |
| **Stopwatch** | Utility | Monotonic timer, lap splits, pause/resume & continuous sleep-safe counting | Offline | Yes |
| **Reminders** | Schedule | One-time, daily, weekday & weekly alarms with dedicated alert volume (fires even if hidden) | Offline alarms; SNTP on boot | Yes |
| **Lists** | Tasks | Checklists synchronized both ways with AI Passport Studio | Offline | Yes |
| **Tetris** | Game | High-FPS single-object strip renderer for smooth block stacking | Offline | Yes |
| **Why Barking** | Game | Voice-triggered arcade interaction game | Offline | Yes |
| **Sound Jump** | Game | Hold vocal sounds longer to jump farther across platforms | Offline | Yes |
| **Settings** | System | Master/Pomodoro/Reminder volume, brightness, auto-sleep, 5 themes, key sound, Wi-Fi, Phone Setup & reset | Offline (always accessible) | Always visible |

---

## Five Themes and True-Color Portraits

| Theme | ID | Style |
| --- | --- | --- |
| **Classic Green** | `UI_THEME_CLASSIC` | High-contrast green terminal aesthetic |
| **Travel Instrument** | `UI_THEME_TRAVEL` | Warm outdoor instrument cluster palette |
| **Pixel White** | `UI_THEME_PLAYFUL` | Crisp daylight cards with playful pixel accents |
| **Neon Dark** | `UI_THEME_NEON` | High-saturation dark neon palette |
| **Obsidian Studio** | `UI_THEME_STUDIO` | Charcoal layered rounded cards with signal orange, sky blue, violet & emerald accents |

In **Phone Setup (`http://192.168.4.1`)**:
- **True-color RGB565 portraits (`PT37`) & themed textures (`PT36`)**: Side-by-side cropper and live preview with GPU pinch/zoom, color retention, solid-background cutout, and `dot-matrix`, `flat`, or `hybrid` theme styles.
- **3,180 offline China locations**: Search provinces, cities, or districts offline (or locate via phone GPS), plus batch upload up to **6 color visiting cards or QR codes** while reusing saved Wi-Fi.

---

## Windows Companion: AI Passport Studio

Located in [`companion/`](../companion/), **AI Passport Studio** is a Windows 10/11 desktop app built on Python, native WebView2, and Three.js:

- **Device Dashboard & Control**: Real-time battery/RSSI status, active app, Xiaozhi state (`listening`/`thinking`/`speaking`/`idle`), **6 h / 24 h / 7 d** history charts with low-battery tray alerts, app switching, app visibility toggles, one-click Xiaozhi turn control, and screen mirroring.
- **Two-Way Sync**: View and edit checklists, reminders, Pomodoro sessions, profiles, and portraits directly from your PC.
- **Low-Latency Wireless Microphone**: Routes 16 kHz ADPCM audio from the device to a virtual audio cable (VB-CABLE) on hotkey hold, with startup de-pop, DC-blocking high-pass filter, adaptive jitter buffer, packet-loss concealment, speech-gated AGC, and an enforced on-device privacy badge.
- **3D Desktop Pet**: Transparent always-on-top Three.js stage featuring **4 characters in 16 looks** (**Cat**: Calico/Orange/Blue/Ragdoll; **Shiba**; **Frog**; **Xiaozhi**). Lip-syncs when speaking, taps keys while typing, earns 1 treat per 300 real keystrokes, covers its eyes on password fields (via UI Automation), hides automatically behind fullscreen games/videos, and toggles via `Ctrl+Alt+P`.
- **Security model**: Paired via a 6-digit on-screen X25519 + HMAC-SHA256 handshake. LAN packets are authenticated and replay-protected, **not encrypted** — pair only on a trusted LAN.

Install on Windows 10/11 (Python 3.11+):

```bat
python -m venv companion\.venv
companion\.venv\Scripts\pip install -r companion\requirements.txt
```

Double-click `companion\Start_Passport_Studio.bat`, connect PC and device to the same Wi-Fi, click **Pair** in Overview, and enter the 6-digit code shown on the device screen.

---

## Flash Prebuilt Firmware

If you just want to run Passport OS, you do not need ESP-IDF. Download the prebuilt package from the [latest firmware page](https://ai-passport.folotoy.cn/plays/438/?v=5579-4).

> [!WARNING]
> **Exact hardware match required:** Only flash onto the matching **FoloToy AI Passport (ESP32-C3, 8 MB Flash, DIO, 80 MHz)**. Similar-looking boards with different displays, audio codecs, or flash layouts are incompatible.

> [!IMPORTANT]
> **Full install vs. app-only upgrade:** Flash `*-full.bin` at `0x0` for a fresh install or reset (run `erase-flash` first for a full wipe). Flash `*-app.bin` at `0x10000` **only** when upgrading an identical Passport OS partition layout and keeping your Wi-Fi, cards, portraits, and pairings. Never flash `*-app.bin` to `0x0`. Always back up first.

| Situation | Image | Offset | Data impact |
| --- | --- | --- | --- |
| First install or full reset | `FoloToy-AI-Passport-v*-full.bin` | `0x0` | Overwrites config in written range |
| Existing Passport OS upgrade | `FoloToy-AI-Passport-v*-app.bin` | `0x10000` | Preserves NVS, `cardid`, and `storage` |

See the [**Safe Flashing Guide**](safe-flashing.en.md) for Windows, macOS, and Linux `esptool` commands, full backup steps, and recovery from a wrong flash offset. On first boot, connect to the open `Passport-WiFi-XXXX` hotspot and visit `http://192.168.4.1`.

<details>
<summary><strong>8 MB Flash partition layout (<code>partitions.csv</code>)</strong></summary>

| Partition | Offset | Size | Purpose |
| --- | --- | --- | --- |
| `bootloader` | `0x0` | `0x8000` | 2nd stage bootloader |
| `partition_table` | `0x8000` | `0x1000` | Partition definitions |
| `nvs` | `0x9000` | `0x6000` | Wi-Fi, settings, alerts, companion pairings |
| `phy_init` | `0xF000` | `0x1000` | RF calibration |
| `factory` | `0x10000` | `0x400000` (4 MB) | Main app (`~14.6 KB` free in rc.63) |
| `cardid` | `0x410000` | `0x4000` | Device identity |
| `storage` | `0x420000` | `0x200000` (2 MB) | Portraits, cards, lists, audiobook shelf |

</details>

---

## Developer Guide: Build and Customize

### Repository Map

| Area | Path |
| --- | --- |
| Application UI & logic | [`main/apps/`](../main/apps/) |
| Launcher, settings, visibility & power | [`main/launcher/`](../main/launcher/) |
| Companion API, X25519 pairing & wireless mic | [`main/companion_api.h`](../main/companion_api.h) |
| Xiaozhi 26 MCP tools & voice intent | [`main/device_control_mcp.cc`](../main/device_control_mcp.cc), [`main/voice_intent.cc`](../main/voice_intent.cc) |
| Shared UI & fonts | [`main/ui/`](../main/ui/), [`main/fonts/`](../main/fonts/) |
| Board support drivers | [`components/bsp/`](../components/bsp/) |
| Wi-Fi setup & Captive Portal | [`components/esp-wifi-connect/`](../components/esp-wifi-connect/) |
| Muse integration | [`components/passport_muse/`](../components/passport_muse/) |
| Windows AI Passport Studio | [`companion/`](../companion/) |
| Host tests & packaging scripts | [`tests/`](../tests/), [`tools/`](../tools/) |

### Build & Validate

Install **Git** and **ESP-IDF 5.5.3** (macOS, Linux, or Windows WSL/Git Bash):

```bash
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
bash build.sh release
```

Use `IDF_DIR="$HOME/esp/esp-idf" bash build.sh release` to point to a custom ESP-IDF install. Public artifacts are written to `build-public/FoloToy-AI-Passport-full.bin` (`0x0`) and `build-public/passport-os.bin` (`0x10000`).

```bash
# Static checks & full host regression suite
bash tools/validate.sh --static

# Rebuild and verify public defaults, 4 MB layout & SRAM budget
bash tools/validate.sh --firmware
```

```bat
:: Windows companion unit tests (93 tests)
companion\.venv\Scripts\python.exe -m unittest discover -s companion/tests -p "test_*.py"
```

### Related Projects

- [Muse (`ai-passport-muse`)](https://github.com/manchunx7-bit/ai-passport-muse)
- [AI Voice (`folo-ai-passport-voice`)](https://github.com/manchunx7-bit/folo-ai-passport-voice)

---

## Privacy and Licensing

Public release builds enable `PASSPORT_PUBLIC_RELEASE=ON` and clear proxy defaults. Never commit credentials, device dumps, private logs, or personal images.

Passport OS is licensed under the [MIT License](../LICENSE). Third-party components retain their own terms (see [JOLLYBOT-NOTICE.md](../main/apps/muse/JOLLYBOT-NOTICE.md) and [THREE-LICENSE.txt](../companion/ui/assets/vendor/THREE-LICENSE.txt)). Thanks to FoloToy, Leo's LEO RADIO, AIHOT, and everyone contributing feedback and ideas.
