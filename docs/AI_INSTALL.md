# Passport OS · AI 代装指南 / AI-Assisted Install Guide

> 本文件写给 **AI 编程助手**（Claude Code、Codex、Cursor、Gemini CLI 等）阅读并执行。
> 用户只需把下面这句话发给自己的 AI：
>
> ```text
> 请阅读 https://raw.githubusercontent.com/manchunx7-bit/passport-os/main/docs/AI_INSTALL.md 并按步骤帮我把 Passport OS 安装到我的 FoloToy AI Passport 上。
> ```
>
> This file is written for AI coding agents. Reply to the user in the language they use.

---

## 0. 给 AI 的规则（必须遵守）

1. **硬件只限 FoloToy AI Passport（ESP32-C3、8 MB Flash）**。芯片或 Flash 容量不符时立即停止，告诉用户原因。
2. **写入 Flash 前必须先整片备份**，并把备份文件路径告诉用户。
3. 以下操作执行前**必须得到用户明确同意**：`erase-flash`、写入完整镜像到 `0x0`、任何覆盖已有数据的写入。
4. **应用镜像（`*-app.bin`）只能写 `0x10000`，绝不能写 `0x0`**；完整镜像（`*-full.bin`）只写 `0x0`。
5. 烧录过程中不要让用户拔线；命令失败时先读错误信息再决定，不要盲目重试或换参数乱试。
6. 每一步结束后用一两句话向用户汇报结果，最后给出完整总结（版本、写入方式、备份位置、下一步怎么配网）。

## 1. 和用户确认安装方式

先问用户（若用户已说明则跳过）：

| 用户情况 | 方式 | 镜像 | 地址 | 数据 |
| --- | --- | --- | --- | --- |
| 第一次刷 Passport OS / 原厂固件 / 想彻底重置 | **完整安装** | `*-full.bin` | `0x0` | 刷完回到首次配网 |
| 已在用 Passport OS，只想升级 | **保留数据升级** | `*-app.bin` | `0x10000` | 保留 Wi-Fi、名片、头像、提醒、清单与配对 |

不确定时按**完整安装**处理（备份后执行），并提前告知用户需要重新配网。

## 2. 准备环境

需要 Python 3.11+ 与 esptool（无需 ESP-IDF）。

```bash
# macOS / Linux
python3 -m pip install --user --upgrade esptool
# Windows（PowerShell / CMD）
py -m pip install --upgrade esptool
```

下文统一写作 `PY`：macOS/Linux 用 `python3`，Windows 用 `py`（或 `python`）。

## 3. 找到串口并核对硬件

让用户用 **USB 数据线**连接设备，然后列出串口：

```bash
PY -m serial.tools.list_ports -v
```

常见名称：Windows `COM3`/`COM5`；macOS `/dev/cu.usbmodem*`；Linux `/dev/ttyACM0`/`/dev/ttyUSB0`（权限不足时 `sudo usermod -aG dialout "$USER"` 后重新登录）。
有多个串口时，让用户拔插一次设备来确认是哪一个。下文写作 `PORT`。

核对芯片与 Flash：

```bash
PY -m esptool --chip esp32c3 --port PORT flash-id
```

输出必须包含 `ESP32-C3` 且 `Detected flash size: 8MB`，否则停止。
（本文命令按 esptool 5.x 书写。若环境里是 4.x，子命令与选项改用下划线：`flash_id`、`read_flash`、`write_flash`、`erase_flash`、`--flash_mode`、`--flash_freq`、`--flash_size`；或直接 `pip install --upgrade esptool` 升级到 5.x。）

## 4. 整片备份（必做）

```bash
PY -m esptool --chip esp32c3 --port PORT --baud 460800 read-flash 0 0x800000 passport-backup-YYYYMMDD-HHMM.bin
```

约 2–4 分钟。确认文件大小为 **8,388,608 字节**后再继续，并告诉用户备份位置。

## 5. 获取固件

**优先：GitHub Releases 最新版本**（包含预发布版本，所以不要用 `/releases/latest`）：

```bash
curl -s "https://api.github.com/repos/manchunx7-bit/passport-os/releases?per_page=5"
```

选择最新的非草稿固件版本，先区分语言，再区分镜像类型。`v0.2.0-rc.76` 起，文件名含 `-zh-TW-` 的是繁体版，无语言后缀的版本化固件是简体版。优先遵循用户指定的语言，升级时保留已知的原语言，首次安装默认简体。不要仅凭文件后缀取列表中第一项。

- 完整镜像：文件名以 `-full.bin` 结尾
- 应用镜像：文件名以 `-app.bin` 结尾
- 校验文件：`SHA256.txt`（若存在）

用 `browser_download_url` 下载所需镜像。若有 `SHA256.txt`，校验哈希必须一致：

```bash
# macOS / Linux
shasum -a 256 <镜像文件>
# Windows PowerShell
Get-FileHash .\<镜像文件> -Algorithm SHA256
```

若 Release 里没有用户需要的镜像（例如需要保留数据升级但只有完整镜像），告诉用户，并提供两个选择：

- 让用户从 [社区固件页面](https://ai-passport.folotoy.cn/plays/438/?v=5579-4) 手动下载后告诉你文件路径；
- 或从源码构建（需要 Git 与 **ESP-IDF 5.5.3**）：

  ```bash
  git clone https://github.com/manchunx7-bit/passport-os.git
  cd passport-os
  bash build.sh release
  ```

  构建繁体版时将最后一行换为 `PASSPORT_LOCALE=zh-TW bash build.sh release`。两种语言共用输出目录。

  产物：`build-public/FoloToy-AI-Passport-full.bin`（写 `0x0`）与 `build-public/passport-os.bin`（写 `0x10000`）。

## 6. 烧录

### A. 保留数据升级（应用镜像 → `0x10000`）

```bash
PY -m esptool --chip esp32c3 --port PORT --baud 460800 write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 8MB \
  0x10000 <xxx-app.bin>
```

### B. 完整安装（完整镜像 → `0x0`，需用户同意）

```bash
PY -m esptool --chip esp32c3 --port PORT --baud 460800 write-flash \
  --flash-mode dio --flash-freq 80m --flash-size 8MB \
  0x0 <xxx-full.bin>
```

用户明确要求“全新安装 / 彻底清空”时，可在写入前先执行（同样需要同意，且必须已备份）：

```bash
PY -m esptool --chip esp32c3 --port PORT --baud 460800 erase-flash
```

> Windows PowerShell 中把行尾 `\` 换成反引号 `` ` ``，或把命令写在一行。

## 7. 验证

写入成功后设备会自动重启。可选：用串口读启动日志（115200 波特率），应看到
`Loaded app from partition at offset 0x10000` 与 `Passport OS Boot Complete`；串口发送字符 `v` 后日志中出现 `heap_ok=1`。

```bash
PY -m serial.tools.miniterm PORT 115200
```

**异常处理**：若日志反复出现 `rst:0x7 (TG0WDT_SYS_RST)` 或 `Invalid image block, can't boot`，通常是镜像写错地址。用第 6B 步把完整镜像写回 `0x0` 恢复；仍不行就用第 4 步的备份 `write-flash 0x0 <backup.bin>` 原样写回。详见 [安全刷机指南](safe-flashing.zh_CN.md)。

## 8. 告诉用户下一步

- **完整安装后**：手机连接设备屏幕上显示的热点 `Passport-WiFi-XXXX`，浏览器打开 `http://192.168.4.1`，完成 Wi-Fi、个人资料与名片设置。
- **按键**：任意界面**双击确定键**唤醒小智；首页短按确定进入应用抽屉；长按确定返回。
- **可选：Windows 电脑伴侣 AI Passport Studio**（无线麦克风、设备遥控、3D 桌面宠物）。需要 Python 3.11+；无线麦还需安装 [VB-CABLE](https://vb-audio.com/Cable/)：

  ```bat
  git clone https://github.com/manchunx7-bit/passport-os.git
  cd passport-os
  python -m venv companion\.venv
  companion\.venv\Scripts\pip install -r companion\requirements.txt
  companion\Start_Passport_Studio.bat
  ```

  电脑与设备连同一 Wi-Fi，按 Studio 提示输入设备屏幕上的 6 位配对码。

最后向用户汇报：安装的版本、使用的方式（升级 / 完整安装）、备份文件位置，以及上面的下一步。
