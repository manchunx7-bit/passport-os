**Download AI Passport Studio 1.0.0** · [Launch and pair](#desktop-companion-ai-passport-studio)

**[Windows 10/11 · 64-bit](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-win64-portable.zip)** | **[Mac · Apple silicon (beta)](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-arm64.zip)** | **[Mac · Intel (beta)](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-x86_64.zip)**

On a Mac, open the Apple menu and choose **About This Mac**. Choose Apple silicon for an Apple M-series chip or Intel for an Intel processor. Studio requires no Python installation or firmware flashing.

> **🤖 Install device firmware with AI**: send this sentence to your AI coding agent (Claude Code / Codex / Cursor / Gemini CLI …). It will walk you through backup, download, flashing and Wi-Fi setup:
>
> ```text
> Read https://raw.githubusercontent.com/manchunx7-bit/passport-os/main/docs/AI_INSTALL.md and follow it step by step to install Passport OS on my FoloToy AI Passport.
> ```

<div align="center">

<img src="../companion/ui/assets/logo.png" width="88" alt="Passport OS Logo" />

# Passport OS

**Turn FoloToy AI Passport into a practical pocket smart terminal and desktop companion**

<p>
  <a href="https://github.com/manchunx7-bit/passport-os/releases/tag/v0.2.0-rc.78"><img src="https://img.shields.io/badge/Version-v0.2.0--rc.78-16a34a?style=flat-square" alt="Version v0.2.0-rc.78" /></a>
  <img src="https://img.shields.io/badge/Hardware-ESP32--C3%20%7C%208%20MB%20Flash-2563eb?style=flat-square" alt="ESP32-C3 8 MB Flash" />
  <img src="https://img.shields.io/badge/Companion-Windows%20%2B%20macOS-0891b2?style=flat-square" alt="Windows and macOS companion" />
  <a href="../LICENSE"><img src="https://img.shields.io/badge/License-MIT-6b7280?style=flat-square" alt="License MIT" /></a>
</p>

[简体中文](../README.md) · **English**

[At a Glance](#at-a-glance) · [Feature Tour](#feature-tour) · [Desktop Companion](#desktop-companion-ai-passport-studio) · [Install](#install) · [Build from Source](#build-from-source) · [Support](#support-the-project)

<br />

<img src="assets/readme/tour.gif" width="340" alt="Passport OS on-device tour" />

<sub>All device screens are real 240×320 captures from the hardware, not renders. The UI language is Chinese.</sub>

</div>

---

Passport OS is open-source firmware for **FoloToy AI Passport** (ESP32-C3, 8 MB Flash, no PSRAM). Three physical buttons, a 240×320 screen, a microphone and a speaker carry:

<div align="center">

| 🏠 Home | 📱 17 apps | 🎨 7 themes | 🗣️ 28 voice tools | 💻 Windows and macOS companion |
| :---: | :---: | :---: | :---: | :---: |
| Clock · weather · portrait · cards | Voice · music · radio · productivity · games | Classic Green / Travel Instrument / Pixel White / Neon Dark / Obsidian Studio | Control the whole device by voice | Wireless mic · remote & sync · screen mirroring |

</div>

> **[v0.2.0-rc.78 pre-release](https://github.com/manchunx7-bit/passport-os/releases/tag/v0.2.0-rc.78)** · [Simplified Chinese](https://github.com/manchunx7-bit/passport-os/releases/download/v0.2.0-rc.78/FoloToy-AI-Passport-v0.2.0-rc.78-app.bin) · [Traditional Chinese](https://github.com/manchunx7-bit/passport-os/releases/download/v0.2.0-rc.78/FoloToy-AI-Passport-v0.2.0-rc.78-zh-TW-app.bin)
>
> For existing Passport OS devices, use the app image at `0x10000`. Connect over USB and open Update Center in Studio 1.0.0. For rc.76, select Simplified or Traditional Chinese manually and check the serial port before upgrading. The release also includes full images for first installation.

## At a Glance

| Area | Apps & capabilities |
| --- | --- |
| **Home & Personalization** | Clock, local weather & PM2.5, true-color portrait, up to 6 visiting cards/QR codes; 7 themes, including the soft Day and Night looks with a card-style home and a 3×3 app grid; offline phone-portal setup; hideable apps |
| **AI & Voice** | **Xiaozhi AI** (global wake, chat and device control) · **AI Voice** (wireless PC mic / voice typing) · **Muse** (lightweight streaming chat with companion proxy sync) |
| **Audio** | **QQ Music** (QR login, charts/playlists/new releases, live lyrics, continuous play) · **NetEase Music** (QR login, playlists, search) · **City Radio** (local stations nationwide + CNR) · **Podcasts** · **Audiobooks** (shelf with resume) · **Phone listening** (scan a QR code and hear the device through your phone's Bluetooth earphones) |
| **Productivity** | **Pomodoro** · **Stopwatch** · **Reminders** (recurring alarms) · **Lists** (two-way PC sync) · **Settings** |
| **Games** | **Tetris** · **Why Barking** (fly by making noise) · **Sound Jump** (long sound = long jump) |

## Feature Tour

### 🏠 Home & App Drawer

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/home-drawer.gif" width="280" alt="Home and app drawer" /></td>
<td>

- **Home**: large pixel clock, date and city, live weather / humidity / wind / PM2.5, plus your portrait, nickname and signature.
- **Visiting cards**: short-press **UP** to flip through up to 6 cards or QR codes.
- **App drawer**: short-press **OK**, then UP/DOWN to browse the 17 apps; hide the ones you don't use from the phone page or the companion.
- **Phone setup**: on first boot join the `Passport-WiFi-XXXX` hotspot and finish Wi-Fi, avatar, cards and profile in a phone browser — no app needed. Long-press **DOWN** to reopen it anytime.

</td>
</tr>
</table>

### 🗣️ Xiaozhi AI: say it, and it's done

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/xiaozhi.gif" width="280" alt="Xiaozhi AI" /></td>
<td>

**Double-press OK** on any screen (even asleep) to wake Xiaozhi; short-press to interrupt/end, long-press to exit. **28 built-in device tools** let you control everything in plain speech:

| Area | Just say |
| --- | --- |
| **Listen** | "Play China Voice, stop in 30 minutes" / "Play a Jay Chou song" / "Play a tech podcast" / "Show my audiobook shelf" |
| **News** | "What's hot in AI today?" / "Read today's AI briefing" / "What happened in AI this week?" (weekly report) / "How much battery is left?" |
| **Plan** | "Remind me to drink water in 10 minutes" / "Every Monday at 9 am remind me of the weekly meeting" / "Make a shopping list: milk, eggs" |
| **Focus** | "Start a Pomodoro" / "How long is left?" / "Pause the Pomodoro" |
| **Device** | "Switch to the Obsidian Studio theme" / "Set volume to 30%" / "Hide Sound Jump" / "Change my signature to Stay Curious" |

</td>
</tr>
</table>

### 🎵 QQ Music · NetEase Music

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/qq-music.gif" width="280" alt="QQ Music with live lyrics" /></td>
<td>

- **QQ Music direct playback**: QR login on your phone, then hot songs, charts, liked songs, your playlists, new releases, featured playlists and recommendations.
- **Line-by-line lyrics** with title, artist, credits and a live spectrum.
- **Continuous play**: the next track starts automatically; expired signed URLs are refreshed and playback resumes in place.
- **Voice requests**: ask Xiaozhi to play a song on QQ Music — if you're not logged in yet, it runs right after the QR login.
- **NetEase Music**: liked songs, daily picks, hot/new/rising/original charts and search after QR login.

</td>
</tr>
</table>

### 📻 City Radio

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/radio.gif" width="280" alt="City radio" /></td>
<td>

- **Local stations nationwide + CNR**: stations for your city are listed automatically, alongside national channels such as China Voice.
- **Radio-style UI**: tuning dial, big frequency digits and a dancing spectrum; UP/DOWN to switch. OK pauses and opens the station picker; press OK again to resume.
- **Station picker**: recently played, categories (100 built-in picks plus more stations online), 34 regions, local stations and phone listening.
- **Stutter-resistant HLS streaming** with fast switching, plus a sleep timer ("stop in 30 minutes").

</td>
</tr>
</table>

### 🎧 Podcasts & Audiobooks

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/podcast-book.gif" width="280" alt="Podcasts and audiobooks" /></td>
<td>

- **Podcasts**: topics such as trending, today's theme, business, stories and crosstalk, refreshed daily; cassette-style player that remembers your last episode.
- **Audiobooks**: trending, mystery, history and classic/sci-fi categories with chapter lists.
- **Pocket shelf**: keep up to 5 books, each with its own **resume position**; or double-press OK and let Xiaozhi pick for you.

</td>
</tr>
</table>

### ⏱️ Productivity

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/productivity.gif" width="280" alt="Pomodoro, stopwatch, lists and reminders" /></td>
<td>

- **Pomodoro**: 25-minute focus with 5-minute short and 15-minute long breaks, round counter and chimes.
- **Stopwatch**: 0.01 s precision with laps.
- **Lists**: tick off shopping and to-do lists, **synced both ways** with the companion.
- **Reminders**: one-off, daily, weekday or weekly alarms — or just tell Xiaozhi "remind me in 10 minutes…".

</td>
</tr>
</table>

### 🎮 Games

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/games.gif" width="280" alt="Games" /></td>
<td>

- **Tetris**: move, rotate and hard-drop with three buttons; score and line counters.
- **Why Barking**: make a noise into the mic and the puppy flies up through the pipes.
- **Sound Jump**: long sound for a long jump, short sound for a short one — 8 levels.

</td>
</tr>
</table>

### 🎙️ AI Voice · ⚙️ Settings

<table>
<tr>
<td width="300" align="center"><img src="assets/readme/voice-input.gif" width="280" alt="AI Voice" /></td>
<td width="300" align="center"><img src="assets/readme/settings.gif" width="280" alt="Settings" /></td>
</tr>
<tr>
<td>

**AI Voice** turns the device into a **low-latency wireless PC microphone**: hold UP to talk, release to send; works with your IME for voice typing. A privacy badge lights up while it listens.

</td>
<td>

**Settings**: volume, brightness, screen timeout, theme, key sounds, phone setup and Wi-Fi — all with three buttons, or just ask Xiaozhi.

</td>
</tr>
</table>

<details>
<summary><strong>⌨️ Button quick reference</strong></summary>

| Where | Action |
| --- | --- |
| **Anywhere** | **Double-press OK**: wake Xiaozhi (even asleep); short-press to interrupt/end, long-press to exit |
| **Home** | OK: app drawer · UP: flip 6 cards/QR codes · DOWN: home details · long DOWN: phone setup |
| **In apps** | UP/DOWN: navigate/page · OK: select/play · long OK: go back |

</details>

<a name="windows-companion-ai-passport-studio"></a>

## Desktop Companion AI Passport Studio

| Download Studio 1.0.0 (ZIP) | Launch instructions | Checksum |
| --- | --- | --- |
| [Windows 10/11 · 64-bit](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-win64-portable.zip) | Choose **Extract All**, then open `AI-Passport-Studio.exe`. Keep the `_internal` folder beside it. | [SHA-256](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-win64-portable.zip.sha256) |
| [Mac · Apple silicon (beta)](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-arm64.zip) | Unzip in Finder, drag AI Passport Studio to Applications, then open it. | [SHA-256](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-arm64.zip.sha256) |
| [Mac · Intel (beta)](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-x86_64.zip) | Unzip in Finder, drag AI Passport Studio to Applications, then open it. | [SHA-256](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-x86_64.zip.sha256) |

**On first launch**, allow local network access on your Mac. The beta lacks Apple Developer ID signing and notarization. If macOS cannot verify the developer, check the download source and checksum. Only if you trust the app, choose **Open Anyway** under **System Settings → Privacy & Security**.

**To pair**, connect your computer and the device running Passport OS to the same Wi-Fi network. In Studio, click **开始配对** (Start pairing), enter the **6-digit code** shown on the device, then click **确认配对** (Confirm).

The Mac beta has no desktop pets, tray icon, global shortcuts or automatic mic activation. Closing the window quits Studio. Install client updates manually from the [Studio release page](https://github.com/manchunx7-bit/passport-os/releases/tag/studio-v1.0.0). Pairing, audio and USB flashing on Mac still need testing with a physical Passport.

<div align="center">
<img src="assets/readme/studio.gif" width="760" alt="AI Passport Studio" />
</div>

- **Remote control & sync**: battery and signal trends (6 h / 24 h / 7 d), live screen mirror, app visibility, one-click Xiaozhi chats, and two-way sync for lists, reminders, Pomodoro, cards and portraits.
- **Firmware backup & safe upgrade**: built-in 8 MB serial full-flash backup and safe `0x10000` app upgrade with automatic readback SHA256 verification.
- **Wireless microphone** on Windows uses [VB-CABLE](https://vb-audio.com/Cable/) and supports voice typing hotkeys. On Mac, install [BlackHole 2ch](https://github.com/ExistentialAudio/BlackHole), restart Studio, select BlackHole 2ch as the input in your calling app, then choose **随身语音 → 开启设备麦克风** in Studio.
- **Light & dark appearance**.

### 🐾 3D Desktop Pets (Windows only)

<div align="center">
<img src="assets/readme/desktop-pets.gif" width="760" alt="3D desktop pets" />
</div>

An always-on-top transparent companion. Five characters, four looks each: **Rongrong** (calico / ginger / blue / ragdoll cat), **Doushiba** (red / black / cream / sesame shiba), **Mianmian** (lop-eared rabbit), **Aurora** (penguin) and **Xiaozhi**.

- Types along on a tiny keyboard as you type; save up keystrokes to **feed it treats**.
- **Lip-syncs** while the device talks, **covers its eyes** on password fields, and **hides** during fullscreen games or videos.
- Signature moves, idle animations, drag-to-place and click-through; toggle with `Ctrl+Alt+P`.

## Install

### Option 1: Let your AI do it (recommended)

Send the prompt under **Install device firmware with AI** near the top of this page to your AI coding agent. Following the [AI install guide](AI_INSTALL.md), it checks the hardware → backs up the whole flash → downloads and verifies firmware → flashes → guides Wi-Fi setup, asking for your OK before any write.

### Option 2: Flash prebuilt firmware manually

Download from the [community firmware page](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) — no compiler needed.

> [!WARNING]
> - **Exact hardware required**: only for **FoloToy AI Passport (ESP32-C3, 8 MB Flash, DIO, 80 MHz)**.
> - **Choose the right binary (back up first)**: `*-full.bin` at `0x0` for a fresh install or reset; `*-app.bin` at `0x10000` to upgrade while keeping Wi-Fi, cards and pairings. **Never flash `*-app.bin` to `0x0`** or the device won't boot.

See the [**Safe Flashing Guide**](safe-flashing.en.md) for full `esptool` commands and recovery. On first boot, join `Passport-WiFi-XXXX` and open `http://192.168.4.1`.

### Install the companion (optional)

[Download for Windows or Mac and pair your device](#desktop-companion-ai-passport-studio)

<details>
<summary>For developers · Run Studio from source</summary>

The source is in [companion/](../companion/).

```bat
:: Windows (Python 3.11+; VB-CABLE for the wireless mic)
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
python -m venv companion\.venv
companion\.venv\Scripts\pip install -r companion\requirements.txt
companion\Start_Passport_Studio.bat
```

</details>

## Build from Source

Requires **Git** and **ESP-IDF 5.5.3**:

```bash
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
bash build.sh release
```

Outputs: `build-public/FoloToy-AI-Passport-full.bin` (`0x0`) and `build-public/passport-os.bin` (`0x10000`). After editing code, run `bash tools/validate.sh --static` for static checks and host tests.

- **Related projects**: [Muse (`ai-passport-muse`)](https://github.com/manchunx7-bit/ai-passport-muse) · [AI Voice (`folo-ai-passport-voice`)](https://github.com/manchunx7-bit/folo-ai-passport-voice)

## Support the Project

If Passport OS is useful to you, consider giving it a **Star** ⭐ or buying the author a coffee:

<div align="center">
<table>
  <tr>
    <td align="center">
      <img src="assets/sponsor-wechat.png" width="220" alt="WeChat Pay" /><br />
      <strong>WeChat Pay</strong>
    </td>
    <td align="center">
      <img src="assets/sponsor-alipay.jpg" width="220" alt="Alipay" /><br />
      <strong>Alipay</strong>
    </td>
  </tr>
</table>
</div>

## License & Acknowledgments

- Licensed under the [MIT License](../LICENSE), with third-party notices preserved in [JOLLYBOT-NOTICE.md](../main/apps/muse/JOLLYBOT-NOTICE.md) and [THREE-LICENSE.txt](../companion/ui/assets/vendor/THREE-LICENSE.txt).
- Thanks to FoloToy for the hardware platform, Leo's LEO RADIO and AIHOT, and everyone in the community sharing feedback and testing!
