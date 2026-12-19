"""Run the production serial producer and mixed-input dispatcher with a bounded FIFO."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[1]
source=(root/'main/main.cc').read_text()
def function(name):
    start=source.index(('bool ' if name=='companion_input_pending' else 'static void ')+name+'(')
    opening=source.index('{',start)
    depth=1;end=opening+1
    while depth:
        if source[end]=='{':depth+=1
        if source[end]=='}':depth-=1
        end+=1
    return source[start:end]
code=r'''
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
enum app_btn_event_t { BTN_EVT_CLICK, BTN_EVT_PRESS, BTN_EVT_RELEASE };
struct KeyMessage { uint8_t button;app_btn_event_t event;uint16_t mv; };
static constexpr uint8_t kSerialCommand=0xff;
static constexpr uint8_t kPowerCommand=0xfe;
static constexpr uint8_t kCompanionWake=0xfd;
static std::atomic<bool> s_companion_wake_queued{false};
static std::vector<uint8_t> power_stages;
static void power_hold(uint8_t stage){power_stages.push_back(stage);}
static bool wifi_connected;
static unsigned scans;
struct WifiManager {
    static WifiManager &GetInstance(){static WifiManager w;return w;}
    bool IsConnected() const {return wifi_connected;}
    void ScanNow(){++scans;}
};
static void *s_key_queue=nullptr;
static std::deque<KeyMessage> queue;
static int xQueuePeek(void *,KeyMessage *m,int){
    if(queue.empty())return 0;
    *m=queue.front();return 1;
}
static size_t uxQueueMessagesWaiting(void *){return queue.size();}
static std::vector<int> handled;
static std::string input;
static size_t at;
static unsigned dropped;
static bool idle, eof_mode;
static int last_delay;
struct Done {};
#define pdTRUE 1
#define pdMS_TO_TICKS(n) (n)
#define ESP_LOGW(...) (++dropped)
static int xQueueSend(void *,const KeyMessage *m,int){
    if(queue.size()==16)return 0;queue.push_back(*m);return 1;
}
static int fake_getc(FILE *){if(at==input.size()){if(eof_mode)return EOF;throw Done{};}return input[at++];}
static void vTaskDelay(int delay){last_delay=delay;throw Done{};}
static bool udp_readable;
static bool companion_api_wait_readable(int timeout){
    if(udp_readable)return true;
    last_delay=timeout;throw Done{};
}
static bool app_registry_background_idle(){return idle;}
static void handle_serial_command(int c){handled.push_back(c);}
static void app_registry_dispatch_key(uint8_t b,app_btn_event_t e,uint16_t mv){
    assert(b==0 && mv==15);handled.push_back(e==BTN_EVT_PRESS?-1:-2);
}
#define fgetc fake_getc
'''+function('companion_input_pending')+'\n'+function('key_post_wait')+'\n'+function('dispatch_input_message')+'\n'+function('serial_cmd_task')+r'''
int main(){
    assert(!companion_input_pending());
    queue.push_back({kCompanionWake,BTN_EVT_CLICK,0});
    assert(!companion_input_pending());
    queue.push_back({0,BTN_EVT_PRESS,15});
    assert(companion_input_pending() && queue.size()==2);
    queue.pop_front();
    assert(companion_input_pending() && queue.size()==1);
    input="m[]v?13";
    try{serial_cmd_task(nullptr);}catch(Done&){}
    assert(handled.empty()); // reader never executes app/UI work on its small stack
    queue.push_back({0,BTN_EVT_RELEASE,15});
    while(!queue.empty()){auto msg=queue.front();queue.pop_front();dispatch_input_message(msg);}
    assert((handled==std::vector<int>{-1,'m','[',']','v','?','1','3',-2}));
    // Offline: only the press (not the release) asks Wi-Fi to rescan.
    assert(scans==1);
    wifi_connected=true;handled.clear();
    dispatch_input_message({0,BTN_EVT_PRESS,15});dispatch_input_message({kPowerCommand,BTN_EVT_CLICK,2});
    assert(scans==1 && (handled==std::vector<int>{-1}) && (power_stages==std::vector<uint8_t>{2}));
    input=std::string(20,'v');at=0;handled.clear();
    try{serial_cmd_task(nullptr);}catch(Done&){}
    assert(queue.size()==16 && dropped==4 && handled.empty());
    // A drained nonblocking console must yield in both states. Wake restores
    // normal polling, and a burst is drained before entering the idle delay.
    eof_mode=true;
    for(bool asleep : {false,true,false}) {
        idle=asleep;queue.clear();input="v?";at=0;last_delay=0;
        try{serial_cmd_task(nullptr);}catch(Done&){}
        assert(queue.size()==2 && queue[0].mv=='v' && queue[1].mv=='?');
        assert(last_delay==(asleep?250:50));
    }
    udp_readable=true;queue.clear();input="";at=0;
    try{serial_cmd_task(nullptr);}catch(Done&){}
    assert(queue.size()==1 && queue.front().button==kCompanionWake && s_companion_wake_queued.load());
    try{serial_cmd_task(nullptr);}catch(Done&){}
    assert(queue.size()==1);
    s_companion_wake_queued=false;queue.assign(16,{0,BTN_EVT_PRESS,15});
    try{serial_cmd_task(nullptr);}catch(Done&){}
    assert(queue.size()==16 && !s_companion_wake_queued.load());
}
'''
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)/'input.cpp';p.write_text(code)
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fsanitize=address,undefined',str(p),'-o',str(p.with_suffix(''))],check=True)
    subprocess.run([str(p.with_suffix(''))],check=True)
print('Unified input: serial producer isolation, mixed FIFO order, bounded overflow, power routing, offline key rescan: PASS')

# Exercise the production readiness wait and disconnect on a real local socket.
api=(root/'main/companion_api.cc').read_text()
wait=api[api.index('bool companion_api_wait_readable('):api.index('void companion_api_poll(')]
close=api[api.index('void close_socket('):api.index('bool ensure_socket(')]
network=r'''
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
int s_sock=-1, s_avatar_next_seq=0, s_avatar_total=0;
bool s_avatar_active=false;
std::mutex s_socket_lifetime;
std::atomic<bool> in_select{false};
void home_profile_abort_avatar_upload() {}
#define pdMS_TO_TICKS(n) (n)
#define lwip_close close
void vTaskDelay(uint32_t ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
int lwip_select(int n, fd_set* read,fd_set* write,fd_set* errors,timeval* timeout){
    in_select=true;
    return select(n,read,write,errors,timeout);
}
'''+wait+close+r'''
int main(){
    int pair[2];assert(socketpair(AF_UNIX,SOCK_DGRAM,0,pair)==0);
    s_sock=pair[0];bool ready=false;
    std::thread receiver([&]{ready=companion_api_wait_readable(1000);});
    while(!in_select.load())std::this_thread::yield();
    assert(send(pair[1],"v",1,0)==1);
    receiver.join();assert(ready);
    char byte;assert(recv(s_sock,&byte,1,0)==1 && byte=='v');
    assert(!companion_api_wait_readable(1));
    in_select=false;
    std::thread waiter([&]{assert(!companion_api_wait_readable(20));});
    while(!in_select.load())std::this_thread::yield();
    close_socket();
    waiter.join();assert(s_sock==-1);
    assert(!companion_api_wait_readable(1));close(pair[1]);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)/'udp.cpp';p.write_text(network)
    subprocess.run(['c++','-std=c++17','-pthread','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p),'-o',str(p.with_suffix(''))],check=True)
    subprocess.run([str(p.with_suffix(''))],check=True)
print('Companion socket: datagram readiness, timeout, concurrent close, offline wait: PASS')
