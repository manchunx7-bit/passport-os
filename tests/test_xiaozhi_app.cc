#include "mock_platform.h"
#define private public
#include "apps/xiaozhi/xiaozhi_audio.h"
#include "apps/xiaozhi/xiaozhi_protocol.h"
#undef private
#include "../main/apps/xiaozhi/app_xiaozhi.cc"

const char *const kNsXiaozhi="xiaozhi", *const kNsWebsocket="websocket";
std::string store_get_string(const char *,const char *,const char *v) {return v;}
int store_get_int(const char *,const char *,int v) {return v;}
bool store_set_string(const char *,const char *,const std::string &) {return true;}
bool store_set_int(const char *,const char *,int) {return true;}
bool store_erase(const char *,const char *) {return true;}
static int aborts=0,listen_starts=0,record_starts=0,keep_awakes=0;
extern "C" void app_registry_keep_awake(void){++keep_awakes;}
static bool abort_send_ok=true;
static int connection_reads=0;
static bool socket_alive=true;
static int connection_starts=0;
static bool session_allocation_ok=true;
static bool audio_init_ok=true;
static int stop_requests=0;
static bool idle_ui_saw_playback=false;
static std::string status;
namespace xiaozhi {
Protocol::Protocol() {}
Protocol::~Protocol() {}
bool Protocol::IsConnected() const {++connection_reads;return client_!=nullptr && socket_alive;}
bool Protocol::Start(const std::string &,const std::string &,int) {++connection_starts;client_=reinterpret_cast<void *>(1);needs_restart_=false;hello_ok_=false;state_=State::Connecting;return true;}
void Protocol::Stop() {client_=nullptr;hello_ok_=false;state_=State::Disconnected;needs_restart_=true;}
void Protocol::SetState(State s) {state_=s;}
bool Protocol::PopCriticalEvent(Event *) {return false;}
bool Protocol::ProcessMcp() {return false;}
bool Protocol::TriggerStartListen() {++listen_starts;state_=State::Listening;return true;}
bool Protocol::TriggerAbort() {++aborts;if (!abort_send_ok) return false;state_=State::Idle;return true;}
bool Protocol::SendAudio(const uint8_t *,size_t) {return true;}
AudioService::AudioService() {}
AudioService::~AudioService() {}
AudioService &AudioService::GetInstance() {static AudioService a;return a;}
void AudioService::RequestStop() {++stop_requests;}
esp_err_t AudioService::Init() {return audio_init_ok?ESP_OK:ESP_ERR_NO_MEM;}
bool AudioService::Deinit() {return true;}
bool AudioService::PrepareSessionResources() {return session_allocation_ok;}
bool AudioService::ReleaseSessionResources() {return true;}
bool AudioService::StartRecording() {++record_starts;is_recording_=true;return true;}
void AudioService::StopRecording() {is_recording_=false;}
bool AudioService::StartPlayback() {is_playing_=true;return true;}
void AudioService::StopPlayback() {is_playing_=false;}
void AudioService::AbortPlayback() {is_playing_=false;}
bool AudioService::PopEncodedFrame(uint8_t *,size_t,size_t *) {return false;}
bool AudioService::HasPendingPlayback() const {return false;}
void AudioService::SetPlaybackSampleRate(int) {}
OtaOutcome ota_fetch_config() {OtaOutcome r;r.result=OtaResult::Ok;r.url="wss://mock";return r;}
void ui_init() {} void ui_show() {} void ui_hide() {}
void ui_set_state(State state) {if(state==State::Idle)idle_ui_saw_playback=AudioService::GetInstance().IsPlaying();}
void ui_set_emotion(const char *) {} void ui_set_status_text(const std::string &s) {status=s;}
void ui_set_user_text(const std::string &) {} void ui_set_ai_text(const std::string &) {}
void ui_set_hint(const std::string &) {} void ui_clear_text() {} void ui_set_volume(unsigned) {}
}

static void connected(bool ready) {
    proto().client_=reinterpret_cast<void *>(1);proto().hello_ok_=true;
    proto().needs_restart_=false;socket_alive=true;s_listen_after_connect=XZ_LISTEN_NONE;
    s_session_ready=ready;s_audio_ready=true;s_retry_reason.clear();
    s_reconnect_at_ms=0;s_next_connect_attempt_ms=0;s_reconnect_delay_ms=kReconnectDelayMs;
}
int main() {
    s_cmd_q=xQueueCreateStatic(kCmdQueueDepth,sizeof(Cmd),s_cmd_items,&s_cmd_queue_storage);
    s_app_active=true;s_stop_requested=false;
    s_cur_state=State::Speaking;xiaozhi::AudioService::GetInstance().is_playing_=true;
    on_state_changed(State::Idle);assert(!idle_ui_saw_playback);
    // Voice activity and captions must leave the launcher's key-based
    // display timeout alone, even during a continuous conversation.
    connected(true);proto().SetState(State::Listening);on_state_changed(State::Listening);
    mock_time+=15000;tick();assert(keep_awakes==0);
    handle_proto_event(Event{EvType::UserText,State::Listening,"question"});
    assert(keep_awakes==0);
    proto().SetState(State::Thinking);on_state_changed(State::Thinking);
    mock_time+=1000;proto().SetState(State::Speaking);on_state_changed(State::Speaking);
    assert(s_thinking_since_ms==0);
    // Ten minutes of actual controller tick calls with audio progress must not
    // hit the old 25-second or 90-second absolute reply deadline.
    for(int i=0;i<30;++i) {
        handle_proto_event(Event{EvType::AiSentence,State::Speaking,"next sentence"});
        mock_time+=20000;xiaozhi::AudioService::GetInstance().playback_progress_.fetch_add(1);tick();
        assert(keep_awakes==0 && aborts==0 && xiaozhi::AudioService::GetInstance().IsPlaying());
    }
    mock_time+=30001;tick();assert(aborts==1);
    connected(true);proto().SetState(State::Thinking);on_state_changed(State::Thinking);
    mock_time+=25001;tick();assert(aborts==1);
    mock_time+=25000;tick();assert(aborts==2);
    // A stale thinking timestamp cannot abort an already-Speaking protocol,
    // even before the controller has processed the state transition.
    connected(true);proto().SetState(State::Speaking);s_thinking_since_ms=mock_time-30000;
    s_speaking_since_ms=mock_time;tick();assert(aborts==2);

    // Thinking leaves the screen timeout alone. OK still stops the turn.
    connected(true);proto().SetState(State::Thinking);on_state_changed(State::Thinking);
    {const int before=aborts;tick();assert(keep_awakes==0);
     handle_cmd(Cmd::ToggleListen);assert(aborts==before+1 && proto().GetState()==State::Idle);}

    connected(false);do_start_listen();assert(record_starts==0 && listen_starts==0);
    connected(true);proto().hello_ok_=false;do_start_listen();assert(record_starts==0);
    connected(true);proto().SetState(State::Idle);do_start_listen();assert(record_starts==1);
    const Event hello{EvType::HelloOk,State::Idle,{}};
    session_allocation_ok=false;handle_proto_event(hello);
    assert(!s_session_ready && s_audio_recovery_required && s_reconnect_at_ms>mock_time);
    on_state_changed(proto().GetState());assert(status=="音频内存不足，自动重试");
    do_start_listen();assert(record_starts==1);
    session_allocation_ok=true;connected(false);handle_proto_event(hello);
    assert(s_session_ready);
    xQueueReset(s_cmd_q);s_app_active=true;s_protocol_ready=true;
    const int input_reads=connection_reads;
    xiaozhi_app_on_key(BSP_BTN_OK,BTN_EVT_CLICK,0);
    assert(connection_reads==input_reads); // input never reads a mutable WS handle
    Cmd button;assert(xQueueReceive(s_cmd_q,&button,0));assert(button==Cmd::ToggleListen);
    post_cmd(Cmd::Stop);assert(s_stop_requested && stop_requests==1);
    xQueueReset(s_cmd_q);s_stop_requested=false;

    // Exercise the first do_connect allocation failure, the scheduled retry,
    // and eventual success through the production command handler.
    proto().Stop();s_audio_ready=false;s_session_ready=false;
    s_audio_recovery_required=false;s_connect_failures=0;
    s_cfg_valid=true;s_cfg_fetched_ms=mock_time;s_cfg_url="wss://mock";
    audio_init_ok=false;do_connect();
    assert(!s_audio_ready && !s_session_ready);
    assert(status=="音频启动失败，自动重试" && s_reconnect_at_ms>mock_time);
    audio_init_ok=true;mock_time=s_reconnect_at_ms+1;tick();
    Cmd retry;assert(xQueueReceive(s_cmd_q,&retry,0));assert(retry==Cmd::Connect);
    handle_cmd(retry);assert(s_audio_ready && s_connect_pending && proto().IsConnected());
    proto().hello_ok_=true;handle_proto_event(hello);assert(s_session_ready);

    // Server idle shutdown leaves a handle but no running socket. User OK
    // must rebuild immediately, then start recording once the new hello and
    // audio resources are ready, without leaving/reopening the application.
    connected(true);proto().needs_restart_=true;proto().hello_ok_=false;
    proto().SetState(State::Disconnected);socket_alive=false;s_connect_failures=0;
    s_cfg_valid=true;s_cfg_fetched_ms=mock_time;s_cfg_url="wss://mock";
    const int starts_before=connection_starts, recordings_before=record_starts;
    handle_proto_event(Event{EvType::Disconnected,State::Disconnected,{}});
    handle_cmd(Cmd::ToggleListen);
    assert(connection_starts==starts_before+1 && s_listen_after_connect);
    assert(record_starts==recordings_before && !s_session_ready);
    // Repeated presses while the SDK is reconnecting retain one wake request.
    handle_cmd(Cmd::ToggleListen);assert(connection_starts==starts_before+1);
    socket_alive=true;proto().hello_ok_=true;proto().SetState(State::Idle);
    handle_proto_event(hello);
    assert(record_starts==recordings_before+1 && !s_listen_after_connect);
    handle_proto_event(hello);assert(record_starts==recordings_before+1);

    // Background reconnection must stay silent until the user asks to talk.
    connected(true);proto().needs_restart_=true;proto().hello_ok_=false;socket_alive=false;
    handle_proto_event(Event{EvType::Disconnected,State::Disconnected,{}});
    do_connect();socket_alive=true;proto().hello_ok_=true;proto().SetState(State::Idle);
    handle_proto_event(hello);assert(record_starts==recordings_before+1);
    // goodbye can arrive before TCP closes; a live socket must still be retired.
    connected(true);proto().needs_restart_=true;proto().hello_ok_=false;
    const int before_goodbye=connection_starts;
    handle_cmd(Cmd::ToggleListen);assert(connection_starts==before_goodbye+1);
    assert(s_listen_after_connect && record_starts==recordings_before+1);
    // A resource failure after hello cannot start the microphone.
    session_allocation_ok=false;proto().hello_ok_=true;proto().SetState(State::Idle);
    handle_proto_event(hello);assert(record_starts==recordings_before+1);
    session_allocation_ok=true;
    // A press made while the server is unreachable expires: a much later
    // successful backoff retry must not open the microphone on its own.
    connected(true);proto().needs_restart_=true;proto().hello_ok_=false;
    proto().SetState(State::Disconnected);socket_alive=false;
    {
        const int recs=record_starts;
        handle_proto_event(Event{EvType::Disconnected,State::Disconnected,{}});
        handle_cmd(Cmd::ToggleListen);assert(s_listen_after_connect);
        mock_time+=29000;tick();assert(s_listen_after_connect);  // still a live request
        mock_time+=1001;tick();assert(!s_listen_after_connect);
        socket_alive=true;proto().hello_ok_=true;proto().SetState(State::Idle);
        handle_proto_event(hello);assert(record_starts==recs);
    }
    do_stop_app();assert(!s_listen_after_connect);

    // The official server closes an idle session after ~70 s. That waits for
    // the user instead of reconnecting forever; stale error events and hours
    // of ticks stay quiet. OK reconnects and listens after the new hello.
    {
        xQueueReset(s_cmd_q);s_connect_failures=0;
        connected(true);proto().SetState(State::Idle);on_state_changed(State::Idle);
        proto().needs_restart_=true;proto().hello_ok_=false;socket_alive=false;
        proto().SetState(State::Disconnected);
        const int starts=connection_starts,recs=record_starts;
        handle_proto_event(Event{EvType::Disconnected,State::Disconnected,{}});
        assert(s_standby==Standby::Idle && status=="待命 · 确定说话");
        assert(!proto().HasClient() && s_reconnect_at_ms==0 && !s_session_ready);
        handle_proto_event(Event{EvType::SocketError,State::Error,{}});
        assert(s_standby==Standby::Idle && s_reconnect_at_ms==0 && s_connect_failures==0);
        on_state_changed(State::Disconnected);assert(status=="待命 · 确定说话");
        for(int i=0;i<200;++i){mock_time+=60000;tick();}
        Cmd none{};assert(xQueueReceive(s_cmd_q,&none,0)!=pdTRUE && connection_starts==starts);
        s_cfg_valid=true;s_cfg_fetched_ms=mock_time;s_cfg_url="wss://mock";
        handle_cmd(Cmd::ToggleListen);
        assert(connection_starts==starts+1 && s_standby==Standby::Off && s_listen_after_connect);
        socket_alive=true;proto().hello_ok_=true;proto().SetState(State::Idle);
        handle_proto_event(hello);assert(s_session_ready && record_starts==recs+1);
        // A drop in the middle of a reply says so and still waits for the user.
        proto().SetState(State::Speaking);on_state_changed(State::Speaking);socket_alive=false;
        handle_proto_event(Event{EvType::SocketError,State::Error,{}});
        assert(s_standby==Standby::Interrupted && status=="连接中断 · 确定重连");
        assert(s_reconnect_at_ms==0 && !proto().HasClient());
        // A failure before hello is a connection attempt and keeps the backoff.
        do_connect();assert(s_standby==Standby::Off && s_connect_pending && !s_session_ready);
        handle_proto_event(Event{EvType::SocketError,State::Error,{}});
        assert(status=="无法连接服务器" && s_reconnect_at_ms>mock_time && s_connect_failures==1);
        assert(s_standby==Standby::Off);
        // An OK pressed just before an established session closes is not swallowed.
        connected(true);proto().SetState(State::Idle);on_state_changed(State::Idle);
        s_listen_after_connect=XZ_LISTEN_CONTINUOUS;proto().needs_restart_=true;socket_alive=false;
        const int before_pending=connection_starts;
        handle_proto_event(Event{EvType::Disconnected,State::Disconnected,{}});
        assert(connection_starts==before_pending+1 && s_standby==Standby::Off && s_listen_after_connect);
        // A Connected event from a client that already closed cannot re-arm the hello timer.
        s_connect_pending=false;socket_alive=false;proto().hello_ok_=false;
        handle_proto_event(Event{EvType::Connected,State::Connecting,{}});
        assert(!s_connect_pending);
        do_stop_app();xQueueReset(s_cmd_q);
    }

    connected(true);s_reconnect_delay_ms=6000;
    for (int delay : {6000,12000,24000,48000,60000,60000}) {
        s_reconnect_at_ms=0;schedule_reconnect(kReconnectDelayMs);
        assert(s_reconnect_at_ms==mock_time+delay);
        schedule_reconnect(kReconnectDelayMs);assert(s_reconnect_at_ms==mock_time+delay);
    }
    handle_proto_event(hello);assert(s_reconnect_delay_ms==6000);
    proto().SetState(State::Listening);on_state_changed(State::Listening);
    const int before_listen_timeout=aborts;
    mock_time+=30000;tick();assert(aborts==before_listen_timeout+1);
    assert(!s_conversation_active && s_listening_since_ms==0);

    // Explicit double-click intent bypasses a full ordinary command queue,
    // waits for Hello/audio, and is idempotent throughout an active turn.
    xQueueReset(s_cmd_q);
    for(int i=0;i<kCmdQueueDepth;++i) post_cmd(Cmd::Connect);
    connected(false);proto().Stop();s_connect_failures=0;s_audio_recovery_required=false;
    s_cfg_valid=true;s_cfg_fetched_ms=mock_time;s_cfg_url="wss://mock";
    const int before_auto=record_starts,before_connect=connection_starts;
    xiaozhi_app_request_conversation(XZ_LISTEN_CONTINUOUS);process_conversation_request();
    assert(connection_starts==before_connect+1&&s_listen_after_connect);
    assert(record_starts==before_auto&&s_conversation_requested==XZ_LISTEN_NONE);
    xiaozhi_app_request_conversation(XZ_LISTEN_CONTINUOUS);process_conversation_request();
    assert(connection_starts==before_connect+1&&record_starts==before_auto);
    session_allocation_ok=false;proto().hello_ok_=true;proto().SetState(State::Idle);
    handle_proto_event(hello);assert(record_starts==before_auto&&s_listen_after_connect);
    session_allocation_ok=true;do_connect();proto().hello_ok_=true;proto().SetState(State::Idle);
    handle_proto_event(hello);assert(record_starts==before_auto+1&&!s_listen_after_connect);
    const int before_repeat_abort=aborts;
    for(State st:{State::Listening,State::Thinking,State::Speaking}){
        proto().SetState(st);xiaozhi_app_request_conversation(XZ_LISTEN_CONTINUOUS);process_conversation_request();
        assert(record_starts==before_auto+1&&aborts==before_repeat_abort);
    }
    proto().SetState(State::Idle);xiaozhi_app_request_conversation(XZ_LISTEN_CONTINUOUS);process_conversation_request();
    assert(record_starts==before_auto+2);
    xiaozhi_app_request_conversation(XZ_LISTEN_CONTINUOUS);s_control_running=true;
    xiaozhi_app_prepare_stop();assert(s_conversation_requested==XZ_LISTEN_NONE&&!s_app_active);
    s_listen_after_connect=XZ_LISTEN_CONTINUOUS;proto().SetState(State::Idle);handle_proto_event(hello);
    xiaozhi_app_request_conversation(XZ_LISTEN_CONTINUOUS);process_conversation_request();
    assert(record_starts==before_auto+2&&s_conversation_requested==XZ_LISTEN_NONE);
    do_stop_app();assert(!s_listen_after_connect);
    // Re-entry within the refresh window reuses the OTA result persisted in
    // NVS (no second HTTPS); one failed attempt with it fetches OTA again.
    assert(s_cfg_carried&&!s_cfg_valid&&s_cfg_url.empty());
    {const unsigned otas=mock_task_creations;const int starts=connection_starts;
     proto().Stop();s_stop_requested=false;s_connect_failures=0;do_connect();
     assert(mock_task_creations==otas&&connection_starts==starts+1);
     proto().Stop();s_connect_failures=1;mock_on_wait=[] {if(mock_pending_task) mock_run_task();};
     do_connect();mock_on_wait={};
     assert(mock_task_creations==otas+1&&connection_starts==starts+2&&s_cfg_valid&&!s_cfg_carried);
     // An old config is still tried first; only a failure with it refetches.
     mock_time+=kOtaRefreshMs+1;proto().Stop();do_connect();
     assert(mock_task_creations==otas+1&&connection_starts==starts+3);
     proto().Stop();s_connect_failures=1;mock_on_wait=[] {if(mock_pending_task) mock_run_task();};
     do_connect();mock_on_wait={};
     assert(mock_task_creations==otas+2&&connection_starts==starts+4&&s_cfg_valid);
     do_stop_app();assert(s_cfg_carried);}
    s_control_running=false;s_app_active=true;xQueueReset(s_cmd_q);

    // A companion start retains its mode through Hello and does not queue a
    // second listen after the reply. The physical shortcut still does.
    for (auto mode : {XZ_LISTEN_ONCE, XZ_LISTEN_CONTINUOUS}) {
        connected(false);
        xiaozhi_app_request_conversation(mode);
        process_conversation_request();
        assert(s_listen_after_connect==mode);
        proto().hello_ok_=true;
        proto().SetState(State::Idle);
        handle_proto_event(hello);
        assert(proto().GetState()==State::Listening && !s_listen_after_connect);
        on_state_changed(State::Listening);
        assert(xiaozhi::AudioService::GetInstance().IsRecording());
        proto().SetState(State::Speaking);
        on_state_changed(State::Speaking);
        assert(!xiaozhi::AudioService::GetInstance().IsRecording());
        proto().SetState(State::Idle);
        on_state_changed(State::Idle);
        Cmd follow_up{};
        const bool dequeued = xQueueReceive(s_cmd_q,&follow_up,0)==pdTRUE;
        assert(dequeued==(mode==XZ_LISTEN_CONTINUOUS));
        if (dequeued) assert(follow_up==Cmd::StartListen);
    }
    connected(true);
    proto().SetState(State::Idle);
    do_start_listen(XZ_LISTEN_ONCE);
    on_state_changed(State::Listening);
    abort_send_ok=false;
    mock_time+=kListeningTimeoutMs;
    tick();
    abort_send_ok=true;
    assert(!xiaozhi::AudioService::GetInstance().IsRecording());
    assert(proto().GetState()==State::Disconnected && !s_session_ready && s_reconnect_at_ms>mock_time);
    xQueueReset(s_cmd_q);

    // A write can time out while the socket still reports connected. End the
    // stale turn once, then reconnect even if the server sends no more events.
    for (const auto state : {State::Thinking, State::Speaking}) {
        connected(true);
        proto().SetState(state);
        on_state_changed(state);
        const int before = aborts;
        abort_send_ok = false;
        mock_time += (state == State::Thinking ? kThinkingTimeoutMs : kSpeakingStallTimeoutMs) + 1;
        tick();
        assert(proto().GetState() == State::Disconnected && !s_session_ready);
        assert(!xiaozhi::AudioService::GetInstance().IsPlaying() && s_reconnect_at_ms > mock_time);
        abort_send_ok = true;
        tick();
        mock_time = s_reconnect_at_ms + 1;
        tick();
        Cmd retry{};
        assert(aborts == before + 1 && xQueueReceive(s_cmd_q, &retry, 0) == pdTRUE);
        assert(retry == Cmd::Connect);
        s_cfg_valid = true;
        s_cfg_fetched_ms = mock_time;
        s_cfg_url = "wss://mock";
        handle_cmd(retry);
        assert(s_connect_pending && proto().IsConnected());
        proto().hello_ok_ = true;
        proto().SetState(State::Idle);
        handle_proto_event(hello);
        handle_cmd(Cmd::ToggleListen);
        assert(s_session_ready && proto().GetState() == State::Listening);
    }

    // Ending takes priority over auto-listen and works before Hello and in any turn.
    connected(false);
    xiaozhi_app_request_conversation(XZ_LISTEN_ONCE);
    process_conversation_request();
    bool can_end=false;
    assert(std::string(xiaozhi_app_conversation_status(&can_end))=="connecting" && can_end);
    xiaozhi_app_request_end_conversation();
    assert(std::string(xiaozhi_app_conversation_status(&can_end))=="ending" && !can_end);
    process_conversation_request();
    assert(s_listen_after_connect==XZ_LISTEN_NONE);
    for (const auto state : {State::Listening, State::Thinking, State::Speaking}) {
        connected(true);
        proto().SetState(State::Idle);
        do_start_listen(XZ_LISTEN_ONCE);
        proto().SetState(state);
        on_state_changed(state);
        xiaozhi_app_conversation_status(&can_end);
        assert(can_end);
        const int starts_before_end=record_starts;
        xiaozhi_app_request_end_conversation();
        process_conversation_request();
        handle_cmd(Cmd::StartListen);
        assert(record_starts==starts_before_end);
        assert(!xiaozhi::AudioService::GetInstance().IsRecording());
        assert(!xiaozhi::AudioService::GetInstance().IsPlaying());
        assert(std::string(xiaozhi_app_conversation_status(&can_end))=="idle" && !can_end);
    }

    // OTA completion, timeout/late completion, creation failure and app exit
    // all execute the production ownership code under ASan/UBSan.
    s_stop_requested=false;xiaozhi::OtaOutcome outcome;
    mock_on_wait=[] {if(mock_pending_task) mock_run_task();};
    assert(fetch_ota_config(&outcome));assert(!s_ota_job && !s_ota_worker_running);
    mock_on_wait={};const unsigned before=mock_task_creations;
    assert(!fetch_ota_config(&outcome));assert(s_ota_job && s_ota_worker_running);
    assert(!fetch_ota_config(&outcome));assert(mock_task_creations==before+1);
    mock_run_task();assert(fetch_ota_config(&outcome));assert(!s_ota_job);
    mock_task_fail=true;assert(!fetch_ota_config(&outcome));assert(!s_ota_job && !s_ota_worker_running);
    mock_task_fail=false;s_stop_requested=true;
    assert(!fetch_ota_config(&outcome));assert(s_ota_job);
    do_stop_app();assert(!s_ota_job && s_ota_worker_running);
    s_stop_requested=false;assert(!fetch_ota_config(&outcome)); // no concurrent old/new OTA
    mock_run_task();mock_on_wait=[] {if(mock_pending_task) mock_run_task();};
    assert(fetch_ota_config(&outcome));assert(!s_ota_job && !s_ota_worker_running);
    // No successor may start while the control or OTA worker still owns memory.
    s_app_active=true;s_control_running=true;s_audio_ready=false;
    assert(!xiaozhi_app_prepare_stop());assert(s_stop_requested);
    s_control_running=false;s_ota_worker_running=true;
    assert(!xiaozhi_app_prepare_stop());s_ota_worker_running=false;
    assert(xiaozhi_app_prepare_stop());
    // Failed startup remains a usable retry page, rather than a frozen old UI.
    s_ctl_task=nullptr;s_app_active=false;mock_task_fail=true;
    xiaozhi_app_start();assert(s_start_failed&&!s_control_running&&status=="启动失败，请重试");
    mock_task_fail=false;xiaozhi_app_on_key(BSP_BTN_OK,BTN_EVT_CLICK,0);
    assert(!s_start_failed&&s_control_running&&s_app_active);
    s_control_running=false;s_app_active=false;s_ctl_task=nullptr;mock_pending_task=nullptr;
    assert(s_proto_q==&s_proto_queue_storage && s_cmd_q==&s_cmd_queue_storage);
    assert(s_stopped_sem==&s_stopped_storage);
    xQueueReset(s_proto_q);xQueueReset(s_cmd_q);
    std::puts("Xiaozhi controller: long playback, readiness, allocation failure, OTA lifecycle PASS");
}
