#include "apps/xiaozhi/app_xiaozhi.h"
#include "apps/xiaozhi/xiaozhi_protocol.h"
#include "apps/xiaozhi/xiaozhi_audio.h"
#include "apps/xiaozhi/xiaozhi_ui.h"
#include "apps/xiaozhi/xiaozhi_ota.h"
#include "apps/xiaozhi/xiaozhi_store.h"
#include "wifi_manager.h"
#include "bsp_audio.h"
#include "launcher/settings.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <atomic>
#include <freertos/semphr.h>
#include <cstring>
#include <string>
#include "app_locale.h"

static const char *TAG = "app_xiaozhi";

// ---------------------------------------------------------------------------
// 架构：单所有者控制任务（xzg_ctl）
//
// 修复前的真实故障：多个任务同时操作同一份音频状态，且全程无锁 ——
//   * websocket 任务：收到云端音频 → StartPlayback()/PlayAudioFrame()
//   * 输入任务：按键 → StopPlayback()/StartRecording()
// 「AI 正在说话时按 OK 打断」会让两者并发：输入任务 free 掉 playback_buf_、
// 关掉 opus_dec_handle_ 的同时，websocket 任务正在用它们解码 → use-after-free
// → panic → 重启。已在真机复现（日志停在 "Opus decoder closed" 紧接
// "Starting audio playback" 之后，设备随即重启）。
//
// 修复后的职责划分：
//   * 只有控制任务能调用 Protocol::Start/Stop/Trigger*、AudioService 的
//     Start*/Stop*、以及所有 ui_*。
//   * websocket 回调只写事件队列 + 把 Opus 塞进环形缓冲，立即返回。
//   * 按键回调只投命令，立即返回。
//   * Protocol 实例是"永不析构"的函数内静态对象，从根上消除回调访问已销毁对象。
// ---------------------------------------------------------------------------

namespace {

using xiaozhi::EvType;
using xiaozhi::Event;
using xiaozhi::OtaResult;
using xiaozhi::State;

constexpr int kProtoQueueDepth = 8;  // text only; critical transitions use mailbox
constexpr int kCmdQueueDepth = 8;
// 控制任务只做状态机 / UI / 小报文发送（ssl_write 约 2-3KB 栈）。
// 真正吃栈的两件事已经拆走：OTA 的 mbedTLS 握手 → xzg_ota 临时任务；
// Opus 编解码 → xzg_audio 常驻共用任务（24KB，见 xiaozhi_audio.cc 的说明）。
// MCP tool calls run here (JSON, NVS, device control). 2026-11-07 device probe:
// 1364 B left of 6144 after an in-session music search; heap-allocated per session.
constexpr size_t kControlTaskStack = 7168;
constexpr uint32_t kLoopTickMs = 20;

// 定时器（毫秒）
constexpr int64_t kConnectTimeoutMs = 12000;    // 发起连接后等 hello 的上限
constexpr int64_t kThinkingTimeoutMs = 50000;   // 弱网留出响应时间，仍防止永久卡死
constexpr int64_t kListeningTimeoutMs = 30000;
constexpr int64_t kSpeakingStallTimeoutMs = 30000; // no audio/PCM progress, not reply duration
constexpr int64_t kReconnectDelayMs = 6000;     // 断线重连退避
constexpr int64_t kActivationRepollMs = 30000;  // 等待用户绑定期重新查询的间隔
constexpr int64_t kWifiRetryMs = 1000;
constexpr int64_t kOtaRefreshMs = 10 * 60 * 1000;  // 连接参数缓存有效期（10 分钟）
constexpr int kOtaRetryAfterFailures = 3;          // 连续失败几次后重新拉配置

enum class Cmd : uint8_t {
    Connect = 0,
    StartListen,
    StopListen,
    Abort,
    VolUp,
    VolDown,
    ToggleListen,
    Stop,
};

QueueHandle_t s_proto_q = nullptr;
QueueHandle_t s_cmd_q = nullptr;
StaticQueue_t s_proto_queue_storage{}, s_cmd_queue_storage{};
uint8_t s_proto_items[kProtoQueueDepth * sizeof(Event)];
uint8_t s_cmd_items[kCmdQueueDepth * sizeof(Cmd)];
StaticSemaphore_t s_stopped_storage{};
TaskHandle_t s_ctl_task = nullptr;
std::atomic<bool> s_control_running{false};
bool s_start_failed = false;
SemaphoreHandle_t s_stopped_sem = nullptr;
std::atomic<bool> s_app_active{false};
// Stop 命令的独立兜底标志:见 post_cmd() 注释(队列满时仍要能停)。
std::atomic<bool> s_stop_requested{false};
// 协议单例是否已经构造完成。构造它会写 NVS（含 SPI-Flash 擦写，调用链很深），
// 只允许在栈足够大的控制任务里发生；按键任务（3072 字节栈）绝不能触发它。
std::atomic<bool> s_protocol_ready{false};
// Separate mailbox: a full volume/key queue cannot lose a double-click's
// conversation request while OTA/TLS connection is still in progress.
std::atomic<xiaozhi_listen_mode_t> s_conversation_requested{XZ_LISTEN_NONE};
std::atomic<bool> s_conversation_end_requested{false};
std::atomic<State> s_reported_state{State::Disconnected};

// 控制任务私有状态
State s_cur_state = State::Disconnected;
// 本轮说完待提交对话回顾:等事件队列里的 AiSentence 消费完再落库,
// 否则 tts.stop 的同步状态回调会赶在正文到达之前提交空文本。
bool s_pending_commit = false;
bool s_connect_pending = false;
int64_t s_connect_started_ms = 0;
int64_t s_thinking_since_ms = 0;
int64_t s_speaking_since_ms = 0;
uint32_t s_playback_progress = 0;
int64_t s_reconnect_at_ms = 0;
int64_t s_reconnect_delay_ms = kReconnectDelayMs;
int64_t s_listening_since_ms = 0;
int64_t s_next_connect_attempt_ms = 0;
bool s_activation_pending = false;
std::string s_activation_code;
bool s_audio_ready = false;
bool s_session_ready = false;
bool s_audio_recovery_required = false;
std::string s_retry_reason;
// 从用户按 OK 开始，到用户再次按 OK/异常中止为止。只有该标志为 true，TTS
// 播完后才自动回到下一轮聆听；避免用户主动打断时又被状态事件重新拉起麦克风。
bool s_conversation_active = false;
// A user's OK while disconnected resumes listening only after the new hello
// and audio reservation succeed. Background reconnects never open the mic.
std::atomic<xiaozhi_listen_mode_t> s_listen_after_connect{XZ_LISTEN_NONE};
// The request expires: a press made while offline must not open the mic
// minutes later when a backoff retry finally succeeds (the user has left).
constexpr int64_t kListenRequestMaxAgeMs = 30000;  // OTA + 12 s hello, with margin
std::atomic<int64_t> s_listen_requested_ms{0};

// 连接参数缓存：OTA 请求要跑一次 HTTPS（几百毫秒 + 约 30KB 堆），
// 不能每次断线重连都来一遍。首次 / 过期 / 连续失败时才重新拉。
bool s_cfg_valid = false;
std::string s_cfg_url;
std::string s_cfg_token;
int s_cfg_version = 3;
int64_t s_cfg_fetched_ms = 0;
// 跨 App 切换沿用上次 OTA 结果：OTA 成功时已把 url/token/version 写进 NVS，
// 退出时只释放堆字符串、记下这个标志；再次进入且未过期就直接用 NVS 配置连 WS，
// 省掉一次 HTTPS/TLS 握手。用它连失败一次就回到重新拉 OTA。
bool s_cfg_carried = false;
int s_connect_failures = 0;
bool s_wifi_perf = false;
// 已建立的会话被关闭后进入待命，不再后台重连（见 enter_standby）。
enum class Standby : uint8_t { Off, Idle, Interrupted };
Standby s_standby = Standby::Off;
// Last Idle/Listening/Thinking/Speaking seen. The protocol sets Error or
// Disconnected before publishing the event, so s_cur_state may already be
// overwritten when the close is handled.
State s_last_session_state = State::Idle;

void set_wifi_active_turn(bool active) {
    if (active == s_wifi_perf) return;
    s_wifi_perf = active;
    WifiManager::GetInstance().SetPowerSaveLevel(
        active ? WifiPowerSaveLevel::PERFORMANCE : WifiPowerSaveLevel::BALANCED);
}

int64_t now_ms() { return esp_timer_get_time() / 1000; }

void post_cmd(Cmd c) {
    if (s_cmd_q == nullptr) return;
    // 2026-09-13 修复(A4):Stop 绝不能被丢弃。原来一律非阻塞投递,控制任务
    // 正卡在 connect_xiaozhi()(OTA/websocket,可达 20s)时队列一满 Stop 就被丢,
    // stop() 等到超时但任务还活着;而 start() 只看 s_app_active 就又建一个
    // 控制任务 → 两个任务并发操作音频 = 文件头记录过的 UAF 复发。
    // 现在:Stop 用 500ms 阻塞投递 + 独立的 s_stop_requested 标志双保险,
    // 即便投递失败,控制任务下一轮循环也会看到标志退出。
    if (c == Cmd::Stop) {
        s_stop_requested = true;
        xiaozhi::AudioService::RequestStop();
    }
    const TickType_t wait = (c == Cmd::Stop) ? pdMS_TO_TICKS(500) : 0;
    if (xQueueSend(s_cmd_q, &c, wait) != pdTRUE) {
        ESP_LOGW(TAG, "Command queue full, dropped cmd=%d", (int)c);
    }
}

// 永不析构的协议实例：websocket 回调/录音任务都可能引用它，静态生命周期最安全。
xiaozhi::Protocol &proto() {
    static xiaozhi::Protocol inst;
    return inst;
}

void schedule_reconnect(int64_t delay_ms) {
    if (s_reconnect_at_ms != 0) return; // error/disconnect can describe the same failure
    if (delay_ms == kReconnectDelayMs) {
        delay_ms = s_reconnect_delay_ms;
        s_reconnect_delay_ms = delay_ms >= 30000 ? 60000 : delay_ms * 2;
    }
    s_reconnect_at_ms = now_ms() + delay_ms;
    s_connect_pending = false;
}

void clear_timers() {
    s_listening_since_ms = 0;
    s_connect_pending = false;
    s_thinking_since_ms = 0;
    s_speaking_since_ms = 0;
}

// 服务器约 60-70 秒关闭一次空闲会话（2026-12-13 COM3 实测，官方行为），说"再见"
// 也会断开。旧做法 6 秒后后台重连：每小时 50 多次 TLS 握手 + 整套工具列表，任何
// 一次网络抖动都会把"无法连接服务器"挂在屏幕上，并把退避推到 60 秒。官方固件同样
// 按需建连：这里改为待命，按确定/双击/伴侣请求时再连（实测约 1 秒）。
void enter_standby(bool interrupted) {
    s_standby = interrupted ? Standby::Interrupted : Standby::Idle;
    s_reconnect_at_ms = 0;
    s_next_connect_attempt_ms = 0;
    s_reconnect_delay_ms = kReconnectDelayMs;
    s_connect_pending = false;
    // 归还 websocket 客户端；下次连接本来也要重建它。
    if (proto().HasClient()) proto().Stop();
    s_retry_reason = interrupted ? PASSPORT_TR("连接中断 · 确定重连", "連線中斷 · 確定重連") : PASSPORT_TR("待命 · 确定说话", "待命 · 確定說話");
    xiaozhi::ui_set_state(interrupted ? State::Disconnected : State::Idle);
    xiaozhi::ui_set_status_text(s_retry_reason);
    ESP_LOGI(TAG, "Session closed; standby until the user asks (interrupted=%d free=%u largest=%u)",
             (int)interrupted, (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

void on_state_changed(State st) {
    State old = s_cur_state;
    s_cur_state = st;
    if (st == State::Idle || st == State::Listening || st == State::Thinking || st == State::Speaking)
        s_last_session_state = st;
    set_wifi_active_turn(st == State::Listening || st == State::Thinking || st == State::Speaking);
    // TTS stop can arrive with seconds of buffered speech still playing. Keep
    // the speaking face/waveform until the existing bounded drain finishes.
    if (old == State::Speaking && st != State::Speaking) {
        xiaozhi::AudioService::GetInstance().StopPlayback();
        // 一轮说完了。注意这里**不能直接提交**:tts.stop 触发的 SetState 是同步回调,
        // 而携带回复正文的 tts.sentence_start 只是投递到事件队列(Publish 异步)。
        // 直接提交会拿到空的 AI 文本(真机表现:历史里只有"你说"),所以只置标志,
        // 等事件队列消费完再提交(见控制循环里的 s_pending_commit)。
        s_pending_commit = true;
    }
    if (st == State::Listening && old != st) s_listening_since_ms = now_ms();
    if (st != State::Listening) s_listening_since_ms = 0;
    xiaozhi::ui_set_state(st == State::Disconnected && s_standby == Standby::Idle ? State::Idle : st);
    if (!s_retry_reason.empty() &&
        (st == State::Disconnected || st == State::Error)) {
        xiaozhi::ui_set_status_text(s_retry_reason);
    }

    // Listening can jump straight to Speaking if STT and TTS arrive between
    // controller polls. Release recording before playback in either case.
    if (st == State::Thinking || (old == State::Listening && st != State::Listening)) {
        xiaozhi::AudioService::GetInstance().StopRecording();
    }
    if (st == State::Thinking) {
        s_thinking_since_ms = now_ms();
        s_speaking_since_ms = 0;
    } else if (st == State::Speaking) {
        s_thinking_since_ms = 0;
        s_speaking_since_ms = now_ms();
        s_playback_progress = xiaozhi::AudioService::GetInstance().PlaybackProgress();
        // 进入"回复中"就立刻起播。少了这一步，云端已经推下来的音频只能先堆在
        // 环形缓冲里、等 tick 兜底才发现 —— 表现就是开头丢帧 + 回复延迟约 1 秒。
        if (!xiaozhi::AudioService::GetInstance().IsPlaying()) {
            if (!s_session_ready || !xiaozhi::AudioService::GetInstance().StartPlayback()) {
                s_session_ready = false;
                s_audio_recovery_required = true;
                s_conversation_active = false;
                proto().Stop();
                s_retry_reason = PASSPORT_TR("音频启动失败，自动重试", "音訊啟動失敗，自動重試");
                schedule_reconnect(kReconnectDelayMs);
            }
        }
    } else {
        s_thinking_since_ms = 0;
        s_speaking_since_ms = 0;
    }

    s_reported_state.store(st);
    // 离开"回复中"：把环形缓冲里剩余的音频播完再收尾（尾音不被切掉）
    if (old == State::Speaking && st != State::Speaking) {
        // 对话模式：上一句回复已彻底播完、扬声器已静音后，再开启下一轮录音。
        // 通过命令队列执行，避免在协议事件处理栈里递归切换音频生命周期。
        if (st == State::Idle && s_conversation_active && s_session_ready &&
            proto().HandshakeDone() && proto().IsConnected()) {
            post_cmd(Cmd::StartListen);
        }
    }
}

// OTA 的 HTTPS 请求会跑一次完整的 mbedTLS 握手 —— 那是本固件里最吃栈的调用链
// （实机实测：6144 字节栈不够，会栈溢出重启）。但它只在"取配置"时发生，跑完就该
// 把栈还回去。所以放到一个用完即删的临时任务里，控制任务本身保持小栈。
struct OtaJob {
    xiaozhi::OtaOutcome out;
    std::atomic<unsigned> refs{2};  // controller + worker
    std::atomic<bool> done{false};
};

OtaJob *s_ota_job = nullptr;  // only controller owns this pointer
std::atomic<bool> s_ota_worker_running{false};

void release_ota_job(OtaJob *job) {
    if (job->refs.fetch_sub(1) == 1) delete job;
}

void ota_worker(void *arg) {
    auto *job = static_cast<OtaJob *>(arg);
    job->out = xiaozhi::ota_fetch_config();
    job->done.store(true);  // publishes out before controller copies it
    release_ota_job(job);
    s_ota_worker_running.store(false);
    vTaskDelete(nullptr);
}

// 返回 false 表示这次没能拿到结果（含内存不足/超时）。
bool fetch_ota_config(xiaozhi::OtaOutcome *out) {
    // Keep a timed-out worker's owner until completion. No forced task deletion,
    // leaked semaphore, concurrent use of OTA's static response, or permanent
    // failure latch. A late result is consumed on the next retry/app opening.
    const bool fresh = s_ota_job == nullptr;
    if (fresh) {
        if (s_ota_worker_running.load()) {
            out->detail = "previous OTA request is finishing";
            return false;
        }
        s_ota_job = new (std::nothrow) OtaJob{};
        if (s_ota_job == nullptr) {
            out->detail = "no memory for OTA job";
            return false;
        }
        s_ota_worker_running.store(true);
        if (xTaskCreate(ota_worker, "xzg_ota", 12288, s_ota_job, 4, nullptr) != pdPASS) {
            s_ota_worker_running.store(false);
            delete s_ota_job;
            s_ota_job = nullptr;
            out->detail = "task create failed";
            return false;
        }
    }
    const int64_t started = now_ms();
    while (!s_ota_job->done.load()) {
        if (!fresh || s_stop_requested || now_ms() - started >= 20000) {
            out->detail = "OTA request still running; will retry after completion";
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    *out = s_ota_job->out;
    release_ota_job(s_ota_job);
    s_ota_job = nullptr;
    // 强制让步给 FreeRTOS Idle 任务：ota_worker 自删后的 12KB 栈和 TCB 由 Idle 任务回收。
    // control_task 优先级为 5，必须短时 delay 让 Idle 跑起来回收并合并堆块，
    // 避免后续音频初始化申请 22KB 栈时因为旧栈未被释放而触发内存不足。
    vTaskDelay(pdMS_TO_TICKS(60));
    return true;
}

void do_connect() {
    s_standby = Standby::Off;  // only user/companion requests reach here in standby
    if (proto().NeedsRestart() && proto().HasClient()) {
        s_conversation_active = false;
        s_session_ready = false;
        clear_timers();
        xiaozhi::AudioService::GetInstance().StopRecording();
        xiaozhi::AudioService::GetInstance().AbortPlayback();
        if (!xiaozhi::AudioService::GetInstance().ReleaseSessionResources()) {
            s_audio_recovery_required = true;
        }
        // Only the controller may join/destroy the websocket worker.
        proto().Stop();
    }
    if (proto().IsConnected()) return;

    // 客户端对象还在 → esp_websocket_client 正按自己的 reconnect_timeout_ms 重连，
    // 先别把它拆了重建（否则两边互相打断，恢复反而更慢）。连续失败多次才重建。
    if (proto().HasClient() && s_connect_failures < kOtaRetryAfterFailures) {
        // auto-reconnect is disabled: this is a first connect still in flight
        // or a client whose FINISH has not arrived yet; look again shortly.
        ESP_LOGI(TAG, "WebSocket client still present; waiting for it to settle");
        s_next_connect_attempt_ms = now_ms() + 2000;
        return;
    }

    if (!WifiManager::GetInstance().IsConnected()) {
        xiaozhi::ui_set_state(State::Disconnected);
        xiaozhi::ui_set_status_text(PASSPORT_TR("网络断开", "網路斷線"));
        s_next_connect_attempt_ms = now_ms() + kWifiRetryMs;
        return;
    }

    // Rebuilding after repeated failures must stop the old auto-reconnecting
    // TLS client before running another HTTPS handshake in this small heap.
    if (proto().HasClient()) proto().Stop();
    if (s_audio_recovery_required && s_audio_ready) {
        if (!xiaozhi::AudioService::GetInstance().Deinit()) {
            schedule_reconnect(kReconnectDelayMs);
            return;
        }
        s_audio_ready = false;
        s_audio_recovery_required = false;
    }
    s_retry_reason.clear();

    const int64_t t = now_ms();
    const bool carried = s_cfg_carried && s_connect_failures == 0;
    const bool cfg_stale = (!s_cfg_valid && !carried) || (t - s_cfg_fetched_ms > kOtaRefreshMs) ||
                           (s_connect_failures >= kOtaRetryAfterFailures);

    // 1. 需要时先向后台换 websocket 配置。官方后台必须走这一步：
    //    它才会返回 websocket{url,token,version}，或者在设备未绑定时返回
    //    activation{code,message} 要求用户先绑定。
    if (cfg_stale) {
        xiaozhi::ui_set_status_text(PASSPORT_TR("正在准备连接", "正在準備連線"));
        s_cfg_carried = false;
        xiaozhi::OtaOutcome ota;
        if (!fetch_ota_config(&ota)) {
            ESP_LOGW(TAG, "OTA config unavailable: %s (free=%u largest=%u)", ota.detail.c_str(),
                     (unsigned)esp_get_free_heap_size(),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            s_retry_reason = PASSPORT_TR("无法连接服务器", "無法連線伺服器");
            xiaozhi::ui_set_status_text(s_retry_reason);
            schedule_reconnect(kReconnectDelayMs);
            return;
        }

        if (ota.result == OtaResult::NeedsActivation) {
            s_activation_pending = true;
            s_activation_code = ota.activation_code;
            if (!s_activation_code.empty()) {
                ESP_LOGW(TAG, "Activation required, code=%s", s_activation_code.c_str());
                // 验证码必须在消息区完整可见(状态胶囊太窄会截断),并给出
                // 普通用户的真实绑定路径——MAC 直绑是开发者后门,用户没有。
                xiaozhi::ui_set_status_text(PASSPORT_TR("待激活 ", "待啟用 ") + s_activation_code);
                xiaozhi::ui_set_ai_text(
                    PASSPORT_TR("设备尚未绑定。手机打开 xiaozhi.me，登录后「添加设备」，", "裝置尚未綁定。手機開啟 xiaozhi.me，登入後「新增裝置」，")
                    PASSPORT_TR("输入验证码 ", "輸入驗證碼 ") + s_activation_code +
                    PASSPORT_TR("。绑定后约 30 秒内自动连接。", "。綁定後約 30 秒內自動連線。"));
                xiaozhi::ui_set_hint(PASSPORT_TR("绑定后将自动连接", "綁定後將自動連線"));
            } else {
                ESP_LOGW(TAG, "Activation required (no code returned)");
                xiaozhi::ui_set_status_text(PASSPORT_TR("等待绑定设备", "等待綁定裝置"));
                xiaozhi::ui_set_ai_text(ota.activation_message.empty()
                                            ? PASSPORT_TR("设备尚未激活，请打开 xiaozhi.me 添加本设备。", "裝置尚未啟用，請開啟 xiaozhi.me 新增此裝置。")
                                            : ota.activation_message);
            }
            s_next_connect_attempt_ms = now_ms() + kActivationRepollMs;
            return;
        }
        s_activation_pending = false;

        if (ota.result == OtaResult::Ok) {
            s_cfg_url = ota.url;
            s_cfg_token = ota.token;
            s_cfg_version = (ota.version > 0) ? ota.version : 3;
            s_cfg_valid = true;
            s_cfg_fetched_ms = t;
            s_connect_failures = 0;
            ESP_LOGI(TAG, "OTA config accepted: url=%s version=%d token=%s",
                     s_cfg_url.c_str(), s_cfg_version, s_cfg_token.empty() ? "(none)" : "(set)");
        } else {
            ESP_LOGW(TAG, "OTA gave no websocket config (%s); falling back to NVS/defaults",
                     ota.detail.c_str());
        }
    }

    // 2. 决定最终连接参数：OTA/缓存 > 本应用 NVS > 官方同名 NVS > 内置默认
    std::string url = s_cfg_url;
    std::string token = s_cfg_token;
    int version = s_cfg_version;

    if (url.empty()) url = store_get_string(kNsXiaozhi, "ws_url", "");
    if (url.empty()) url = store_get_string(kNsWebsocket, "url", "");
    if (url.empty()) url = "wss://api.tenclass.net/xiaozhi/v1/";

    if (token.empty()) token = store_get_string(kNsXiaozhi, "token", "");
    if (token.empty()) token = store_get_string(kNsWebsocket, "token", "");
    // 注意：不再回落到字面量 "test-token"。没有令牌就干脆不发 Authorization 头，
    // 让服务端按匿名/未激活处理，并在屏幕上明确告知，而不是拿假令牌静默失败。

    if (version <= 0) version = store_get_int(kNsXiaozhi, "version", 0);
    if (version <= 0) version = store_get_int(kNsWebsocket, "version", 0);
    if (version <= 0) version = 3;

    ESP_LOGI(TAG, "Connecting: url=%s version=%d token=%s (free=%u largest=%u)",
             url.c_str(), version, token.empty() ? "(none)" : "(set)",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    // 音频子系统在"OTA 临时任务的 12KB 栈已经归还"之后才初始化：
    // 常驻录音任务要一块 16KB 连续栈，越早、堆越完整时申请越稳。
    if (!s_audio_ready) {
        if (xiaozhi::AudioService::GetInstance().Init() != ESP_OK) {
            ESP_LOGE(TAG, "Audio init failed; Xiaozhi stays unusable");
            s_retry_reason = PASSPORT_TR("音频启动失败，自动重试", "音訊啟動失敗，自動重試");
            xiaozhi::ui_set_status_text(s_retry_reason);
            schedule_reconnect(kReconnectDelayMs);
            return;
        }
        s_audio_ready = true;
    }

    xiaozhi::ui_set_status_text(PASSPORT_TR("正在连接小智", "正在連線小智"));
    s_reconnect_at_ms = 0;          // this attempt supersedes any pending backoff
    s_next_connect_attempt_ms = 0;
    if (!proto().Start(url, token, version)) {
        ESP_LOGW(TAG, "WebSocket client start failed (free=%u largest=%u)",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        s_retry_reason = PASSPORT_TR("无法连接服务器", "無法連線伺服器");
        xiaozhi::ui_set_status_text(s_retry_reason);
        s_connect_failures++;
        schedule_reconnect(kReconnectDelayMs);
        return;
    }
    s_connect_pending = true;
    s_connect_started_ms = now_ms();
}

void do_start_listen(xiaozhi_listen_mode_t mode = XZ_LISTEN_CONTINUOUS) {
    if (s_stop_requested || !s_app_active) return;
    if (proto().NeedsRestart() || !proto().IsConnected()) {
        post_cmd(Cmd::Connect);
        return;
    }
    if (!s_session_ready || !proto().HandshakeDone()) {
        xiaozhi::ui_set_status_text(PASSPORT_TR("连接准备中，请稍候", "連線準備中，請稍候"));
        return;
    }
    // 用协议层的实时状态判断，而不是本任务缓存的 s_cur_state（后者可能滞后一个循环）
    const State st = proto().GetState();
    if (st == State::Listening || st == State::Thinking) return;

    xiaozhi::ui_clear_text();

    // Leave modem sleep before the upload starts: in MIN_MODEM the AP holds the
    // server's ACKs until the next beacon, right when the first frames go out.
    set_wifi_active_turn(true);
    if (!proto().TriggerStartListen()) {
        set_wifi_active_turn(false);
        xiaozhi::ui_set_status_text(PASSPORT_TR("发送失败，请重试", "傳送失敗，請重試"));
        return;
    }
    s_conversation_active = mode == XZ_LISTEN_CONTINUOUS;
    s_listening_since_ms = now_ms();

    // 录音任务只负责采集+编码，帧由本任务（drain_audio_tx）负责发送
    if (!xiaozhi::AudioService::GetInstance().StartRecording()) {
        // 服务端已收到 listen/start，必须回一个 abort 收尾，否则会话会悬着
        ESP_LOGE(TAG, "StartRecording failed; aborting session");
        s_conversation_active = false;
        s_session_ready = false;
        s_audio_recovery_required = true;
        proto().TriggerAbort();
        proto().Stop();
        s_retry_reason = PASSPORT_TR("麦克风启动失败，自动重试", "麥克風啟動失敗，自動重試");
        xiaozhi::ui_set_status_text(s_retry_reason);
        schedule_reconnect(kReconnectDelayMs);
    }
}

// 把录音任务编码好的 Opus 帧发出去，返回本次发出的帧数。
// 只在控制任务里调用 —— 这样 mbedTLS 的发送栈用量落在 10KB 的控制任务上，
// 而不是把录音任务撑到 ~14KB（真机上 10KB 会在 ssl_write 里栈溢出重启）。
unsigned s_tx_frames = 0;

int drain_audio_tx() {
    const int64_t started = now_ms();
    static uint8_t frame[xiaozhi::kOpusFrameMaxBytes];
    size_t len = 0;
    int sent = 0;
    while (xiaozhi::AudioService::GetInstance().PopEncodedFrame(frame, sizeof(frame), &len)) {
        if (!proto().SendAudio(frame, len)) {
            ESP_LOGW(TAG, "SendAudio failed, dropping frame (%u bytes)", (unsigned)len);
            break;
        }
        s_tx_frames++;
        if (s_tx_frames % 50 == 0) {
            ESP_LOGI(TAG, "Sent %u audio frames so far (%u bytes last)", (unsigned)s_tx_frames,
                     (unsigned)len);
        }
        if (++sent >= 8) break;   // 单次最多发 8 帧，避免长时间占住控制循环
        // 弱网下单帧可阻塞到 3 s：超过 200 ms 就先回到循环处理按键/退出/计时器
        if (s_stop_requested || now_ms() - started > 200) break;
    }
    return sent;
}

void abort_protocol_or_reconnect() {
    if (proto().TriggerAbort()) return;
    // A failed abort leaves the protocol in its old state. Reconnect with audio off.
    proto().Stop();
    s_session_ready = false;
    if (!xiaozhi::AudioService::GetInstance().ReleaseSessionResources()) s_audio_recovery_required = true;
    schedule_reconnect(kReconnectDelayMs);
}

void do_stop_listen() {
    if (proto().GetState() != State::Listening) return;
    // auto 对话模式下，OK 表示结束整段对话，而不是提交当前一句（断句由服务端
    // VAD 完成）。先彻底停录音，再 abort，避免退出后仍继续上传声音。
    s_conversation_active = false;
    xiaozhi::AudioService::GetInstance().StopRecording();
    abort_protocol_or_reconnect();
}

void do_abort() {
    // 先掐声音，再通知服务端：体感上"立刻安静"
    s_conversation_active = false;
    xiaozhi::AudioService::GetInstance().AbortPlayback();
    abort_protocol_or_reconnect();
}

void do_stop_app() {
    ESP_LOGI(TAG, "Stopping Xiaozhi app: free heap=%u largest=%u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    set_wifi_active_turn(false);
    s_conversation_active = false;
    s_listen_after_connect = XZ_LISTEN_NONE;
    s_conversation_requested = XZ_LISTEN_NONE;
    s_session_ready = false;
    // The worker owns a second reference and completes without this task. Keep
    // a global running flag so the next app cannot reuse OTA's response buffer.
    if (s_ota_job != nullptr) {
        release_ota_job(s_ota_job);
        s_ota_job = nullptr;
    }
    xiaozhi::AudioService::GetInstance().StopRecording();
    xiaozhi::AudioService::GetInstance().AbortPlayback();
    if (s_protocol_ready) {
        proto().Stop();
    }
    s_protocol_ready = false;
    // Reconnects within this app retain the cache; leaving returns all strings
    // allocated during OTA/TLS so they cannot split the next app's codec heap.
    if (s_cfg_valid) s_cfg_carried = true;
    s_cfg_valid = false;
    std::string{}.swap(s_cfg_url);
    std::string{}.swap(s_cfg_token);
    std::string{}.swap(s_activation_code);
    std::string{}.swap(s_retry_reason);
    // 连常驻录音任务和 PCM 缓冲一起还给堆：切到别的 App 后小智不该占着内存
    if (s_audio_ready) {
        if (xiaozhi::AudioService::GetInstance().Deinit()) {
            s_audio_ready = false;
        } else {
            ESP_LOGE(TAG, "Audio teardown incomplete; retained resources for safety");
        }
    }
    // The registry keeps the last UI alive until its safe screen handoff.
    clear_timers();
    s_activation_pending = false;
    s_standby = Standby::Off;

    ESP_LOGI(TAG, "Xiaozhi app stopped cleanly. free heap=%u largest=%u",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

void set_volume(int delta) {
    int vol = (int)bsp_audio_get_master_volume() + delta;
    if (vol > 100) vol = 100;
    if (vol < 0) vol = 0;
    settings_set_volume((uint8_t)vol);
    xiaozhi::ui_set_volume((unsigned)vol);
    ESP_LOGI(TAG, "Volume -> %d%%", vol);
}

void handle_proto_event(const Event &ev) {
    switch (ev.type) {
    case EvType::Connected:
        // stale connected before queued hello, or from a client already closed
        if (proto().HandshakeDone() || proto().NeedsRestart() || !proto().IsConnected()) break;
        s_connect_pending = true;
        s_connect_started_ms = now_ms();
        ESP_LOGI(TAG, "Socket connected, waiting for server hello...");
        xiaozhi::ui_set_status_text(PASSPORT_TR("正在建立连接", "正在建立連線"));
        break;

    case EvType::HelloOk: {
        if (!proto().HandshakeDone() || !proto().IsConnected()) break;
        s_connect_pending = false;
        s_reconnect_at_ms = 0;
        s_connect_failures = 0;
        // 播放采样率跟随服务端（官方实测下发 24000，本机默认 16000）
        if (proto().ServerSampleRate() > 0) {
            xiaozhi::AudioService::GetInstance().SetPlaybackSampleRate(proto().ServerSampleRate());
        }
        if (!xiaozhi::AudioService::GetInstance().PrepareSessionResources()) {
            ESP_LOGE(TAG, "Server hello succeeded but post-hello audio reservation failed");
            s_session_ready = false;
            s_audio_recovery_required = true;
            s_retry_reason = PASSPORT_TR("音频内存不足，自动重试", "音訊記憶體不足，自動重試");
            s_conversation_active = false;
            proto().Stop();
            schedule_reconnect(kReconnectDelayMs);
            xiaozhi::ui_set_status_text(s_retry_reason);
            break;
        }
        s_session_ready = true;
        s_reconnect_delay_ms = kReconnectDelayMs;
        s_retry_reason.clear();
        xiaozhi::ui_set_status_text(PASSPORT_TR("准备就绪", "準備就緒"));
        const auto mode = s_listen_after_connect.exchange(XZ_LISTEN_NONE);
        if (mode != XZ_LISTEN_NONE && !s_conversation_end_requested &&
            now_ms() - s_listen_requested_ms <= kListenRequestMaxAgeMs) do_start_listen(mode);
        break;

    }

    case EvType::StateChanged:
        on_state_changed(ev.state);
        break;

    case EvType::Disconnected:
    case EvType::SocketError: {
        // A session that completed hello was closed (idle timeout, goodbye or a
        // network drop): wait for the user instead of reconnecting forever.
        const bool established = s_session_ready;
        const bool in_turn = s_last_session_state == State::Listening ||
                             s_last_session_state == State::Thinking ||
                             s_last_session_state == State::Speaking;
        const bool error = ev.type == EvType::SocketError;
        const bool was_connecting = s_connect_pending;
        if (error) {
            ESP_LOGW(TAG, "Socket error (established=%d standby=%d free=%u largest=%u)",
                     (int)established, (int)s_standby, (unsigned)esp_get_free_heap_size(),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        }
        s_connect_pending = false;
        clear_timers();
        s_conversation_active = false;
        s_session_ready = false;
        // 断线时把音频收干净，避免残留任务抱着 codec
        xiaozhi::AudioService::GetInstance().StopRecording();
        xiaozhi::AudioService::GetInstance().AbortPlayback();
        // 播放资源在一段 websocket 会话内常驻，但重连的 TLS 握手
        // 需要这块短期连续内存。只在断线边界释放，不影响多轮对话。
        if (!xiaozhi::AudioService::GetInstance().ReleaseSessionResources()) {
            s_audio_recovery_required = true;
        }
        if (s_standby != Standby::Off) break;  // stale event for a session already retired
        if (established) {
            if (s_listen_after_connect != XZ_LISTEN_NONE) {
                do_connect();  // the user already asked to talk: reconnect now
            } else {
                enter_standby(in_turn);
            }
            break;
        }
        // Failure while connecting (app entry or user request): retry with backoff.
        if (error || was_connecting) s_connect_failures++;
        s_retry_reason = error ? PASSPORT_TR("无法连接服务器", "無法連線伺服器") : PASSPORT_TR("网络断开", "網路斷線");
        xiaozhi::ui_set_status_text(s_retry_reason);
        schedule_reconnect(kReconnectDelayMs);
        break;
    }

    // 语音和字幕不延长亮屏时间。按键和显式唤醒由系统统一计时。
    case EvType::UserText:
        xiaozhi::ui_set_user_text(ev.text);
        break;

    case EvType::AiSentence:
        xiaozhi::ui_set_ai_text(ev.text);
        // 屏幕上每句替换显示,历史里要保留整轮,所以另存一份累计
        xiaozhi::ui_append_turn_ai(ev.text);
        break;

    case EvType::LlmEmotion:
        xiaozhi::ui_set_emotion(ev.text);
        break;

    case EvType::Alert:
        ESP_LOGW(TAG, "Server alert: %s", ev.text);
        xiaozhi::ui_set_status_text(ev.text);
        break;

    case EvType::SessionInfo:
    case EvType::HandshakeTimeout:
        break;
    }
}

void handle_cmd(Cmd c) {
    switch (c) {
    case Cmd::Connect:
        s_reconnect_at_ms = 0;
        do_connect();
        break;
    case Cmd::StartListen:
        if (s_conversation_active && !s_conversation_end_requested) do_start_listen();
        break;
    case Cmd::StopListen:  do_stop_listen();  break;
    case Cmd::Abort:       do_abort();        break;
    case Cmd::VolUp:       set_volume(+10);   break;
    case Cmd::VolDown:     set_volume(-10);   break;
    case Cmd::ToggleListen:
        // The input task never dereferences a client that the controller may
        // concurrently stop/destroy. Resolve the button against live state here.
        if (proto().NeedsRestart() || !proto().IsConnected() ||
            !proto().HandshakeDone() || !s_session_ready) {
            s_listen_requested_ms = now_ms();
            s_listen_after_connect = XZ_LISTEN_CONTINUOUS;
            do_connect();
        }
        // Thinking and Speaking both stop the turn: a wrong question should not
        // have to wait for the reply (or the 50 s thinking timeout).
        else if (proto().GetState() == State::Speaking ||
                 proto().GetState() == State::Thinking) do_abort();
        else if (proto().GetState() == State::Listening) do_stop_listen();
        else do_start_listen();
        break;
    case Cmd::Stop:        do_stop_app();     break;
    }
}

void process_conversation_request() {
    if (s_conversation_end_requested.exchange(false)) {
        s_conversation_requested = XZ_LISTEN_NONE;
        s_listen_after_connect = XZ_LISTEN_NONE;
        s_conversation_active = false;
        if (s_stop_requested || !s_app_active) return;
        const State state = proto().GetState();
        if (state == State::Listening || state == State::Thinking || state == State::Speaking) {
            auto &audio = xiaozhi::AudioService::GetInstance();
            audio.StopRecording();
            audio.AbortPlayback();
            abort_protocol_or_reconnect();
        }
        if (s_cur_state != proto().GetState()) on_state_changed(proto().GetState());
        return;
    }
    const auto mode = s_conversation_requested.exchange(XZ_LISTEN_NONE);
    if (mode == XZ_LISTEN_NONE || s_stop_requested || !s_app_active) return;
    if (proto().NeedsRestart() || !proto().IsConnected() ||
        !proto().HandshakeDone() || !s_session_ready) {
        s_listen_requested_ms = now_ms();
        s_listen_after_connect = mode;
        do_connect();
        return;
    }
    // A repeated start request cannot stop recording or interrupt a reply.
    if (proto().GetState() == State::Idle) do_start_listen(mode);
}

void tick() {
    const int64_t t = now_ms();

    if (s_listen_after_connect != XZ_LISTEN_NONE && t - s_listen_requested_ms > kListenRequestMaxAgeMs) {
        ESP_LOGW(TAG, "Talk request expired before the connection came up");
        s_listen_after_connect = XZ_LISTEN_NONE;
    }

    // 1. 连上 Wi-Fi / 到达重连时间 → 发起连接
    if (!proto().IsConnected() && s_reconnect_at_ms != 0 && t >= s_reconnect_at_ms) {
        s_reconnect_at_ms = 0;
        post_cmd(Cmd::Connect);
    }
    if (s_next_connect_attempt_ms != 0 && t >= s_next_connect_attempt_ms) {
        s_next_connect_attempt_ms = 0;
        post_cmd(Cmd::Connect);
    }

    // 2. 握手超时：连上了但服务端一直不回 hello
    if (s_connect_pending && t - s_connect_started_ms > kConnectTimeoutMs) {
        ESP_LOGW(TAG, "Server hello timeout, retrying");
        s_connect_pending = false;
        s_connect_failures++;
        proto().Stop();
        s_retry_reason = PASSPORT_TR("服务器无响应", "伺服器無回應");
        xiaozhi::ui_set_status_text(s_retry_reason);
        schedule_reconnect(kReconnectDelayMs);
    }

    if (proto().GetState() == State::Listening && s_listening_since_ms != 0 &&
        t - s_listening_since_ms >= kListeningTimeoutMs) {
        ESP_LOGI(TAG, "Listening timed out; stopping microphone");
        s_listening_since_ms = 0;
        do_stop_listen();
        xiaozhi::ui_set_ai_text(PASSPORT_TR("聆听超时，已停止录音。", "聆聽逾時，已停止錄音。"));
    }

    // 3. 思考态无响应 → 主动 abort，避免 UI 永久卡在"思考中"按 OK 没反应
    if (proto().GetState() == State::Thinking && s_thinking_since_ms != 0 &&
        t - s_thinking_since_ms > kThinkingTimeoutMs) {
        ESP_LOGW(TAG, "Thinking timeout, aborting this turn");
        s_thinking_since_ms = 0;
        s_conversation_active = false;
        abort_protocol_or_reconnect();
        xiaozhi::ui_set_ai_text(PASSPORT_TR("超时未收到回复，请再说一次。", "逾時未收到回覆，請再說一次。"));
    }

    // Continuous stories/music may last arbitrarily long. Only lack of both
    // accepted network audio and successful PCM writes counts as a stall.
    if (proto().GetState() == State::Speaking) {
        const uint32_t progress = xiaozhi::AudioService::GetInstance().PlaybackProgress();
        if (progress != s_playback_progress) {
            s_playback_progress = progress;
            s_speaking_since_ms = t;
        }
        if (s_speaking_since_ms != 0 && t - s_speaking_since_ms > kSpeakingStallTimeoutMs) {
            ESP_LOGW(TAG, "Playback stalled without audio/PCM progress; aborting");
            do_abort();
        }
    }

    // 5. 兜底：云端音频已经在环形缓冲里、但播放任务还没起来（例如服务端没发
    //    tts/start 就直接推音频）。正常情况下 tts start 会先到，这里只是保险。
    if (s_session_ready && proto().GetState() == State::Speaking &&
        !xiaozhi::AudioService::GetInstance().IsPlaying() &&
        xiaozhi::AudioService::GetInstance().HasPendingPlayback()) {
        ESP_LOGI(TAG, "Audio queued without playback task; starting playback");
        xiaozhi::AudioService::GetInstance().StartPlayback();
    }
}

void control_task(void *arg) {
    (void)arg;
    ESP_LOGI(TAG, "Control task started (stack=%u, free=%u largest=%u)",
             (unsigned)kControlTaskStack, (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    // 音频子系统不在这里初始化：要等 OTA 的临时任务把 12KB 栈还回来、堆最完整的
    // 时候再创建常驻录音任务（见 do_connect）。
    proto().SetEventQueue(s_proto_q);
    s_protocol_ready = true;   // 之后按键任务才允许访问协议单例
    xiaozhi::ui_init();
    xiaozhi::ui_show();

    post_cmd(Cmd::Connect);

    Event pev;
    Cmd cmd;

    while (true) {
        bool did_work = false;

        while (proto().PopCriticalEvent(&pev)) {
            handle_proto_event(pev);
            did_work = true;
        }
        if (proto().GetState() != s_cur_state) {
            on_state_changed(proto().GetState());
            did_work = true;
        }

        while (xQueueReceive(s_proto_q, &pev, 0) == pdTRUE) {
            handle_proto_event(pev);
            did_work = true;
        }
        // 队列已清空:AiSentence 都已消费,这时提交才能拿到完整回复文本
        if (s_pending_commit) {
            s_pending_commit = false;
            xiaozhi::ui_commit_turn();
        }

        bool stop_requested = false;
        // A4 兜底:Stop 命令若因队列满被丢,标志位仍在,这里会补一次退出。
        if (s_stop_requested) stop_requested = true;
        while (xQueueReceive(s_cmd_q, &cmd, 0) == pdTRUE) {
            if (cmd == Cmd::Stop) {
                stop_requested = true;
                break;
            }
            handle_cmd(cmd);
            did_work = true;
        }

        if (stop_requested) {
            do_stop_app();
            break;
        }

        process_conversation_request();

        // 录音帧的发送在这里完成（不是录音任务），见 drain_audio_tx 的说明。
        // 音频优先：按需连接后用户往往立刻开口，服务端此时正分页拉取 28 页
        // tools/list（每页约 1.4 KB）。录音中只在音频帧发完的空档回一条 MCP，
        // 不让工具描述与麦克风上行抢 TCP 发送窗口。
        const int audio_sent = drain_audio_tx();
        if (audio_sent > 0) did_work = true;
        if ((audio_sent == 0 || proto().GetState() != State::Listening) && proto().ProcessMcp())
            did_work = true;

        tick();

        // 有活干就立刻再转一圈，空闲时 20ms 一跳（对按键响应而言无感）
        if (!did_work) vTaskDelay(pdMS_TO_TICKS(kLoopTickMs));
    }

    s_app_active = false;
    s_ctl_task = nullptr;
    if (s_stopped_sem) xSemaphoreGive(s_stopped_sem);
    ESP_LOGI(TAG, "Control task exiting");
    s_control_running.store(false);
    vTaskDelete(NULL);
}

} // namespace

// ---------------------------------------------------------------------------
// passport_app_t 接口
// ---------------------------------------------------------------------------

void xiaozhi_app_init(void) {
    // 重的初始化（音频缓冲/codec）放在控制任务里做，见 control_task()。
    ESP_LOGI(TAG, "Xiaozhi app init (deferred to control task)");
}

void xiaozhi_app_start(void) {
    s_start_failed = false;
    // 2026-09-13 修复(A4):旧逻辑只判 s_app_active。若上一次 stop() 没能收掉
    // 控制任务(Stop 被丢 / 卡在连接里),这里会再建一个 xzg_ctl —— 两个任务
    // 同时操作 proto() 与音频服务,必然踩文件头记录过的 use-after-free。
    // 现在:只要旧任务句柄还在,就直接拒绝启动。
    if (s_ctl_task != nullptr) {
        ESP_LOGE(TAG, "Previous control task still alive; refusing to start a second one");
        return;
    }
    if (s_app_active) {
        ESP_LOGW(TAG, "Xiaozhi app already active");
        return;
    }

    // A previous bounded stop may have retained a slow worker to avoid UAF.
    // Give it one more cleanup opportunity before creating a new owner.
    if (s_audio_ready) {
        if (!xiaozhi::AudioService::GetInstance().Deinit()) {
            ESP_LOGE(TAG, "Previous audio worker is still alive; refusing a second owner");
            return;
        }
        s_audio_ready = false;
    }

    if (s_proto_q == nullptr) s_proto_q = xQueueCreateStatic(kProtoQueueDepth, sizeof(Event), s_proto_items, &s_proto_queue_storage);
    if (s_cmd_q == nullptr) s_cmd_q = xQueueCreateStatic(kCmdQueueDepth, sizeof(Cmd), s_cmd_items, &s_cmd_queue_storage);
    if (s_stopped_sem == nullptr) s_stopped_sem = xSemaphoreCreateBinaryStatic(&s_stopped_storage);

    if (s_proto_q == nullptr || s_cmd_q == nullptr || s_stopped_sem == nullptr) {
        ESP_LOGE(TAG, "Failed to create queues/semaphore (free=%u)",
                 (unsigned)esp_get_free_heap_size());
        s_start_failed = true;
        xiaozhi::ui_init();
        xiaozhi::ui_show();
        xiaozhi::ui_set_status_text(PASSPORT_TR("启动失败，请重试", "啟動失敗，請重試"));
        xiaozhi::ui_set_ai_text(PASSPORT_TR("内存暂时不足。确定重试，或长按确定返回。", "記憶體暫時不足。確定重試，或長按確定返回。"));
        return;
    }

    // 清空可能残留的事件/命令
    xQueueReset(s_proto_q);
    xQueueReset(s_cmd_q);
    while (xSemaphoreTake(s_stopped_sem, 0) == pdTRUE) { }

    s_reported_state.store(State::Connecting);
    s_conversation_end_requested = false;
    s_app_active = true;
    s_stop_requested = false;
    s_conversation_requested = XZ_LISTEN_NONE;
    s_cur_state = State::Disconnected;
    s_listen_after_connect = XZ_LISTEN_NONE;
    clear_timers();
    s_reconnect_at_ms = 0;
    s_next_connect_attempt_ms = 0;
    s_activation_pending = false;
    s_conversation_active = false;
    s_session_ready = false;
    s_audio_recovery_required = false;
    s_retry_reason.clear();
    s_connect_failures = 0;
    s_wifi_perf = false;
    s_standby = Standby::Off;
    s_last_session_state = State::Idle;

    ESP_LOGI(TAG, "Starting Xiaozhi app...");
    s_control_running.store(true);
    BaseType_t ok = xTaskCreate(control_task, "xzg_ctl", kControlTaskStack, nullptr, 5, &s_ctl_task);
    if (ok != pdPASS) {
        s_control_running.store(false);
        ESP_LOGE(TAG, "Failed to create control task (free=%u largest=%u)",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        s_app_active = false;
        s_start_failed = true;
        xiaozhi::ui_init();
        xiaozhi::ui_show();
        xiaozhi::ui_set_status_text(PASSPORT_TR("启动失败，请重试", "啟動失敗，請重試"));
        xiaozhi::ui_set_ai_text(PASSPORT_TR("内存暂时不足。确定重试，或长按确定返回。", "記憶體暫時不足。確定重試，或長按確定返回。"));
        return;
    }
}

void xiaozhi_app_request_conversation(xiaozhi_listen_mode_t mode) {
    if (s_app_active && !s_stop_requested) s_conversation_requested = mode;
}

void xiaozhi_app_request_end_conversation(void) {
    if (s_app_active && !s_stop_requested) s_conversation_end_requested = true;
}

const char *xiaozhi_app_conversation_status(bool *can_end) {
    const auto state = s_reported_state.load();
    const bool pending = s_listen_after_connect != XZ_LISTEN_NONE ||
                         s_conversation_requested != XZ_LISTEN_NONE;
    *can_end = pending || state == State::Listening || state == State::Thinking || state == State::Speaking;
    if (s_conversation_end_requested) {
        *can_end = false;
        return "ending";
    }
    if (pending) return "connecting";
    switch (state) {
        case State::Connecting: return "connecting";
        case State::Idle: return "idle";
        case State::Listening: return "listening";
        case State::Thinking: return "thinking";
        case State::Speaking: return "speaking";
        case State::Error: return "error";
        default: return "disconnected";
    }
}

bool xiaozhi_app_prepare_stop(void) {
    s_conversation_end_requested = false;
    s_conversation_requested = XZ_LISTEN_NONE;
    if (s_app_active.exchange(false)) post_cmd(Cmd::Stop);
    if (!s_control_running.load() && s_audio_ready) {
        if (xiaozhi::AudioService::GetInstance().Deinit()) s_audio_ready = false;
    }
    // OTA owns its own stack and HTTPS client. It must also finish before a
    // different app allocates its audio/TLS working set.
    return !s_control_running.load() && !s_ota_worker_running.load() && !s_audio_ready;
}

void xiaozhi_app_stop(void) {
    ESP_LOGI(TAG, "Requesting Xiaozhi app stop");
    s_app_active = false;

    if (s_ctl_task == nullptr) {
        // 控制任务已经退出：这里仍然把协议栈和音频收干净，保证幂等
        do_stop_app();
        xiaozhi::ui_hide();
        return;
    }

    // 请求控制任务收尾，并等它真正结束。绝不 vTaskDelete 一个正在跑的任务
    // （旧实现会删掉可能正卡在 connect_xiaozhi() 里的 wifi 任务，属于典型的
    //  "删任务时它正持有堆锁/中间态" → 堆损坏 → 随机重启）。
    post_cmd(Cmd::Stop);
    if (xSemaphoreTake(s_stopped_sem, pdMS_TO_TICKS(6000)) != pdTRUE) {
        ESP_LOGE(TAG, "Control task did not stop in time; leaving it to self-exit");
    } else {
        xiaozhi::ui_hide();
    }
}

void xiaozhi_app_on_key(uint8_t btn, app_btn_event_t event, uint16_t mv) {
    (void)mv;
    if (s_start_failed && btn == BSP_BTN_OK && event == BTN_EVT_CLICK) {
        xiaozhi_app_start();
        return;
    }
    if (!s_app_active) return;

    // 对话回顾:长按上键进入/退出翻看。必须放在下面的 CLICK 过滤之前,
    // 否则 LONG 事件会被直接丢掉。这条路径只碰 UI(内部加锁),不依赖协议。
    if (event == BTN_EVT_LONG && btn == BSP_BTN_UP) {
        xiaozhi::ui_history_toggle();
        return;
    }
    // 翻看历史时不响应音量/说话键,避免看着旧对话却把当前一轮切掉
    if (xiaozhi::ui_history_active()) {
        if (event != BTN_EVT_CLICK) return;
        if (btn == BSP_BTN_UP) xiaozhi::ui_history_move(1);        // 往更早翻
        else if (btn == BSP_BTN_DOWN) xiaozhi::ui_history_move(-1); // 往更新翻
        else if (btn == BSP_BTN_OK) xiaozhi::ui_history_toggle();   // 退出回实时
        return;
    }

    // 协议单例还没构造好之前不碰它：按键任务只有 3072 字节栈，而构造 Protocol
    // 会走 NVS 写入（SPI-Flash 擦写）这条很深的调用链。
    if (!s_protocol_ready) return;
    if (event != BTN_EVT_CLICK) return;

    if (btn == BSP_BTN_OK) {
        post_cmd(Cmd::ToggleListen);
    } else if (btn == BSP_BTN_UP) {
        post_cmd(Cmd::VolUp);
    } else if (btn == BSP_BTN_DOWN) {
        post_cmd(Cmd::VolDown);
    }
}

const passport_app_t g_xiaozhi_app = {
    .id = APP_ID_XIAOZHI,
    .name = "小智 AI",
    .en_name = "XIAOZHI",
    .desc = PASSPORT_TR("与小智连续语音对话\n联网使用，自动断句", "與小智連續語音對話\n連網使用，自動斷句"),
    .tag = PASSPORT_TR("直连", "直連"),
    .theme_color = 0x38BDF8,
    .init = xiaozhi_app_init,
    .start = xiaozhi_app_start,
    .stop = xiaozhi_app_stop,
    .on_key = xiaozhi_app_on_key,
    .prepare_stop = xiaozhi_app_prepare_stop,
    .key = "xiaozhi", .in_launcher = true, .openable = true, .toggleable = true,
    .streaming = true, .heap_largest_kb = 16, .heap_free_kb = 64,
};
