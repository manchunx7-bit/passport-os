<div align="center">

# Passport OS

**把一块小硬件，折腾成每天会用的小玩意。**

FoloToy AI Passport 社区固件 · ESP32-C3 · 8 MB Flash · 15 款应用 · 5 套主题

**和小智说句话，调音量、切主题、点歌听播客、设提醒，让这台小设备替你做点事。**

**简体中文** · [English](docs/README.en.md)

[最新版本](#最新版本与固件) · [语音控制](#你说一句小智来操作) · [十五款应用](#十五款应用装进口袋) · [主题与人像](#五套主题与真彩人像) · [安装固件](#先用起来) · [自己改一版](#把它改成你的版本)

</div>

---

## 从自己想用开始

首先，感谢大家对这个项目的喜欢和支持。收到这么多反馈，让这件原本只为自己做的小事，多了很多继续折腾的理由。

制作 Passport OS 的初衷很简单：把这块硬件变成一个我自己会经常使用的“小玩意”。经过一轮轮尝试和筛选，我留下了日常用得上的 15 款功能与应用：能聊两句、听听电台播客与有声书、帮忙输入，也能计个时、玩一局。

其中，我很喜欢的一件事，是让小智把这些功能串起来。聊天时想到要听歌、记一件事、开始专注，直接说出来，它就能调用设备上的功能，帮你完成操作。

大家提出了不少有意思的个性化需求。每个人的使用习惯不同，与其把所有想法都塞进同一个固件，不如把项目开放出来，让大家自己动手：增加喜欢的功能，删掉用不上的部分，做一个更适合自己的版本。

> 希望它既能成为你日常用得上的工具，也能成为值得折腾的小玩具。大家玩得开心！

## 最新版本与固件

当前发布版本：**`v0.2.0-rc.63`**（2026-12-07）· [获取最新固件](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) · [查看 v0.2.0-rc.63 更新说明](docs/release-rc63.md)

本版本主要新特性：

- **电脑伴侣 AI Passport Studio（Windows）**：在电脑上查看电量与信号、切换设备应用、一键和小智对话、同步清单 / 提醒 / 番茄钟 / 名片头像，设备还能当电脑的无线麦克风；附带会对口型、敲键盘、输密码时捂眼的 3D 桌面宠物。见下方「电脑伴侣」。
- **配对认证**：电脑首次连接需在设备屏幕上确认 6 位码，之后所有控制请求签名防重放，未配对的电脑无法开麦、截屏或改设置。
- **设备应用开关与小智增强**：可隐藏不常用的应用；小智支持电脑端一键对话、语音启用 / 禁用应用、只说台名点播电台。
- **收音机与媒体体验提升**：修复央广及蜻蜓 FM 直播（64 kbps HLS + 24 KiB FIFO + Range 断点续传与快速换台）反复「缓冲中」/卡顿问题；播客与听书按北京时间日期轮换每日起始页（1–12 页循环，播客「今日主题」扩充至 8 个）。
- **发布前加固**：修复局域网畸形数据包导致设备重启、隐藏「提醒」后闹钟静音等问题，详见更新说明。

上一版本 [v0.2.0-rc.62](docs/release-rc62.md) 新增播客与听书（共 15 款应用）、第 5 套主题「曜石工坊」、16 位真彩原图人像与 25 项小智设备工具；手机设置页内置全国 3,180 个城市/区县目录，并可批量上传最多 6 张随身彩色名片。

## 两个老朋友

此前单独开源的 Muse 和 AI 随身语音，也有各自的源码、教程和配套内容：

| 项目 | 地址 | 内容 |
| --- | --- | --- |
| Muse | [ai-passport-muse](https://github.com/manchunx7-bit/ai-passport-muse) | Muse 应用模块源码与使用教程 |
| AI 随身语音 | [folo-ai-passport-voice](https://github.com/manchunx7-bit/folo-ai-passport-voice) | 随身语音源码、Windows 电脑端程序与使用教程 |

## 电脑伴侣

`companion/` 目录是 Windows 电脑端程序 **AI Passport Studio**，用电脑操控设备：

- 总览：电量、信号、当前应用、小智状态与 6 小时 / 24 小时 / 7 天趋势；切换应用、开始或结束小智对话、管理应用开关。
- 随身语音：设备当电脑的无线麦克风（需 VB-CABLE），按住热键开麦。
- 清单与提醒、番茄钟、名片与头像：与设备双向同步。
- 3D 桌面宠物：猫咪、柴犬、奶蛙、小智 4 个角色，`Ctrl+Alt+P` 随时显示或隐藏。

安装：Windows 10/11 + Python 3.11 及以上，在仓库根目录执行

```bat
python -m venv companion\.venv
companion\.venv\Scripts\pip install -r companion\requirements.txt
```

然后双击 `companion\Start_Passport_Studio.bat`。设备与电脑连同一 Wi-Fi，在总览页点「配对」，输入设备屏幕上的 6 位码即可。

## 先用起来

**只想使用现有功能，不需要安装 AI 工具或编译环境。** 前往 [最新固件页面](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) 获取固件。想修改功能，再看下方的源码构建流程。

适用硬件：**相同硬件版本的 FoloToy AI Passport，ESP32-C3、8 MB Flash**。外观相似的其他开发板不能直接套用。

| 你的情况 | 选择镜像 | 烧录地址 |
| --- | --- | --- |
| 首次安装，或重新体验完整配网流程 | `*-full.bin` 完整镜像 | `0x0` |
| 已安装 Passport OS，且确认分区布局一致 | `*-app.bin` 应用镜像 | `0x10000` |

> **先分清完整安装和普通升级。** 完整镜像会覆盖写入范围内的配置；彻底重置还需要擦除 Flash。想保留配网、资料和图片时，先备份并确认分区布局一致，再使用应用镜像，不能先擦除整片 Flash。

文件选择、Windows / macOS / Linux 烧录命令、数据备份与误刷恢复，见 [安全刷机指南](docs/safe-flashing.zh_CN.md)；首次配网流程见 [社区安装说明](docs/open-source-guide-draft-20261025.md)。

<details>
<summary><strong>首次开机，怎么连接手机？</strong></summary>

1. 手机连接设备发出的 `Passport-WiFi-xxxx` 热点，无需密码。
2. 在浏览器打开 `http://192.168.4.1`。
3. 按页面提示选择 Wi-Fi、设置城市和个人资料；头像与名片按需添加。
4. 完成设置后返回首页，开始使用。

小智和 Muse 需要使用者自己的服务配置；Muse 使用代理时，填写代理主机的局域网 IP 和 HTTP 端口。AI 随身语音还需要运行上方关联项目中的 Windows 程序。

</details>

## 把它改成你的版本

**这个仓库包含整机固件源码。** 你可以从现有功能出发，改界面、改交互、增删应用，再编译并烧录到匹配的硬件上。

**下载源码 → 修改功能 → 编译固件 → 烧录设备 → 真机试一试。**

### 从哪里动手

| 想改什么 | 先看这里 |
| --- | --- |
| 某个应用的界面或逻辑 | [`main/apps/`](main/apps/) |
| 应用入口、切换、设置与系统交互 | [`main/launcher/`](main/launcher/) |
| 小智语音控制与媒体交接 | [`main/device_control_mcp.cc`](main/device_control_mcp.cc) · [`main/voice_intent.cc`](main/voice_intent.cc) |
| 通用界面与字体资源 | [`main/ui/`](main/ui/) · [`main/fonts/`](main/fonts/) |
| 按键、显示、音频、电池等板级驱动 | [`components/bsp/`](components/bsp/) |
| Wi-Fi 配网与连接管理 | [`components/esp-wifi-connect/`](components/esp-wifi-connect/) |
| Muse 接入与协议适配 | [`components/passport_muse/`](components/passport_muse/) |
| 主机测试与构建工具 | [`tests/`](tests/) · [`tools/`](tools/) |

### 编译第一版

准备 **Git、ESP-IDF 5.5.3** 及其配套工具链。macOS、Linux 和 Windows 的 WSL / Git Bash 都可以直接运行构建脚本。

```bash
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
bash build.sh release
```

脚本依次从 `IDF_DIR`、`IDF_PATH` 和常见安装位置（`~/.espressif/v5.5.3/esp-idf`、`/opt/esp-idf`、`~/esp/esp-idf`）查找 ESP-IDF，并兼容 macOS EIM 安装。装在其它目录时显式指定：

```bash
IDF_DIR="$HOME/esp/esp-idf" bash build.sh release
```

Windows 若不用 WSL，可在 PowerShell 中先运行 ESP-IDF 的 `export.ps1`，再直接执行 `idf.py -B build-public ... build`；构建脚本本身需要 bash 环境。烧录方式见 [安全刷机指南](docs/safe-flashing.zh_CN.md)。

第三方组件由 ESP-IDF Component Manager 根据依赖文件获取。构建后得到：

| 文件 | 用途 |
| --- | --- |
| `build-public/FoloToy-AI-Passport-full.bin` | 完整镜像，写入 `0x0` |
| `build-public/passport-os.bin` | 应用镜像；相同分区布局的升级写入 `0x10000` |

### 改完，先检查

在已激活 ESP-IDF 5.5.3 的环境中执行：

```bash
bash tools/validate.sh --static
bash tools/validate.sh --firmware
```

第二条命令会重新构建并校验完整镜像，输出到 `build/FoloToy-AI-Passport-full.bin`。编译通过之后，仍需在设备上检查按键、显示、音频、配网及改动涉及的功能。

<details>
<summary><strong>准备分享自己的固件包？</strong></summary>

本地打包工具可以附带源码快照、manifest 和 SHA256 校验清单：

```bash
python3 tools/package_firmware.py --date YYYY-MM-DD --verification /path/to/verification-public.json
```

日期和验收文件路径需要替换为实际值。验收记录必须对应当前固件版本，且不包含私人数据。打包工具不会自动发布 GitHub Release；源码变更后要重新构建、验证，不能沿用旧版本的验证结果。

</details>

## 分享代码，保留自己的钥匙

发布构建会启用 `PASSPORT_PUBLIC_RELEASE=ON`，清空默认代理配置。每位使用者在自己的设备上填写 Wi-Fi、账号和服务凭据。

提交代码、Issue 或自己的改版时，请勿附上密码、API Token、设备配置导出、私人日志或个人图片。提交问题时，写明固件版本、硬件型号、复现步骤和是否保留了旧数据，会更容易定位。

## 许可与致谢

项目主体采用 [MIT 许可证](LICENSE)。Muse、Noise 协议和其他第三方内容遵循各自目录中的 `LICENSE`、`NOTICE` 及资源说明；Jollybot 形象的使用边界见 [单独声明](main/apps/muse/JOLLYBOT-NOTICE.md)。

感谢 FoloToy 的硬件与上游项目，也感谢所有分享想法、反馈问题和参与改进的朋友。

**从一个自己想用的小玩意开始，接下来，欢迎把它改成你的样子。**
