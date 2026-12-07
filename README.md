<div align="center">

<img src="companion/ui/assets/logo.png" width="96" alt="Passport OS Logo" />

# Passport OS

**把一块随身小硬件，打磨成每天顺手好用的随身智能终端与桌面伴侣**

<p>
  <a href="docs/release-rc63.md"><img src="https://img.shields.io/badge/Version-v0.2.0--rc.63-16a34a?style=flat-square" alt="Version v0.2.0-rc.63" /></a>
  <img src="https://img.shields.io/badge/Platform-ESP32--C3%20%7C%208%20MB%20Flash-2563eb?style=flat-square" alt="ESP32-C3 8 MB Flash" />
  <img src="https://img.shields.io/badge/ESP--IDF-5.5.3-dc2626?style=flat-square" alt="ESP-IDF 5.5.3" />
  <img src="https://img.shields.io/badge/Companion-Windows%2010%2F11-0891b2?style=flat-square" alt="Windows 10/11 Companion" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-6b7280?style=flat-square" alt="License MIT" /></a>
</p>

**简体中文** · [English](docs/README.en.md)

[项目概览](#项目概览) · [最新特性](#最新版本与固件) · [语音控制](#你说一句小智来操作) · [十五款应用](#十五款应用与首页底座) · [主题与人像](#五套主题与真彩人像) · [电脑伴侣](#电脑伴侣-ai-passport-studio) · [刷机上手](#先用起来刷入固件) · [源码构建](#开发者指南源码与构建)

</div>

---

## 项目概览

**从自己想用开始。** 制作 Passport OS 的初衷很简单：把 FoloToy AI Passport 这块小硬件，变成一个自己每天真正会放在手边用的“随身小终端”。经过多轮筛选与打磨，固件将 **首页底座 + 15 款日常应用 + 5 套视觉主题 + 26 项小智语音工具** 集成到同一个 ESP32-C3（8 MB Flash、无 PSRAM）系统中，并配套开源了 Windows 电脑伴侣 **AI Passport Studio**。

其中最有意思的设计，是让 **小智 AI** 把设备上的能力串起来：聊天时想到要听广播/播客/有声书、记一条清单、设一个周期提醒、开启番茄钟，甚至调整屏幕亮度、切换主题或隐藏不用的应用，直接开口说就行；而回到电脑前，设备还可以变成你的无线麦克风、桌面信息副屏与会互动的 3D 桌宠伙伴。

> 每个人的使用习惯都不同，与其把所有需求硬塞进同一份二进制固件，不如把整套源码与工具链完整开放出来——希望它既是你开箱即用的工具，也是值得自己动手改造的小玩具。

| 随身终端体验 | 语音与云端中枢 | Windows 电脑伴侣（Studio） |
| --- | --- | --- |
| 首页时钟 / 天气 / PM2.5 / 原图人像 / 6 张名片，5 套主题、应用自由显隐与离线配网 | 全局双击确定键随时唤起小智，通过 **26 项 MCP 工具** 联动音频、日程与系统设置 | 6 位码 X25519+HMAC 配对连接，遥控设备、双向同步、无线虚拟麦与 3D 桌面宠物 |

### 系统架构

```mermaid
flowchart LR
  Phone["手机浏览器 (http://192.168.4.1)"] -->|"首次热点配网 / 人像 / 名片 / 城市"| Device

  subgraph Device["FoloToy AI Passport (ESP32-C3 / 8 MB Flash)"]
    Home["首页底座 (时钟 / 天气 / PM2.5 / 人像 / 6 张名片)"]
    Launcher["应用抽屉 (15 款应用 + 5 套主题 + 显示开关)"]
    XZ["小智语音中枢 (26 项 MCP 设备工具)"]
    Core["音频工作区 / LVGL 界面 / 电源管理 / NVS 持久化"]
    Home --- Launcher --- XZ --- Core
  end

  Device <-->|"Wi-Fi / HTTPS / HLS"| Cloud["云端与媒体 (小智 / 央广与蜻蜓广播 / 播客听书 / 网易云 / Muse / AI 资讯)"]
  Device <-->|"UDP 33334 (X25519 + HMAC 防重放控制/同步)"| Studio
  Device -->|"UDP 33333 (短期协商密钥 无线麦音频)"| Studio

  subgraph Studio["Windows 电脑伴侣 AI Passport Studio (companion/)"]
    Dash["总览 / 电量信号趋势 / 应用管理 / 双向同步"]
    Mic["虚拟声卡无线麦克风 (VB-CABLE + AGC/抖动缓冲)"]
    Pet["Three.js 3D 桌宠 (4 角色 / 16 外观 / 键盘联动)"]
  end
```

---

## 最新版本与固件

当前发布版本：**`v0.2.0-rc.63`**（2026-12-07）· [获取社区固件](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) · [查看 v0.2.0-rc.63 详细更新说明](docs/release-rc63.md) · [查看 v0.2.0-rc.62 历史说明](docs/release-rc62.md)

### `v0.2.0-rc.63` 核心亮点

- **全新 Windows 电脑伴侣 `AI Passport Studio`（`companion/`）**：在电脑端查看电量与 Wi-Fi 信号趋势（6 小时 / 24 小时 / 7 天）、切换或隐藏设备应用、一键发起/结束单轮小智对话、画面镜像、双向同步清单/提醒/番茄钟/名片与头像；支持把设备当作电脑的无线麦克风，并附带 4 角色共 16 套外观的 3D 桌面宠物。
- **局域网安全配对与防重放认证**：电脑与设备首次连接需在设备屏幕核对 **6 位配对码**（X25519 + HMAC-SHA256），此后 UDP 33334 控制指令与 UDP 33333 随身语音/无线麦均使用认证密钥校验与防重放计数；设备最多记住 3 台电脑，「设置 → 恢复默认」可清除全部配对。
- **收音机流媒体与播客/听书每日更新**：
  - 央广与蜻蜓 FM 直播自动启用 64 kbps HLS 分片流，支持内存充足时扩展到 `24 KiB` 压缩 FIFO、`HTTP 206` Range 断点续传、1.5 秒快速重连与 tcp SACK，解决频繁「缓冲中」与卡顿；切换电台时旧连接 0.5 秒内退出（实测 2–6 ms）。
  - 播客与听书所有非精确搜索频道按北京时间日期自动轮换起始页（1–12 页循环，未对时或空页回退第 1 页，保留手动翻页），播客「今日主题」扩充至 8 个（访谈 / 科技 / 故事 / 商业 / 电影 / 历史 / 科学 / 读书）。
- **设备应用开关与小智增强**：可在 Studio 或对小智语音隐藏不常用应用（隐藏「提醒」不影响后台闹钟响铃）；小智电台支持只说台名点播（如「播放中国之声」）；随身语音上键支持「按住说话 / 点按切换」；番茄钟与提醒音量支持独立调节；手机设置自动复用已保存 Wi-Fi。
- **发布前安全与内存加固**：修复深度嵌套畸形 JSON 包导致设备重启的问题（全局嵌套上限限制为 20 层 + 预检）；修复无线麦停止缓冲生命周期、低内存头像保护、Muse 本地代理私网白名单与防降级保护。

---

## 你说一句，小智来操作

在首页、应用内甚至息屏待机状态下，**全局双击确定键** 即可随时唤醒小智对话（或从电脑伴侣总览页点击「小智」发起单轮对话）。通过内置的 **26 项 MCP 设备工具**，你可以用日常口语直接控制这台设备：

| 你只需开口说 | 设备会做什么 |
| --- | --- |
| “今天有什么 AI 热点？” / “播报今天的 AI 日报” / “查查 Claude 最新消息” | 拉取 AIHOT 实时热点、每日简报或指定关键词近况并用语音播报 |
| “播放中国之声” / “播放广东交通广播，半小时后停止” | 按台名或城市检索在线电台并开始播放，支持自动定时停播 |
| “播放我喜欢的音乐” / “播一期科技播客” / “看看我的听书书架” | 联动网易云音乐、播客或听书断点续播，支持搜索与睡前定时 |
| “10 分钟后提醒我喝水” / “每周一早上九点提醒我开周会” | 创建单次、每天、工作日或每周提醒，支持查询、修改、完成与删除 |
| “建一个购物清单：牛奶、鸡蛋” / “把牛奶标为已完成” | 新建、读取与更新文字清单条目 |
| “开始一个番茄钟” / “还剩多久？” / “暂停番茄钟” | 启动 25 分钟专注或短/长休息，查看真实剩余秒数并支持后台倒计时 |
| “切换到曜石工坊主题” / “音量调到 30%” / “隐藏声音跳一跳” | 切换 5 套主题、调节主音量/番茄钟/提醒音量、亮度、熄屏时长或显隐应用 |
| “把我的签名改成保持好奇” / “现在电量多少？天气怎么样？” | 更新首页名片姓名与个性签名，或回报电量、当前应用与本地天气/PM2.5 |

<details>
<summary><strong>查看小智已注册的全部 26 项设备工具标识符（<code>main/device_control_mcp.cc</code>）</strong></summary>

| 分类 | 工具名称 |
| --- | --- |
| 设备状态与外观 | `self.device.get_status` · `self.audio.set_volume` · `self.screen.set_brightness` · `self.settings.update` · `self.profile.update` |
| 应用调度与显隐 | `self.application.open` · `self.application.set_enabled` |
| 媒体与书架 | `self.radio.play` · `self.music.play` · `self.music.search` · `self.podcast.play` · `self.audiobook.play` · `self.audiobook.shelf` |
| AI 资讯简报 | `self.news.ai_hot` · `self.news.ai_daily` · `self.news.ai_news` |
| 提醒与日程 | `self.reminder.create` · `self.reminder.list` · `self.reminder.update` · `self.reminder.complete` · `self.reminder.delete` · `self.reminder.get_context` |
| 清单与专注 | `self.list.create` · `self.list.read` · `self.list.update` · `self.pomodoro.control` |

</details>

---

## 十五款应用与首页底座

系统由常驻的 **首页底座** 与应用抽屉中的 **15 款应用** 组成（应用顺序与注册表一致，可在电脑伴侣或语音中按需隐藏除「设置」外的应用卡片）：

| 入口 | 类别 | 核心功能 | 联网 / 账号依赖 | 可隐藏 |
| --- | --- | --- | --- | --- |
| **首页底座** | 系统桌面 | 点阵/主题时钟、室外天气与 PM2.5、个人资料、真彩/主题人像、最多 6 张随身名片/二维码 | 联网同步天气、PM2.5 与 SNTP 校时 | 常驻 |
| **小智** | AI 对话 | 实时表情与声波互动、长回复阅读区、对话期性能档加速，接入 26 项设备控制工具 | Wi-Fi 与小智激活绑定 | 支持 |
| **城市收音机** | 在线广播 | 全国省市目录 + 央广推荐台，支持台名搜索、24 KiB HLS 防卡顿、0.5 s 快切与睡眠定时 | Wi-Fi 与在线电台源 | 支持 |
| **网易云音乐** | 在线音乐 | 个人账号扫码登录，播放“我喜欢”、每日推荐、个人/热门歌单与关键词搜歌 | Wi-Fi 与个人网易云账号 | 支持 |
| **播客** | 音频内容 | 热门播客、今日主题（8 分类）、商业资讯、故事人文、相声评书，按日轮换起始页与断点续播 | Wi-Fi 与在线播客源 | 支持 |
| **听书** | 有声小说 | 热播有声书、悬疑推理、历史评书、名著科幻 4 频道，5 本书架持久化与自动下一集 | Wi-Fi 与在线有声书源 | 支持 |
| **AI 随身语音** | 桌面麦 / 语音输入 | 配合电脑伴侣作为无线麦克风，或快捷发送语音识别文字上屏；支持按住说话/点按切换 | 需连接同一局域网并运行 Studio | 支持 |
| **Muse** | AI 伴侣对话 | 轻量文字流式对话（支持局域网代理配置），无需重启即可与电脑伴侣自动同步代理状态 | Wi-Fi 与个人 Muse SDK Token | 支持 |
| **番茄时钟** | 效率专注 | 25 分钟专注 / 5 分钟短休 / 15 分钟长休，后台息屏持续计时，独立三组双短铃提示 | 离线可用 | 支持 |
| **秒表** | 效率工具 | 单调毫秒级计时、分圈记录（Lap）、暂停/继续与自动息屏下保持计时准确 | 离线可用 | 支持 |
| **备忘提醒** | 日程提醒 | 单次、每天、工作日、每周周期提醒，支持贪睡/完成与独立提醒音量（隐藏卡片仍响铃） | 离线响铃；重启需联网 SNTP 对时 | 支持 |
| **文字清单** | 待办清单 | 本地多条目待办/购物清单，支持勾选完成、删改与电脑伴侣双向实时同步 | 离线可用 | 支持 |
| **俄罗斯方块** | 休闲游戏 | 单对象高帧率按条带自绘、经典方块消除与高分体验 | 离线可用 | 支持 |
| **你在狗叫什么** | 声音互动 | 声控互动小游戏（含小游戏音效独立生命周期管理） | 离线可用 | 支持 |
| **声音跳一跳** | 声控闯关 | 按麦克风发声时长控制蓄力跳跃距离的声控挑战游戏 | 离线可用 | 支持 |
| **设置** | 系统配置 | 整机/番茄钟/提醒音量、亮度、自动熄屏、5 套主题、按键音、无线网络、手机设置与恢复默认 | 离线可用（始终保留入口） | 常驻 |

<details>
<summary><strong>全机实体按键速查表</strong></summary>

- **全局双击确定键**：任意界面（含息屏状态）直接唤醒并进入小智对话；对话中短按确定打断/结束，长按确定退出。
- **首页状态**：短按确定进入应用抽屉；短按上键翻看最多 6 张随身名片/二维码；短按下键查看首页详情；长按下键打开「手机设置」。
- **应用内部**：上/下键切换选项或翻页，短按确定确认/播放，长按确定逐级返回应用抽屉 → 首页；长按上键/下键可按屏幕提示触发次级操作（如播客/听书翻页）。
- **息屏待机**：首次按键先点亮屏幕，随后按键才执行功能操作，避免口袋误触（双按确定可直接唤醒进入小智）。

</details>

---

## 五套主题与真彩人像

固件统一重绘了 5 套完整视觉主题，贯穿首页时钟/天气、应用抽屉图标、设置页面、播放器与小智对话界面：

| 主题名称 | 内部标识 | 视觉风格 |
| --- | --- | --- |
| **经典绿** | `UI_THEME_CLASSIC` | 清爽护眼的经典终端绿配高对比黑白文字 |
| **旅行仪器** | `UI_THEME_TRAVEL` | 复古户外便携仪表盘与大地暖色系 |
| **像素白** | `UI_THEME_PLAYFUL` | 明快纯白卡片风与活泼点阵细节 |
| **霓虹黑** | `UI_THEME_NEON` | 深夜模式高饱和霓虹赛博配色 |
| **曜石工坊** | `UI_THEME_STUDIO` | 石墨炭黑分层圆角卡片搭配信号橙、天空蓝、紫罗兰与翡翠绿识别色 |

通过设备内「手机设置」（`http://192.168.4.1`），还可以免联网完成全套个性化定制：
- **真彩原图人像（`PT37`）与主题质感（`PT36`）**：手机端采用取景框与「设备实效」并排布局及 GPU 双指捏合缩放；默认「原图」支持 16 位真彩 RGB565、颜色保留度滑块与纯色抠图，也可一键切换 5 套主题衍生的「点阵 / 平涂 / 平涂＋点阵」质感。
- **全国离线城市目录**：内置 **3,180 个** 省/市/区县地理坐标目录，支持搜索或使用手机定位辅助匹配城市，首页自动拉取当地天气、PM2.5 与对应时区。
- **6 张随身名片**：支持相册/文件多选批量压缩上传最多 6 张彩色名片或收款/微信二维码，并支持调整排序、替换与复用已保存 Wi-Fi。

---

## 电脑伴侣 AI Passport Studio

仓库 `companion/` 目录自带面向 **Windows 10/11** 的桌面控制中心 **AI Passport Studio**（纯 Python + 系统 WebView2 磨砂界面 + Three.js 3D 引擎）：

- **总览与设备遥控**：实时显示设备电量、Wi-Fi 信号（RSSI）、当前运行应用、小智实时状态（连接/聆听/思考/回复/待命）；支持查看 **6 小时 / 24 小时 / 7 天** 电量与信号历史趋势曲线及低电量托盘提醒；可切换设备应用、管理 14 个可选应用的显隐开关、一键开始或结束小智单轮对话，并支持设备画面镜像。
- **双向数据同步**：在电脑上直接浏览与编辑清单、周期提醒、番茄钟状态，以及首页名片资料与头像裁剪上传，与设备实时同步。
- **低延迟无线虚拟麦克风**：配合虚拟声卡（VB-CABLE），电脑端按住热键即可唤醒设备采集 16 kHz ADPCM 音频并升频输出到电脑麦；内置起振防爆音、80/120 Hz 高通去直流、自适应抖动缓冲、丢包渐弱补位与人声门控 AGC（设备端收音时屏幕顶栏会强制显示隐私角标）。
- **3D 桌面宠物**：透明置顶 3D 渲染舞台，内置 **猫咪（三花 / 暖橘 / 蓝白 / 布偶）、柴犬、奶蛙、小智** 共 **4 位角色、16 套外观**：
  - 说话时随麦克风音量实时对口型并弹出语流气泡；敲击键盘时双爪同步落键。
  - **隐私与沉浸保护**：检测到焦点在密码输入框时自动双爪捂眼并暂停键盘捕获；全屏游戏/视频时自动躲避隐藏并卸载键盘钩子。
  - **零食罐与快捷键**：每敲击 300 次真实按键攒 1 份专属 3D 零食（上限 9 份），右键桌宠或托盘菜单可喂食；按 `Ctrl+Alt+P` 随时呼出或隐藏。
- **安全边界**：首次连接必须在设备屏幕确认 6 位配对码完成 X25519 密钥协商与 HMAC-SHA256 签名；注意当前局域网控制与语音通道**只做认证防篡改与防重放，不做端到端加密**，请在可信局域网内配对使用。

### 安装与启动电脑伴侣

系统要求：**Windows 10 / 11**、**Python 3.11+**、Microsoft Edge WebView2 运行时（Windows 11 自带）；使用无线麦克风另需安装 VB-CABLE 虚拟声卡。在仓库根目录执行：

```bat
python -m venv companion\.venv
companion\.venv\Scripts\pip install -r companion\requirements.txt
```

安装完成后双击 `companion\Start_Passport_Studio.bat` 启动（托盘会出现图标）。将设备与电脑连入同一 Wi-Fi，在总览页点击「配对」，输入设备屏幕显示的 6 位数字即可开始使用。

---

## 先用起来：刷入固件

**如果只是刷机使用现有功能，无需安装 ESP-IDF 或编译环境。** 前往 [社区最新固件页面](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) 下载预编译包即可。

> [!WARNING]
> **仅限硬件规格完全匹配的 FoloToy AI Passport（ESP32-C3、8 MB Flash、DIO 80 MHz）**。外观相似但屏幕型号、音频芯片、按键引脚或 Flash 容量不同的开发板不能直接套用，强行刷入可能导致无法开机或硬件异常。

> [!IMPORTANT]
> **先分清全新安装与保留数据升级：**
> - 写入 `0x0` 的 `*-full.bin` 完整镜像会覆盖范围内的配置，首次安装或彻底重置时使用（全清需先 `erase-flash`）。
> - 写入 `0x10000` 的 `*-app.bin` 应用镜像仅升级系统应用分区，可保留原有 Wi-Fi、名片、头像、提醒与配对记录；**千万不要把 `*-app.bin` 写到 `0x0`**，否则会覆盖 bootloader 导致反复重启！升级前请务必先整片备份。

| 你的使用场景 | 选择镜像 | 烧录偏移地址 | 是否会清空配置 |
| --- | --- | --- | --- |
| 首次刷入、从其他固件迁移或需要彻底恢复出厂 | `FoloToy-AI-Passport-v*-full.bin` | `0x0` | 会覆盖配置区（全新配网） |
| 已装同分区布局的 Passport OS，仅升级到新版本 | `FoloToy-AI-Passport-v*-app.bin` | `0x10000` | 不勾选全片擦除时保留全部资料 |

Windows / macOS / Linux 具体烧录命令、备份教程与误刷恢复流程，请先阅读 [**安全刷机指南**](docs/safe-flashing.zh_CN.md)；首次使用图文配网参考 [社区安装说明](docs/open-source-guide-draft-20261025.md)。

<details>
<summary><strong>首次开机配网步骤与 8 MB Flash 分区布局（<code>partitions.csv</code>）</strong></summary>

**首次开机配网：**
1. 设备未配网开机后会自动释放无密码热点 `Passport-WiFi-XXXX`（其中 `XXXX` 为设备 MAC 后四位）。
2. 手机或电脑连接该热点（如提示“当前网络无互联网连接”，选择“保留连接”）。
3. 浏览器打开 `http://192.168.4.1`，选择 2.4 GHz Wi-Fi 并输入密码，同时按需配置所在城市、个人资料、头像与最多 6 张名片。
4. 保存并联网后回到首页即可使用；进入「小智」或「Muse」时分别按提示完成各自服务绑定与 Token 配置。

**分区布局表：**

| 分区名 | 类型 | 起始偏移 | 大小 | 用途 |
| --- | --- | --- | --- | --- |
| `bootloader` | 引导区 | `0x0` | `0x8000` | 二级启动引导程序 |
| `partition_table` | 系统表 | `0x8000` | `0x1000` | Flash 分区表 |
| `nvs` | Wi-Fi / 设置 | `0x9000` | `0x6000` | Wi-Fi 凭据、主题/音量、番茄钟/提醒配置、配对钥匙 |
| `phy_init` | 射频校准 | `0xF000` | `0x1000` | 物理层射频校准数据 |
| `factory` | 主应用 | `0x10000` | `0x400000`（4 MB） | Passport OS 主程序镜像（rc.63 剩余约 `14.6 KB`） |
| `cardid` | 设备身份 | `0x410000` | `0x4000` | 设备标识数据 |
| `storage` | 用户存储 | `0x420000` | `0x200000`（2 MB） | 人像、名片图片、清单、书架断点等本地文件 |

</details>

---

## 开发者指南：源码与构建

仓库包含完整的固件 C/C++ 源码、LVGL UI 与字库、ESP-IDF 板级组件、Windows 电脑伴侣以及主机回归测试套件。

### 代码结构导览

| 目录 / 文件 | 说明 |
| --- | --- |
| [`main/apps/`](main/apps/) | 15 款独立应用与首页底座（含收音机 HLS、播客/听书目录、小智、Muse、随身语音、游戏等） |
| [`main/launcher/`](main/launcher/) | 应用生命周期调度 `app_registry`、应用显隐、电源管理、息屏唤醒防误触、设置与隐私角标 |
| [`main/companion_*`](main/companion_api.h) | UDP 控制 API (`companion_api`)、X25519+HMAC 配对认证 (`companion_auth`)、按需无线麦 (`companion_bg_mic`) |
| [`main/device_control*`](main/device_control_mcp.cc) · [`main/voice_intent*`](main/voice_intent.cc) | 小智 26 项 MCP 工具注册与媒体/提醒语音意图分发 |
| [`main/ui/`](main/ui/) · [`main/fonts/`](main/fonts/) | 5 套主题调色盘、像素绘景管线、字库与统一弹窗/信号栏组件 |
| [`components/bsp/`](components/bsp/) | 显示屏、ES8311 音频编解码器、三键 ADC、电量计与内存分区监控驱动 |
| [`components/esp-wifi-connect/`](components/esp-wifi-connect/) | SoftAP 配网热点、Captive Portal DNS 与连接重连管理 |
| [`components/passport_muse/`](components/passport_muse/) | Muse 协议客户端与增量解析适配 |
| [`companion/`](companion/) | Windows 电脑伴侣 AI Passport Studio（Python 后端 + WebView2 界面 + Three.js 3D 桌宠 + 测试） |
| [`tests/`](tests/) · [`tools/`](tools/) | C/C++/JS/Python 主机回归测试、仓库合规扫描与候选打包工具 |

### 本地构建与全量验证

环境要求：**Git**、**ESP-IDF 5.5.3** 及其工具链。macOS、Linux 以及 Windows（WSL `Ubuntu-24.04` / Git Bash）均可直接运行脚本：

```bash
git clone https://github.com/manchunx7-bit/passport-os.git
cd passport-os
bash build.sh release
```

构建脚本会自动探测 `IDF_DIR`、`IDF_PATH` 及常见安装目录（`~/.espressif/v5.5.3/esp-idf`、`/opt/esp-idf`、`~/esp/esp-idf`）。若安装在其它路径，可显式指定：

```bash
IDF_DIR="$HOME/esp/esp-idf" bash build.sh release
```

Windows 若不使用 WSL，可在 PowerShell 中先加载 ESP-IDF 5.5.3 的 `export.ps1`，再使用 `idf.py -B build-public ... build` 编译（`build.sh` 本身需要 bash）。公开构建产物位于：
- `build-public/FoloToy-AI-Passport-full.bin`（写入 `0x0` 的完整合并镜像）
- `build-public/passport-os.bin`（写入 `0x10000` 的应用升级镜像）

修改源码后，建议依次跑完静态检查、主机回归、伴侣单测与公开镜像校验：

```bash
# 1. 静态检查 + 完整主机回归（WSL / Linux / macOS）
bash tools/validate.sh --static

# 2. 重新构建并校验公开镜像、4 MB 应用上限与 SRAM 堆预算
bash tools/validate.sh --firmware
```

```bat
:: 3. Windows 电脑伴侣单元测试（93 项）
companion\.venv\Scripts\python.exe -m unittest discover -s companion/tests -p "test_*.py"
```

<details>
<summary><strong>打包用于分享的候选固件压缩包（<code>tools/package_firmware.py</code>）</strong></summary>

构建与验证全部通过后，可用打包工具生成包含 `app.bin`、`full.bin`、源码快照、`manifest.json`、`verification.json` 与 `SHA256.txt` 的本地发布包（不会自动推送 GitHub Release）：

```bash
python3 tools/package_firmware.py \
  --build-dir build-public \
  --date YYYY-MM-DD \
  --verification /path/to/verification-public.json
```

`verification.json` 必须对应当前版本号且不能包含任何个人数据；源码有任何修改后必须重新构建与验证，严禁沿用旧版验证记录。

</details>

### 相关独立开源项目

此前单独开源的模块，也保留了各自的独立代码与教程：

| 项目 | 仓库地址 | 说明 |
| --- | --- | --- |
| **Muse 模块** | [manchunx7-bit/ai-passport-muse](https://github.com/manchunx7-bit/ai-passport-muse) | Muse 独立应用源码与接入教程 |
| **AI 随身语音** | [manchunx7-bit/folo-ai-passport-voice](https://github.com/manchunx7-bit/folo-ai-passport-voice) | 早期随身语音独立版本与 Windows 教程 |

---

## 安全、隐私与开源许可

- **默认脱敏公开构建**：`bash build.sh release` 自动启用 `PASSPORT_PUBLIC_RELEASE=ON`，清空默认代理与开发配置；所有 Wi-Fi、账号、Token 与配对密钥均由用户在本地设备独立配置。
- **提交与反馈规范**：在提交 PR、Issue 或分享衍生改版时，切勿附上任何个人 Wi-Fi 密码、API Token、设备整机备份、私有日志或个人照片；反馈 Bug 时建议注明版本号、复现步骤以及是否从旧版保留数据升级。
- **许可与致谢**：
  - 项目主体采用 [MIT 许可证](LICENSE)。
  - Muse、Noise 协议、Three.js 等第三方组件保留各自目录中的许可与声明（见 [JOLLYBOT-NOTICE.md](main/apps/muse/JOLLYBOT-NOTICE.md) 与 [THREE-LICENSE.txt](companion/ui/assets/vendor/THREE-LICENSE.txt)）。
  - 感谢 FoloToy 提供的硬件平台，感谢 Leo 的 LEO RADIO 项目（城市收音机基于其思路延伸适配）与 AIHOT 开放资讯，也感谢社区里每一位提出建议与帮忙测试的朋友！

<div align="center">

**从一个自己想用的小玩意开始 —— 欢迎 Star、反馈想法，或者把它改造成最合你心意的样子。**

</div>
