<div align="center">

<img src="../companion/ui/assets/logo.png" width="88" alt="Passport OS Logo" />

# Passport OS

**Turn FoloToy AI Passport into a practical pocket smart terminal and desktop companion**

<p>
  <a href="release-rc63.md"><img src="https://img.shields.io/badge/Version-v0.2.0--rc.63-16a34a?style=flat-square" alt="Version v0.2.0-rc.63" /></a>
  <img src="https://img.shields.io/badge/Hardware-ESP32--C3%20%7C%208%20MB%20Flash-2563eb?style=flat-square" alt="ESP32-C3 8 MB Flash" />
  <img src="https://img.shields.io/badge/Companion-Windows%2010%2F11-0891b2?style=flat-square" alt="Windows 10/11 Companion" />
  <a href="../LICENSE"><img src="https://img.shields.io/badge/License-MIT-6b7280?style=flat-square" alt="License MIT" /></a>
</p>

[简体中文](../README.md) · **English**

[Core Features](#core-features) · [Voice Control](#voice-control-with-xiaozhi) · [Windows Companion](#windows-companion-ai-passport-studio) · [Flashing](#flash-prebuilt-firmware) · [Build from Source](#build-from-source) · [Support the Project](#support-the-project)

</div>

---

Passport OS is an open-source firmware built for **FoloToy AI Passport** (ESP32-C3, 8 MB Flash). It brings together a **Home screen + 15 everyday apps + 5 visual themes + 26 Xiaozhi voice tools**, paired with the open-source Windows desktop companion **AI Passport Studio**.

> Current release: **`v0.2.0-rc.63`** · [Get prebuilt firmware](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) · [Release notes (ZH)](release-rc63.md)

## Core Features

| Area | Highlights |
| --- | --- |
| **Home & Personalization** | Clock, local weather & PM2.5, true-color portraits, up to 6 visiting cards/QR codes; 5 built-in themes (**Classic Green / Travel Instrument / Pixel White / Neon Dark / Obsidian Studio**), offline phone portal setup, and hideable app cards |
| **AI & Voice** | **Xiaozhi AI** (global voice control & chat), **AI Voice** (wireless PC mic / voice typing), **Muse** (streaming AI chat with automatic companion proxy sync) |
| **Audio & Media** | **City Radio** (local/province & CNR/QingTing HLS streams with fast switching), **NetEase Music** (QR login, playlists & search), **Podcast** (daily page rotation), **Audiobook** (5-book shelf resume) |
| **Productivity & Games** | **Pomodoro**, **Stopwatch**, **Reminders** (recurring alarms), **Lists** (two-way PC sync), **Tetris**, **Why Barking**, **Sound Jump**, **Settings** |

<details>
<summary><strong>Hardware Button Quick Reference</strong></summary>

- **Global double-press OK**: Wake Xiaozhi from any screen (including sleep); short-press OK to interrupt/end, long-press OK to exit.
- **Home**: Short-press OK to open the app drawer; short-press Up to flip through 6 cards/QR codes; short-press Down for Home details; long-press Down for Phone Setup.
- **Inside Apps**: Up/Down to navigate or turn pages, short-press OK to select/play, long-press OK to go back.

</details>

## Voice Control with Xiaozhi

Double-press the **OK button** anywhere (even when the screen is off) to wake Xiaozhi and control the device using **26 built-in voice tools**:

| Just say | What the device does |
| --- | --- |
| **Play audio** | "Play China Voice for 30 minutes" / "Play a tech podcast" / "Check my audiobook shelf" / "Play my liked songs" |
| **Check info** | "What are today's AI highlights?" / "Read today's AI briefing" / "Check battery and weather" |
| **Tasks & alarms** | "Remind me to drink water in 10 minutes" / "Every Monday at 9 am..." / "Create a shopping list: milk, eggs" |
| **Focus** | "Start a Pomodoro" / "How much time is left?" / "Pause Pomodoro" |
| **Device settings** | "Switch to Obsidian Studio theme" / "Set volume to 30%" / "Hide Sound Jump" / "Set signature to Stay Curious" |

## Windows Companion: AI Passport Studio

Located in [`companion/`](../companion/), this **Windows 10/11** desktop app pairs securely over the same Wi-Fi using a **6-digit on-screen code**:

- **Remote Control & Sync**: View battery and Wi-Fi signal trends (6 h / 24 h / 7 d), mirror the device screen, toggle app visibility, trigger single-turn Xiaozhi chats, and sync checklists, reminders, Pomodoro sessions, profiles, and portraits two-way.
- **Wireless Virtual Microphone**: Works with VB-CABLE so holding a PC hotkey turns the device into a low-latency wireless mic (enforces an on-device privacy badge while capturing).
- **3D Desktop Pet**: Always-on-top transparent companion featuring **Cat (Calico / Orange / Blue / Ragdoll), Shiba, Frog, and Xiaozhi** — lip-syncs to speech, taps keys while typing, earns treats, covers its eyes on password fields, and hides behind fullscreen games (`Ctrl+Alt+P` to toggle).

```bat
:: Windows setup & launch (Python 3.11+ required; VB-CABLE needed for wireless mic)
python -m venv companion\.venv
companion\.venv\Scripts\pip install -r companion\requirements.txt
companion\Start_Passport_Studio.bat
```

## Flash Prebuilt Firmware

No compiler setup needed — download the prebuilt package from the [latest firmware page](https://ai-passport.folotoy.cn/plays/438/?v=5579-4).

> [!WARNING]
> - **Exact hardware required**: Only for **FoloToy AI Passport (ESP32-C3, 8 MB Flash, DIO, 80 MHz)**. Do not flash onto incompatible boards.
> - **Choose the right binary (back up first)**: Flash `*-full.bin` at `0x0` for a fresh install or full reset. Flash `*-app.bin` at `0x10000` only when upgrading Passport OS while keeping your Wi-Fi, cards, and pairings. **Never flash `*-app.bin` to `0x0`**, or the device will fail to boot!

See the [**Safe Flashing Guide**](safe-flashing.en.md) for full `esptool` commands and recovery steps. On first boot, connect to the `Passport-WiFi-XXXX` hotspot and open `http://192.168.4.1`.

## Build from Source

Requires **Git** and **ESP-IDF 5.5.3**:

```bash
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
bash build.sh release
```

Outputs are written to `build-public/FoloToy-AI-Passport-full.bin` (`0x0`) and `build-public/passport-os.bin` (`0x10000`). After editing code, run `bash tools/validate.sh --static` for static checks and host tests.

- **Related projects**: [Muse (`ai-passport-muse`)](https://github.com/manchunx7-bit/ai-passport-muse) · [AI Voice (`folo-ai-passport-voice`)](https://github.com/manchunx7-bit/folo-ai-passport-voice)

## Support the Project

If Passport OS is useful to you, consider giving it a **Star** ⭐ or buying the author a coffee to support ongoing development:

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
