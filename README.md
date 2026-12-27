**下载 AI Passport Studio 1.0.0 电脑伴侣** · [启动与配对](#电脑伴侣-ai-passport-studio)

**[Windows 10/11 · 64 位](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-win64-portable.zip)**　|　**[Mac · Apple 芯片（测试版）](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-arm64.zip)**　|　**[Mac · Intel（测试版）](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-x86_64.zip)**

Mac 用户打开苹果菜单 →「关于本机」。看到「芯片 Apple M…」选 Apple 芯片版，看到「处理器 Intel」选 Intel 版。安装电脑伴侣无需 Python 或刷机。

> **🤖 AI 一键安装设备固件**：把下面这句话发给你的 AI 助手（Claude Code / Codex / Cursor / Gemini CLI 等），它会带你完成备份、下载、烧录和配网：
>
> ```text
> 请阅读 https://raw.githubusercontent.com/manchunx7-bit/passport-os/main/docs/AI_INSTALL.md 并按步骤帮我把 Passport OS 安装到我的 FoloToy AI Passport 上。
> ```

<div align="center">

<img src="companion/ui/assets/logo.png" width="88" alt="Passport OS Logo" />

# Passport OS

**把 FoloToy AI Passport 打造成顺手好用的随身智能终端与桌面伴侣**

<p>
  <a href="https://github.com/manchunx7-bit/passport-os/releases/tag/v0.2.0-rc.78"><img src="https://img.shields.io/badge/Version-v0.2.0--rc.78-16a34a?style=flat-square" alt="Version v0.2.0-rc.78" /></a>
  <img src="https://img.shields.io/badge/Hardware-ESP32--C3%20%7C%208%20MB%20Flash-2563eb?style=flat-square" alt="ESP32-C3 8 MB Flash" />
  <img src="https://img.shields.io/badge/Companion-Windows%20%2B%20macOS-0891b2?style=flat-square" alt="Windows 与 macOS 电脑伴侣" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-6b7280?style=flat-square" alt="License MIT" /></a>
</p>

**简体中文** · [English](docs/README.en.md)

[功能一览](#功能一览) · [功能详解](#功能详解) · [电脑伴侣](#电脑伴侣-ai-passport-studio) · [安装](#安装) · [源码构建](#源码构建) · [支持项目](#支持项目)

<br />

<img src="docs/assets/readme/tour.gif" width="340" alt="Passport OS 实机界面巡览" />

<sub>以上画面均为设备实机截屏（240×320），非渲染效果图</sub>

</div>

---

Passport OS 是专为 **FoloToy AI Passport**（ESP32-C3、8 MB Flash、无 PSRAM）打造的开源固件。三颗实体按键、一块 240×320 小屏、一支麦克风和一个扬声器，装下了：

<div align="center">

| 🏠 首页底座 | 📱 17 款应用 | 🎨 7 套主题 | 🗣️ 28 项小智语音工具 | 💻 Windows 与 macOS 伴侣 |
| :---: | :---: | :---: | :---: | :---: |
| 时钟 · 天气 · 人像 · 名片 | 语音 · 音乐 · 电台 · 效率 · 游戏 | 经典绿 / 旅行仪器 / 像素白 / 霓虹黑 / 曜石工坊 | 一句话操控整台设备 | 无线麦 · 遥控同步 · 屏幕镜像 |

</div>

> **[v0.2.0-rc.78 预发布](https://github.com/manchunx7-bit/passport-os/releases/tag/v0.2.0-rc.78)** · [简体中文升级固件](https://github.com/manchunx7-bit/passport-os/releases/download/v0.2.0-rc.78/FoloToy-AI-Passport-v0.2.0-rc.78-app.bin) · [繁體中文升級韌體](https://github.com/manchunx7-bit/passport-os/releases/download/v0.2.0-rc.78/FoloToy-AI-Passport-v0.2.0-rc.78-zh-TW-app.bin)
>
> 已安装 Passport OS 的设备请用应用镜像升级，写入 `0x10000`。打开 Studio 1.0.0「更新中心」，通过 USB 连接设备。在 rc.76 上请手动选择「简体中文」或「繁體中文」，核对串口后再升级。首次安装请查看预发布页的完整镜像。

## 功能一览

| 类别 | 应用与能力 |
| --- | --- |
| **首页与个性化** | 时钟、当地天气与 PM2.5、真彩原图人像、最多 6 张随身名片/二维码；7 套主题（含「日光」「静夜」名片首页与九宫格应用页）；手机热点离线配网与资料定制；不常用应用可随时隐藏 |
| **AI 与语音** | **小智 AI**（全局唤醒、对话与设备控制）· **AI 随身语音**（电脑无线麦/语音输入）· **Muse**（轻量流式对话，自动同步电脑代理） |
| **音频娱乐** | **QQ 音乐**（扫码登录、热歌/歌单/新歌、滚动歌词、自动连播）· **网易云音乐**（扫码登录/歌单/搜歌）· **城市收音机**（全国省市台与央广直播）· **播客** · **听书**（书架断点续播） · **手机耳机播放**（手机扫码，用蓝牙耳机听设备里的声音） |
| **效率工具** | **番茄时钟** · **秒表** · **备忘提醒**（周期响铃）· **文字清单**（与电脑双向同步）· **设置** |
| **小游戏** | **俄罗斯方块** · **你在狗叫什么**（用声音控制飞行）· **声音跳一跳**（长声跳远、短声跳近） |

## 功能详解

### 🏠 首页与应用抽屉

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/home-drawer.gif" width="280" alt="首页与应用抽屉" /></td>
<td>

- **首页底座**：大号像素时钟、日期与城市、实时天气 / 湿度 / 风力 / PM2.5，左侧是你的真彩人像、昵称与签名。
- **随身名片**：短按 **上键** 翻看最多 6 张名片或二维码（微信、个人主页……），见面直接扫。
- **应用抽屉**：短按 **确定** 进入，上下键逐张浏览 17 款应用；不常用的应用可在手机设置页或电脑伴侣中隐藏。
- **手机配网**：首次开机连接热点 `Passport-WiFi-XXXX`，手机浏览器即可完成 Wi-Fi、头像、名片与资料设置，无需安装 App；长按 **下键** 随时再次进入。

</td>
</tr>
</table>

### 🗣️ 小智 AI：你说一句，它来操作

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/xiaozhi.gif" width="280" alt="小智 AI" /></td>
<td>

任意界面（含息屏待机）**双击确定键** 即可唤醒小智；对话中短按打断/结束，长按退出。内置 **28 项设备工具**，用自然口语直接操控整台设备：

| 场景 | 你可以这样说 |
| --- | --- |
| **听内容** | “播放中国之声，半小时后停止” / “放一首周杰伦” / “播一期科技播客” / “看看我的听书书架” |
| **查资讯** | “今天有什么 AI 热点？” / “播报今天的 AI 日报” / “这周 AI 圈有什么大事？”（AI 周报）/ “现在电量多少？” |
| **记日程** | “10 分钟后提醒我喝水” / “每周一早九点提醒开周会” / “建一个购物清单：牛奶、鸡蛋” |
| **抓专注** | “开始一个番茄钟” / “还剩多久？” / “暂停番茄钟” |
| **调设备** | “切换到曜石工坊主题” / “音量调到 30%” / “隐藏声音跳一跳” / “把签名改成保持好奇” |

</td>
</tr>
</table>

### 🎵 QQ 音乐 · 网易云音乐

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/qq-music.gif" width="280" alt="QQ 音乐滚动歌词" /></td>
<td>

- **QQ 音乐直连播放**：手机扫码登录，浏览热门歌曲、流行榜、我喜欢、我的歌单、新歌首发、精选歌单与猜你喜欢。
- **逐句滚动歌词**：播放页同步显示歌名、歌手、词曲信息与当前歌词行，配合实时频谱条。
- **自动连播**：一首结束自动接下一首；签名地址过期会自动重新取址，从原位置续播。
- **小智点歌**：“用 QQ 音乐放一首……”，未登录时会在扫码成功后自动执行。
- **网易云音乐**：扫码登录后可听我喜欢的音乐、每日推荐、热歌榜/新歌榜/飙升榜/原创榜，并支持搜歌。

</td>
</tr>
</table>

### 📻 城市收音机

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/radio.gif" width="280" alt="城市收音机" /></td>
<td>

- **全国省市台 + 央广**：按所在城市自动排好本地电台，另有中国之声等央广频道。
- **收音机式界面**：仿真刻度盘、频率大字与跳动的频谱条，上下键换台，按确定键暂停并进入选台页，再按一次继续播放。
- **选台页**：最近听过、分类（内置 100 个精选台，另可查更多在线台）、34 个地区、本地电台和手机耳机播放。
- **HLS 直播防卡顿**：边缓冲边播放，快速切台不卡死；支持定时关闭（对小智说“半小时后停止”）。

</td>
</tr>
</table>

### 🎧 播客与听书

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/podcast-book.gif" width="280" alt="播客与听书" /></td>
<td>

- **播客**：热门播客、今日主题、商业资讯、故事人文、相声评书等分类，按日更新；磁带造型播放器，记住上次单集。
- **听书**：热播有声书、悬疑推理、历史评书、名著科幻等分类，章节列表一键跳转。
- **口袋书架**：最多收藏 5 本，每本独立 **断点续播**；也可以双击确定让小智直接点播。

</td>
</tr>
</table>

### ⏱️ 效率工具

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/productivity.gif" width="280" alt="番茄时钟、秒表、清单与提醒" /></td>
<td>

- **番茄时钟**：25 分钟专注，穿插 5 分钟短休息与 15 分钟长休息，统计已完成轮数，阶段结束响铃提醒。
- **秒表**：精确到 0.01 秒，支持分段记录。
- **文字清单**：购物单、待办单随手勾选，与电脑伴侣 **双向同步**。
- **备忘提醒**：一次性或每天 / 工作日 / 每周重复，到点响铃；可以直接对小智说“10 分钟后提醒我……”。

</td>
</tr>
</table>

### 🎮 小游戏

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/games.gif" width="280" alt="小游戏" /></td>
<td>

- **俄罗斯方块**：三颗按键完成左右移动、旋转和直落，带分数与行数统计。
- **你在狗叫什么**：对着麦克风“叫”一声，小狗就往上飞，穿过一根根柱子。
- **声音跳一跳**：长声跳远、短声跳近，8 个关卡由易到难。

</td>
</tr>
</table>

### 🎙️ AI 随身语音 · ⚙️ 设置

<table>
<tr>
<td width="300" align="center"><img src="docs/assets/readme/voice-input.gif" width="280" alt="AI 随身语音" /></td>
<td width="300" align="center"><img src="docs/assets/readme/settings.gif" width="280" alt="设置" /></td>
</tr>
<tr>
<td>

**AI 随身语音**：设备变成电脑的 **低延迟无线麦克风**。按住上键说话，松开即发送；可配合电脑输入法实现语音打字。设备收音时屏幕会亮起隐私角标。

</td>
<td>

**设置**：音量、屏幕亮度、自动息屏、外观主题、按键音效、手机设置与无线网络，全部用三颗按键完成；也可以让小智帮你改。

</td>
</tr>
</table>

<details>
<summary><strong>⌨️ 实体按键速查</strong></summary>

| 位置 | 操作 |
| --- | --- |
| **任意界面** | **双击确定**：唤醒小智（含息屏）；对话中短按打断/结束，长按退出 |
| **首页** | 短按确定：进入应用抽屉 · 短按上键：翻看 6 张名片/二维码 · 短按下键：首页详情 · 长按下键：手机设置 |
| **应用内** | 上/下键：切换与翻页 · 短按确定：确认/播放 · 长按确定：逐级返回 |

</details>

## 电脑伴侣 AI Passport Studio

| 下载 Studio 1.0.0（ZIP） | 启动方法 | 校验文件 |
| --- | --- | --- |
| [Windows 10/11 · 64 位](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-win64-portable.zip) | 右键选择「全部解压」，双击 `AI-Passport-Studio.exe`，保留同目录的 `_internal` 文件夹。 | [SHA-256](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-win64-portable.zip.sha256) |
| [Mac · Apple 芯片测试版](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-arm64.zip) | 用访达解压，将 AI Passport Studio 拖到「应用程序」后打开。 | [SHA-256](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-arm64.zip.sha256) |
| [Mac · Intel 测试版](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-x86_64.zip) | 用访达解压，将 AI Passport Studio 拖到「应用程序」后打开。 | [SHA-256](https://github.com/manchunx7-bit/passport-os/releases/download/studio-v1.0.0/AI-Passport-Studio-macOS-x86_64.zip.sha256) |

**首次在 Mac 上打开**时请允许访问本地网络。测试版尚未经过 Apple 开发者 ID 签名和公证。若系统无法验证开发者，请先核对来源和校验值，确认可信后在「系统设置 → 隐私与安全性」中选择「仍要打开」。

**配对**时让电脑和已运行 Passport OS 的设备连接同一 Wi-Fi。在 Studio 中点「开始配对」，输入设备屏幕上的 **6 位配对码**，再点「确认配对」。

Mac 测试版暂不支持桌宠、系统托盘、全局快捷键和自动唤醒收音。关闭窗口会退出伴侣。客户端请从 [Studio 发布页](https://github.com/manchunx7-bit/passport-os/releases/tag/studio-v1.0.0) 手动下载安装。Mac 上的实机配对、语音和 USB 刷写仍待验证。

<div align="center">
<img src="docs/assets/readme/studio.gif" width="760" alt="AI Passport Studio 界面" />
</div>

- **设备遥控与同步**：电量与信号趋势（6 h / 24 h / 7 d）、设备画面镜像、显隐应用、一键发起小智对话，与设备双向同步清单、提醒、番茄钟与名片头像。
- **固件备份与安全升级**：内置 8 MB 串口整片备份与 `0x10000` 安全升级（升级前自动备份并读回校验 SHA256，防止误刷变砖）。
- **无线麦克风**在 Windows 上搭配 [VB-CABLE](https://vb-audio.com/Cable/) 使用，支持热键和语音打字。在 Mac 上安装 [BlackHole 2ch](https://github.com/ExistentialAudio/BlackHole) 后重启 Studio，在通话软件中选择 BlackHole 2ch 作为输入，再到「随身语音」点「开启设备麦克风」。
- **深浅色外观**：跟随喜好切换浅色 / 深色界面。

### 🐾 3D 桌面宠物（仅 Windows）

<div align="center">
<img src="docs/assets/readme/desktop-pets.gif" width="760" alt="3D 桌面宠物：绒绒、豆柴、棉棉、极光、小智" />
</div>

透明置顶的桌面伙伴，五位角色各有 4 套外观：**绒绒**（三花 / 暖橘 / 蓝白 / 布偶猫）、**豆柴**（赤柴 / 黑柴 / 奶柴 / 胡麻）、**棉棉**（垂耳兔）、**极光**（企鹅）和 **小智**。

- 你敲键盘，它跟着在小键盘上打字；攒够按键可以 **喂零食**。
- 设备说话时 **对口型**；输入密码时自动 **捂眼睛**；全屏游戏或视频时 **自动隐藏**。
- 招牌动作、闲时小动作、拖拽摆放与鼠标穿透；快捷键 `Ctrl+Alt+P` 随时显示/隐藏。

## 安装

### 方式一：让 AI 帮你装（推荐）

把本页顶部「AI 一键安装设备固件」中的指令发给你的 AI 编程助手即可。它会按 [AI 代装指南](docs/AI_INSTALL.md) 依次完成：核对硬件 → 整片备份 → 下载并校验固件 → 烧录 → 指导配网，写入前会先征求你的同意。

### 方式二：手动刷入预编译固件

前往 [社区固件页面](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) 下载，无需搭建编译环境。

> [!WARNING]
> - **硬件匹配**：仅适用于 **FoloToy AI Passport（ESP32-C3、8 MB Flash、DIO 80 MHz）**，请勿刷入其他硬件。
> - **区分烧录方式（刷前请先整片备份）**：首次安装或重置，将 `*-full.bin` 写入 `0x0`；保留 Wi-Fi、名片与配对记录升级，仅将 `*-app.bin` 写入 `0x10000`。**切勿把 `*-app.bin` 写到 `0x0`**，否则会无法启动！

详细命令与救砖流程见 [**安全刷机指南**](docs/safe-flashing.zh_CN.md)。首次开机连接热点 `Passport-WiFi-XXXX` 并访问 `http://192.168.4.1` 即可配网。

### 安装电脑伴侣（可选）

[下载 Windows 或 Mac 版并查看配对步骤](#电脑伴侣-ai-passport-studio)

<details>
<summary>开发者选项 · 从源码运行电脑伴侣</summary>

源码位于 [companion/](companion/)。

```bat
:: Windows 安装与启动（需 Python 3.11+，无线麦另需安装 VB-CABLE）
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
python -m venv companion\.venv
companion\.venv\Scripts\pip install -r companion\requirements.txt
companion\Start_Passport_Studio.bat
```

</details>

## 源码构建

需要 **Git** 与 **ESP-IDF 5.5.3**：

```bash
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
bash build.sh release
```

构建产物位于 `build-public/FoloToy-AI-Passport-full.bin`（`0x0`）与 `build-public/passport-os.bin`（`0x10000`）。修改源码后可运行 `bash tools/validate.sh --static` 执行静态检查与主机回归测试。

- **相关独立项目**：[Muse 模块 (`ai-passport-muse`)](https://github.com/manchunx7-bit/ai-passport-muse) · [AI 随身语音 (`folo-ai-passport-voice`)](https://github.com/manchunx7-bit/folo-ai-passport-voice)

## 支持项目

如果 Passport OS 对你有帮助，欢迎点亮右上角 **Star** ⭐，也欢迎请作者喝杯咖啡，支持项目持续维护与更新：

<div align="center">
<table>
  <tr>
    <td align="center">
      <img src="docs/assets/sponsor-wechat.png" width="220" alt="微信支持" /><br />
      <strong>微信支持</strong>
    </td>
    <td align="center">
      <img src="docs/assets/sponsor-alipay.jpg" width="220" alt="支付宝支持" /><br />
      <strong>支付宝支持</strong>
    </td>
  </tr>
</table>
</div>

## 开源许可与致谢

- 本项目主体采用 [MIT 许可证](LICENSE)，第三方组件保留各自声明（[Muse 声明](main/apps/muse/JOLLYBOT-NOTICE.md) · [Three.js 许可](companion/ui/assets/vendor/THREE-LICENSE.txt)）。
- 感谢 FoloToy 提供的硬件平台，感谢 Leo 的 LEO RADIO 与 AIHOT 开放资讯，感谢社区每一位反馈和帮忙测试的朋友！
