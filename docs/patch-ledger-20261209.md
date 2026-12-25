# 改动台账（2026-12-08 ~ 12-09）

> 用途：上游代码更新后，用这份台账逐项核对改动是否仍在；被覆盖的照"锚点"重新打。
> 固件基线：`0x3fe000`，app 分区剩余 8,192 字节。

## 一、一键核对

在 `passport-os/` 下执行，每项应返回非 0：

```bash
grep -c "clock_epoch"              main/apps/voice/nvs_settings.c        # 时间持久化
grep -c "s_restored"               main/apps/voice/time_sync.c           # 续时
grep -c "bsp_display_get_backlight" components/bsp/src/bsp_display.c     # 亮度读取
grep -c "s_brightness_before_blank" main/launcher/app_registry.cc        # 亮度还原
grep -c "need_samples"             main/main.cc                          # 按键分档
grep -c "kHistoryTurns"            main/apps/xiaozhi/xiaozhi_ui.cc       # 对话回顾
grep -c "s_pending_commit"         main/apps/xiaozhi/app_xiaozhi.cc      # 提交时机
grep -c "CAMS估算"                 main/apps/home/app_home.cc            # 详情页
grep -c "kBandRows = 20"           main/companion_api.cc                 # 抓帧
grep -c "handle_list_create"       main/companion_api.cc                 # 清单 op
grep -c "会一起删除"                companion/ui/index.html               # 清单面板
grep -c "capture_incomplete"       companion/device_client.py            # 抓帧完整性
```

---

## 二、时间与电源（固件）

### 1. `main/apps/voice/nvs_settings.h` / `.c`

**锚点**：文件顶部的 `K_TZ_MIN` 常量之后。

```c
static const char *K_CLOCK_EPOCH = "clock_epoch";
```

新增两个函数（放在 `nvs_settings_factory_reset` 之前）：

```c
esp_err_t nvs_settings_get_clock_epoch(int64_t *epoch_sec);  // 范围 1700000000..4102444800，否则 NOT_FOUND
esp_err_t nvs_settings_set_clock_epoch(int64_t epoch_sec);
```

**目的**：设备无 RTC 电池，断电重启后靠它续时。

### 2. `main/apps/voice/time_sync.h` / `.c`

**锚点**：`s_tz_min` 声明附近。

```c
static bool s_restored = false;   // init 被 voice/home 两处调用，续时只做一次
static int64_t s_last_save = 0;
```

改动三处：

| 位置 | 改动 |
|---|---|
| 新增 `apply_epoch(int64_t)` | `settimeofday` + 写 NVS + 记 `s_last_save` |
| `time_sync_init()` | 读 NVS，`apply_epoch(saved + esp_timer_get_time()/1e6)`，用 `s_restored` 防重复 |
| 新增 `time_sync_periodic_save()` | 120 秒节流写 `time(NULL)`，由首页 tick 调用 |

**坑**：`time_sync_init` 在 `app_voice.cc` 和 `app_home.cc` 都会调，没有 `s_restored` 会重复累加开机时长、时间跳变。

### 3. `main/apps/home/app_home.cc`

**锚点**：主循环里 `if (connected && !clock_on) home_clock_start();` 那段之后。

```c
time_sync_periodic_save();
```

### 4. `components/bsp/include/bsp_display.h` / `src/bsp_display.c`

```c
uint8_t bsp_display_get_backlight(void);   // 返回 s_requested_brightness
```

### 5. `main/launcher/app_registry.cc`

**锚点**：`s_screen_timeout_seconds{60}` 之后。

```c
std::atomic<uint8_t> s_brightness_before_blank{100};
```

**锚点**：`app_registry_tick()` 的自动息屏分支、`app_registry_blank_now()`。

```c
s_brightness_before_blank.store(bsp_display_get_backlight(), ...);   // 熄屏前存
bsp_display_backlight(0);
```

**锚点**：按键唤醒分支、`app_registry_wake_for_notice()`。

```c
const uint8_t restore_pct = s_brightness_before_blank.load(...);
bsp_display_backlight(restore_pct ? restore_pct : 100);   // 原来是固定 100
```

**目的**：`bsp_display_backlight()` 会写 `s_requested_brightness`，熄屏清零、唤醒写死 100 会丢掉 app 的临时亮度（如收音机亮度菜单）。

### 6. `main/main.cc`

**锚点**：按键任务 `while (true)` 循环里，`if (current == candidate)` 之前。

```c
const bool screen_on = app_registry_screen_is_on();
const uint8_t need_samples = screen_on ? 3 : 2;
```

**锚点**：循环末尾的 `vTaskDelay`（原注释是 "Keep short taps detectable..."）。

```c
const bool idle_blank = !screen_on && current < 0 && stable < 0;
vTaskDelay(pdMS_TO_TICKS(idle_blank ? 50 : 20));
```

**坑**：不要把熄屏也统一降到 50ms 采样——50ms × 3 样本 = 150ms 会吞掉 80-100ms 的唤醒短按（原注释已记录该结论）。

---

## 三、小智对话回顾（固件）

### 7. `main/apps/xiaozhi/xiaozhi_ui.h` / `.c`

**头文件新增**：

```c
void ui_commit_turn(void);
void ui_append_turn_ai(const std::string &text);
bool ui_history_toggle(void);
bool ui_history_active(void);
void ui_history_move(int delta);
```

**实现锚点**：`s_ai_reply_buffer` 附近

```c
constexpr int kHistoryTurns = 5;
constexpr size_t kHistoryTextBytes = 360;
struct HistoryTurn { std::string user, ai; };
HistoryTurn s_history[kHistoryTurns];
int s_history_count = 0, s_history_head = 0, s_history_view = -1;  // view=-1 表示实时
std::string s_live_user, s_live_ai;   // 翻看期间的影子内容
std::string s_turn_ai;                // 本轮完整回复累计
```

**关键函数**：

| 函数 | 要点 |
|---|---|
| `apply_history_locked()` | 用历史条目覆盖 `s_user_text`/`s_ai_reply_buffer`，让 `conversation_layout()` 自动跟随；**必须 `lv_obj_remove_flag(s_ai_text_label, LV_OBJ_FLAG_HIDDEN)`**，否则只看到"你说" |
| `ui_commit_turn()` | 剥掉 `"你说: "` 前缀再存；优先用 `s_turn_ai`；**末尾无条件清空 `s_turn_ai`** |
| `ui_history_toggle()` | 进入时存影子，退出时还原 |
| `ui_set_*_text()` | 开头判断 `s_history_view >= 0` → 只写影子，不改屏幕 |

**三个坑**（都已踩过）：

1. `s_user_text` 存的是带前缀的 `"你说: XXX"`，commit 不剥会变成"你说: 你说: …"
2. `ui_clear_text()` 会隐藏 `s_ai_text_label`，历史渲染只改文字不解除隐藏 → 只能看到"你说"
3. `s_turn_ai` 不能只在 `ui_set_user_text` 清空——服务端主动说话（告别语）没有 `stt` 报文，会跨轮累积

**引导提示**：`ui_init()` 里创建 footer 之后

```c
ui_pixel_label_set_text(s_hint_label, "长按上键翻看记录");
s_tip_timer = lv_timer_create(..., 8000, nullptr);   // 8 秒后回 s_default_hint
```

`ui_set_state()` 与 `ui_set_volume()` 都要加保护：

```c
if (s_history_view < 0 && s_tip_timer == nullptr) { ... }   // set_state
if (s_tip_timer != nullptr) return;                          // set_volume，否则启动同步音量会冲掉提示
```

### 8. `main/apps/xiaozhi/app_xiaozhi.cc`

**锚点**：控制任务私有状态区

```c
bool s_pending_commit = false;
```

**锚点**：`on_state_changed()` 里 `old == State::Speaking && st != State::Speaking`

```c
s_pending_commit = true;   // 不能直接 commit：tts.stop 是同步回调，正文还在事件队列里
```

**锚点**：控制循环，`while (xQueueReceive(s_proto_q, ...))` 之后

```c
if (s_pending_commit) { s_pending_commit = false; xiaozhi::ui_commit_turn(); }
```

**锚点**：`EvType::AiSentence` 分支

```c
xiaozhi::ui_set_ai_text(ev.text);       // 屏幕：逐句替换
xiaozhi::ui_append_turn_ai(ev.text);    // 历史：累计整轮
```

**锚点**：`xiaozhi_app_on_key()`，在 `if (event != BTN_EVT_CLICK) return;` **之前**

```c
if (event == BTN_EVT_LONG && btn == BSP_BTN_UP) { xiaozhi::ui_history_toggle(); return; }
if (xiaozhi::ui_history_active()) { /* 上=更早 下=更新 确定=退出 */ return; }
```

**坑**：`tts.sentence_start` 走 `Publish`（异步队列），`tts.stop` 走 `SetState`（同步回调）。任何"状态结束时读事件数据"的逻辑都必须放在队列消费之后，否则拿到空值。

---

## 四、首页详情页（固件）

### 9. `main/apps/home/app_home.cc`

**改动**：详情页从 5 页减到 4 页。

| 锚点 | 改动 |
|---|---|
| `s_detail_mode == 3` | 文案 `"PM2.5 %u.%u ug/m3"` → `"PM2.5 %u.%u · CAMS估算"`，字体 `lv_font_montserrat_14` → `buddy_font_16` |
| `s_detail_mode == 4` 分支 | **整个删除**（原 `"Open-Meteo/CAMS 估算"`） |
| DOWN 键处理 | `(s_detail_mode + 1) % 5` → `% 4`，并加立即刷新 |

```c
s_detail_mode = static_cast<uint8_t>((s_detail_mode + 1) % 4);
if (bsp_lvgl_lock(200)) { update_footer_label(); bsp_lvgl_unlock(); }   // 否则要等下一秒 tick
```

---

## 五、清单与提醒（固件 + Studio）

### 10. `main/companion_api.cc`

新增 `handle_list_create()` / `handle_list_delete()`，op 分发加 `list_create` / `list_delete`。

删除时先 `lists::read()` 取 `revision` 再 `lists::modify(id, revision, Action::Delete)`，防"读完又被改"。

### 11. `main/apps/lists/app_lists.cc`

- 确定键 = 直接勾选（不再进详情层）
- 长按下键 = 删除确认（选中项变红），确认态确定=删、上=取消
- 完成态改用 `lv_obj_set_style_text_decor(label, LV_TEXT_DECOR_STRIKETHROUGH/NONE, 0)`
- 底部提示改「确定=勾选 · 下键长按删除」

### 12. `main/apps/reminders/app_reminders.cc`

`key()` 从"单击下键进删除模式"改为"**长按**下键进删除确认"，与清单一致。

### 13. `main/apps/radio/radio_ui.cc`

portal 页底部提示改为「长按下键返回」。

### 14. 字体：`main/fonts/`

| 文件 | 说明 |
|---|---|
| `buddy_16_chat_symbols.txt` | 1187 字符单行；含粤语字 睇嘅咗啲冇喺嘢佢哋咁噉嘔揾揞 |
| `buddy_font_16.c` | 用 `gen_buddy_font_local.sh` 重新生成（6863 字符，约 2.8 MB） |
| `gen_buddy_font_local.sh` | **新增**，相对路径版（原 `gen_buddy_font.sh` 写死 WSL 路径不可用） |

`xiaozhi_ui.cc` 的 `sanitize_font()` 用 `lv_font_get_glyph_dsc(..., &dsc, cp, 0)` 检查 `is_placeholder`，缺字替换 `?`。

### 15. Studio：`companion/ui/index.html`

清单面板顺序重排为：**选清单 → 当前清单标题+删除 → 加入事项 → 列表**。另有三处：

- 无清单时隐藏 `#listForm`，显示「还没有清单，点「+ 新建」创建第一份」
- `#listInput` 的 placeholder 跟随当前清单：`添加到「X」…`
- 删除确认带项数：`确认删除「X」？清单内 N 项也会一起删除`

### 16. Studio：`companion/device_client.py`

- `_active_list_id` + `select_list(lid)`，轮询 `lists_get` 时带 `list_id`
- `capture_wifi_screen` 默认 timeout `2.8` → `5.0`
- 完整性判断：`rx_packets < expected * 0.6` 直接判失败（否则旧帧补齐会冒充成功）

### 17. Studio：`companion/studio_app.py`

- `/api/tasks/list` 支持 `create` / `delete`；新增 `/api/lists/select`
- `--browser` 模式新增 pystray 托盘（左键打开窗口、右键静音/退出），启动失败降级为命令行退出

---

## 六、抓帧（固件）

### 18. `main/companion_api.cc`

**锚点**：`handle_screen_capture()` 的常量区

```c
constexpr int32_t kBandRows = 20;   // 原 8：拿锁次数 40→16
```

**锚点**：`for (y...)` 循环之前——把 `bsp_lvgl_lock` 提到循环外，整帧持一次锁；循环结束后 `bsp_lvgl_unlock()`。锁超时返回 `"lvgl_busy"`。

**目的**：小智界面有 50ms 周期人脸动画，逐条带抢锁 16 次必有失败，导致只发出零星包。

---

## 七、已知限制（不建议再花时间）

**小智界面无法截图**。实测 `lv_screen_active()` 在切换后与 dump 时是同一指针（小智的 screen），但 `render_band` 的 `lv_obj_redraw(layer, scr)` 输出的是上一屏像素。推测与自定义 draw 回调（人脸动画）有关。设备实际显示正常，仅影响 Studio 镜像。

若将来要修：方向是 `lv_snapshot_take_to_draw_buf`，但整屏需约 150KB 连续 RAM（小智运行时只剩 46KB），必须分块。

---

## 八、空间占用提示

app 分区剩 8,192 字节。再增功能的回收优先级：

1. **字体子集**（最有效）：`buddy_16_chat_symbols.txt` 里低频字可剔除，约 70 字节/字
2. 未使用的 LVGL 组件、字体
3. 诊断日志字符串
