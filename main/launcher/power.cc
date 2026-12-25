#include "launcher/power.h"

#include "companion_bg_mic.h"
#include "launcher/app_registry.h"
#include "launcher/alert_volume.h"
#include "launcher/battery_guard.h"
#include "launcher/settings.h"
#include "launcher/system_overlay.h"
#include "apps/reminders/reminder_service.h"
#include "ui_sfx.h"
#include "bsp_audio.h"
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_pins.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <algorithm>
#include "app_locale.h"

namespace {

constexpr char kTag[] = "power";
constexpr gpio_num_t kWakePin = GPIO_NUM_0;  // shared button ADC node
constexpr uint16_t kButtonRanges[BSP_BTN_COUNT][2] = BSP_BTN_MV_TABLE;
bool s_hold_hint;

void wake_pin_input() {
    const gpio_config_t pin = {
        .pin_bit_mask = 1ULL << kWakePin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,  // external 10k pull-up
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&pin);
}

static constexpr gpio_num_t panel_pins[] = {
    gpio_num_t(BSP_LCD_CS), gpio_num_t(BSP_LCD_SCLK),
    gpio_num_t(BSP_LCD_MOSI), gpio_num_t(BSP_LCD_DC),
};

void park_panel(bool hold) {
    for (auto pin : panel_pins) {
        gpio_config_t cfg{};
        cfg.pin_bit_mask = 1ULL << pin;
        cfg.mode = GPIO_MODE_OUTPUT;
        gpio_config(&cfg);
        gpio_set_level(pin, pin == BSP_LCD_CS);
        if (hold) gpio_hold_en(pin);
        else gpio_hold_dis(pin);
    }
}

[[noreturn]] void sleep_now() {
    // LEDC stops in deep sleep and the pin would float; a floating backlight
    // pin lights the LED. Hold it low; app_main releases the hold at boot.
    const gpio_config_t bl = {
        .pin_bit_mask = 1ULL << BSP_LCD_BL,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&bl);
    gpio_set_level((gpio_num_t)BSP_LCD_BL, 0);
    gpio_hold_en((gpio_num_t)BSP_LCD_BL);
    park_panel(true);
    gpio_deep_sleep_hold_en();
    wake_pin_input();
    esp_deep_sleep_enable_gpio_wakeup(1ULL << kWakePin, ESP_GPIO_WAKEUP_GPIO_LOW);
    esp_deep_sleep_start();
}

void show_notice(const char *text, uint32_t ms) {
    if (bsp_lvgl_lock(500)) {
        app_registry_wake_for_notice();
        bsp_lvgl_unlock();
    }
    system_overlay_show(text, ms);
}

}  // namespace

void power_boot_check(void) {
    gpio_deep_sleep_hold_dis();
    park_panel(false);
    if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_GPIO) return;
    wake_pin_input();
    // Boot already took ~0.3 s of the hold; ask for another 0.8 s.
    for (int i = 0; i < 40; ++i) {
        if (gpio_get_level(kWakePin)) {
            ESP_LOGI(kTag, "Wake key released early; back to sleep");
            sleep_now();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_LOGI(kTag, "Powered on by UP key");
}

void power_off(const char *message) {
    ESP_LOGW(kTag, "Power off: %s", message ? message : "(silent)");
    // Before muting: the setting, not the 0 below. The sleep timers power off
    // silently from 2 KiB tasks, too small for an NVS commit; they lose at most
    // a volume change made in the last 1.5 s.
    if (message) settings_flush_pending();
    bsp_audio_set_master_volume(0);
    // Alarms ignore master volume; stop any ringing before shutting down.
    bg_mic_stop(false);
    reminders::dismiss_for_navigation();
    ui_sfx_cancel_alarm();
    if (message) {
        show_notice(message, 0);
        vTaskDelay(pdMS_TO_TICKS(1800));
    }
    esp_wifi_stop();
    // Wait for the shared button node to return high before arming wakeup.
    for (int released = 0, waited = 0; released < 5 && waited < 500; ++waited) {
        released = bsp_button_read_mv() < kButtonRanges[BSP_BTN_COUNT - 1][1] ? 0 : released + 1;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    // Terminal handoff: no other task may wake the gauge, restart the codec
    // or flush a frame after its bus is parked.
    if (bsp_battery_prepare_sleep() != ESP_OK) ESP_LOGW(kTag, "Gauge suspend unconfirmed");
    bsp_audio_prepare_sleep();
    gpio_config_t idle{};
    idle.mode = GPIO_MODE_INPUT;
    idle.pin_bit_mask = (1ULL << BSP_I2S_MCLK) | (1ULL << BSP_I2S_BCLK) |
                        (1ULL << BSP_I2S_WS) | (1ULL << BSP_I2S_DOUT) |
                        (1ULL << BSP_I2S_DIN) | (1ULL << BSP_I2C_SDA) | (1ULL << BSP_I2C_SCL);
    gpio_config(&idle);
    if (!bsp_lvgl_lock(1500)) esp_restart();
    bsp_display_backlight(0);
    bsp_display_power(false);
    vTaskDelay(pdMS_TO_TICKS(120));
    sleep_now();
}

// Which warnings were already shown this discharge. Kept in RTC memory so a
// soft restart (clean heap launch, crash) or power-off/on does not repeat
// them; only charging back to BATTERY_REARM_SOC re-arms them.
namespace {
struct SavedBatteryWarnings {
    uint32_t magic;
    uint8_t warned, critical_warned, check;
};
constexpr uint32_t kBatteryWarnMagic = 0x42415457;  // "BATW"
RTC_NOINIT_ATTR SavedBatteryWarnings s_saved_warnings;

uint8_t warnings_check(const SavedBatteryWarnings &s) {
    return static_cast<uint8_t>(0xA5 ^ s.warned ^ (s.critical_warned << 1));
}
}  // namespace

bool power_battery_tick(void) {
    static battery_guard_t guard;
    static bool restored;
    if (!restored) {
        restored = true;
        const SavedBatteryWarnings &s = s_saved_warnings;
        if (s.magic == kBatteryWarnMagic && s.warned <= 1 && s.critical_warned <= 1 && s.check == warnings_check(s)) {
            guard.warned = s.warned;
            guard.critical_warned = s.critical_warned;
        }
    }
    const int soc = bsp_battery_soc();
    const bool was_low = guard.warned;
    const battery_action_t action = battery_guard_step(&guard, soc, bsp_battery_mv());
    // Charged again: undo the session-only dimming. Never lowers a brighter
    // level, so the two-minute outdoor boost is left alone.
    if (was_low && !guard.warned && bsp_display_get_master_brightness() < settings_get_brightness())
        bsp_display_set_master_brightness(settings_get_brightness());
    if (s_saved_warnings.magic != kBatteryWarnMagic || s_saved_warnings.warned != guard.warned ||
        s_saved_warnings.critical_warned != guard.critical_warned) {
        s_saved_warnings.magic = kBatteryWarnMagic;
        s_saved_warnings.warned = guard.warned;
        s_saved_warnings.critical_warned = guard.critical_warned;
        s_saved_warnings.check = warnings_check(s_saved_warnings);
    }
    switch (action) {
        case BATTERY_WARN:
        case BATTERY_CRITICAL: {
            const bool critical = soc <= BATTERY_CRITICAL_SOC;
            ESP_LOGW(kTag, "Low battery: %d%%", soc);
            // Session-only dimming; the saved brightness returns once charged to BATTERY_REARM_SOC.
            bsp_display_set_master_brightness(battery_brightness(soc, bsp_display_get_master_brightness()));
            // Silent by user request (2026-11-21): on-screen notice and dimming only, no beep.
            // The notice card fits 10 glyphs per line (172 px of 16 px glyphs).
            show_notice(critical ? PASSPORT_TR("电量低于 5%\n即将关机，请立即充电", "電量低於 5%\n即將關機，請立即充電")
                                 : PASSPORT_TR("电量低于 10%\n已调暗屏幕，请充电", "電量低於 10%\n已調暗螢幕，請充電"), 4000);
            return false;
        }
        case BATTERY_SHUTDOWN:
            ESP_LOGW(kTag, "Battery empty: %d%% %dmV", soc, bsp_battery_mv());
            return true;
        default:
            return false;
    }
}

void power_hold(uint8_t stage) {
    switch (stage) {
        case 0:
            if (s_hold_hint) system_overlay_hide();
            s_hold_hint = false;
            break;
        case 1:
            s_hold_hint = true;
            show_notice(PASSPORT_TR("继续按住关机\n松开取消", "繼續按住關機\n放開取消"), 0);
            break;
        case 2:
            power_off(PASSPORT_TR("已关机\n按住上键 1 秒开机", "已關機\n按住上鍵 1 秒開機"));
        default:
            power_off(PASSPORT_TR("电量耗尽，已关机\n充电后按住上键开机", "電量耗盡，已關機\n充電後按住上鍵開機"));
    }
}
