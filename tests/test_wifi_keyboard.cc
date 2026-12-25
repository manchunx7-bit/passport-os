// Key tables, then the shipped picker driven through its three buttons.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include "../main/launcher/wifi_picker.cc"

using namespace passport::wifi_keyboard;

enum class View { None, List, Keyboard, Connecting, Success, Saved, Delete };
static struct { View view; WifiKeyboardPage keyboard; std::size_t selected; std::string password; const char *error; } ui;
bool radio_ui_init() { return true; }
void radio_ui_deinit() { ui.view = View::None; }
void radio_ui_show_wifi_list(const WifiNetworkView *, std::size_t, std::size_t, bool, const char *, bool) { ui.view = View::List; }
void radio_ui_show_wifi_keyboard(const char *, const char *password, std::size_t length, WifiKeyboardPage page,
                                 std::size_t selected, const char *status) {
    assert(selected < radio_ui_wifi_key_count(page) && std::strlen(password) == length);
    ui = {View::Keyboard, page, selected, password, status};
}
void radio_ui_show_wifi_connecting(const char *, const char *) { ui.view = View::Connecting; }
void radio_ui_show_wifi_success(const char *) { ui.view = View::Success; }
void radio_ui_show_saved_wifi(const char *const *, std::size_t, std::size_t) { ui.view = View::Saved; }
void radio_ui_show_wifi_delete_confirm(const char *, std::size_t) { ui.view = View::Delete; }
const char *radio_ui_wifi_key(WifiKeyboardPage p, std::size_t i) { return key(p, i); }
std::size_t radio_ui_wifi_key_count(WifiKeyboardPage p) { return page(p).count; }

static const auto kPages = {WifiKeyboardPage::Lower, WifiKeyboardPage::Upper,
                            WifiKeyboardPage::Symbols, WifiKeyboardPage::MoreSymbols};

static void test_tables() {
    bool available[127]{};
    for (auto p : kPages) {
        const auto keys = page(p);
        assert(keys.count <= 35 && keys.count - kControls <= 30); // five rows above the controls
        for (std::size_t i = 0; i < keys.count; i++) {
            const bool is_control = i >= keys.count - kControls;
            const char *value = key(p, i);
            assert(is_control == (std::strlen(value) > 1 || !std::strcmp(value, " ")));
            if (std::strlen(value) == 1) available[(unsigned char)value[0]] = true;
        }
        assert(!std::strcmp(key(p, control(p, Control::Space)), " "));
        assert(!std::strcmp(key(p, control(p, Control::Connect)), "GO"));
        assert(!std::strcmp(key(p, control(p, Control::Delete)), "DEL"));
        const bool letters = p == WifiKeyboardPage::Lower || p == WifiKeyboardPage::Upper;
        // One UP from the first character always toggles letters and digits.
        assert(!std::strcmp(key(p, keys.count - 1), letters ? "123" : "abc"));
        assert(control(p, Control::Mode) == keys.count - 1);
        assert(!*key(p, keys.count));
    }
    for (int c = 32; c <= 126; c++) assert(available[c]);

    char out[6];
    mask(out, "", 0); assert(!std::strcmp(out, ""));
    mask(out, "a", 1); assert(!std::strcmp(out, "a"));
    mask(out, "abc", 3); assert(!std::strcmp(out, "**c"));
    mask(out, "ab ", 3); assert(!std::strcmp(out, "***"));
    mask(out, "abcdefgh", 8); assert(!std::strcmp(out, "****h"));
}

static void press(uint8_t btn) {
    for (auto e : {BTN_EVT_PRESS, BTN_EVT_CLICK, BTN_EVT_RELEASE}) wifi_picker_key(btn, e);
}
static void go_to(const char *want) {
    for (std::size_t i = 0; std::strcmp(key(ui.keyboard, ui.selected), want); ++i) {
        assert(i < 35);
        press(BSP_BTN_DOWN);
    }
}
static void tap(const char *want) { go_to(want); press(BSP_BTN_OK); }
static void run_connect(bool ok, int reason) {
    wifi.ok = ok; wifi.reason = reason;
    tap("GO");
    assert(ui.view == View::Connecting && wifi_picker_busy() && !wifi_picker_typing());
    mock_run_task();
    s_picker->timer->callback(s_picker->timer);
}

int main() {
    test_tables();

    assert(wifi_picker_open() && !wifi_picker_typing());
    press(BSP_BTN_DOWN); press(BSP_BTN_OK);
    assert(ui.view == View::Keyboard && wifi_picker_typing());

    // Reported failure: to digits and back again, without passing Connect.
    press(BSP_BTN_UP); press(BSP_BTN_OK);
    assert(ui.keyboard == WifiKeyboardPage::Symbols && !std::strcmp(key(ui.keyboard, ui.selected), "abc"));
    press(BSP_BTN_DOWN); assert(!std::strcmp(key(ui.keyboard, ui.selected), "0"));
    press(BSP_BTN_OK); assert(ui.password == "0");
    press(BSP_BTN_UP); press(BSP_BTN_OK);
    assert(ui.keyboard == WifiKeyboardPage::Lower && ui.password == "0");
    // Every page switch is undone by pressing OK again.
    for (const char *toggle : {"123", "ABC"}) {
        go_to(toggle); const auto at = ui.selected;
        press(BSP_BTN_OK); assert(ui.keyboard != WifiKeyboardPage::Lower);
        press(BSP_BTN_OK); assert(ui.keyboard == WifiKeyboardPage::Lower && ui.selected == at);
    }
    tap("DEL"); assert(ui.password.empty());
    press(BSP_BTN_OK); assert(ui.view == View::Keyboard && ui.password.empty());

    // Mixed password across all four pages; short ones never start connecting.
    for (const char *k : {"a", "ABC", "B", "123", "7", "7", "#+=", "~", "abc"}) tap(k);
    assert(ui.password == "aB77~");
    tap("GO"); assert(ui.view == View::Keyboard && ui.error && !wifi_picker_busy());
    press(BSP_BTN_DOWN); assert(!ui.error); // hints come back on the next key

    // Holding moves the focus, keeps the password, and stops on release.
    go_to("a");
    wifi_picker_key(BSP_BTN_DOWN, BTN_EVT_PRESS);
    wifi_picker_key(BSP_BTN_DOWN, BTN_EVT_LONG);
    auto *hold = s_picker->hold;
    assert(ui.selected == 1 && !hold->paused);
    for (int i = 0; i < 5; ++i) hold->callback(hold);
    assert(ui.selected == 6);
    wifi_picker_key(BSP_BTN_DOWN, BTN_EVT_LONG_UP);
    wifi_picker_key(BSP_BTN_DOWN, BTN_EVT_RELEASE);
    assert(hold->paused && ui.selected == 6 && ui.view == View::Keyboard && ui.password == "aB77~");
    wifi_picker_key(BSP_BTN_UP, BTN_EVT_LONG);
    assert(ui.selected == 5);
    for (int i = 0; i < 200; ++i) if (!hold->paused) hold->callback(hold);
    assert(hold->paused && ui.selected == 6); // a lost release stops after one lap

    // Failures keep the password and focus the key that fixes them.
    for (const char *k : {"x", "y", "z"}) tap(k);
    run_connect(false, WIFI_REASON_AUTH_FAIL);
    assert(wifi.password == "aB77~xyz" && ui.password == wifi.password && ui.error);
    assert(!std::strcmp(key(ui.keyboard, ui.selected), "DEL"));
    run_connect(false, WIFI_REASON_NO_AP_FOUND);
    assert(!std::strcmp(key(ui.keyboard, ui.selected), "GO") && ui.password == "aB77~xyz");

    go_to("a");
    while (ui.password.size() < 63) press(BSP_BTN_OK);
    press(BSP_BTN_OK); assert(ui.password.size() == 63 && ui.error);

    run_connect(true, 0);
    assert(ui.view == View::Success && s_picker->password.empty() && !wifi_picker_typing());
    press(BSP_BTN_OK); assert(!wifi_picker_active());

    // Long OK is the only way back to the list, and holding stays scoped to typing.
    assert(wifi_picker_open());
    press(BSP_BTN_DOWN); press(BSP_BTN_OK); tap("a");
    wifi_picker_key(BSP_BTN_DOWN, BTN_EVT_LONG);
    wifi_picker_back();
    assert(ui.view == View::List && !wifi_picker_typing() && s_picker->password.empty());
    s_picker->hold->callback(s_picker->hold);
    assert(ui.view == View::List && s_picker->hold->paused);
    wifi_picker_back(); assert(!wifi_picker_active() && mock_timers == 0);
    puts("Wi-Fi keyboard: 95 ASCII keys, letters/digits round trip, hold-to-move, errors, retries PASS");
}
