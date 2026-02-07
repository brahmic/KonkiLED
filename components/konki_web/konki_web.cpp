/*
 * KonkiLED Web layer:
 * - Wi-Fi SoftAP
 * - LittleFS mount (partition `storage`)
 * - HTTP server:
 *   - static files + SPA fallback
 *   - /api/... endpoints (schema/state/mode/settings/action)
 *   - /api/telemetry/stream (SSE)
 *
 * Notes:
 * - HTTP POST handlers do not touch `core` directly. They create a request object
 *   and push it into `config_t::request_queue`. The app loop applies commands to `core`
 *   and completes the HTTP request via reply_ok()/reply_error().
 * - GET handlers reply from a cached snapshot updated by app loop.
 */

#include "konki_web.hpp"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#include "esp_check.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "esp_littlefs.h"

namespace konki::web {

static const char* TAG = "konki_web";

static bool s_started = false;
static config_t s_cfg = {};

static httpd_handle_t s_server = nullptr;

static SemaphoreHandle_t s_snapshot_mu = nullptr;
static snapshot_t s_snapshot = {};

static system_settings_t s_system_runtime = {}; // current (applied) system settings

// Allow only one active SSE stream to avoid resource exhaustion.
static portMUX_TYPE s_sse_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_sse_active = false;

static void system_settings_set_defaults_(system_settings_t* s)
{
    if (s == nullptr) return;
    if (s->ap_ssid[0] == '\0') {
        strncpy(s->ap_ssid, "KonkiLED", sizeof(s->ap_ssid));
        s->ap_ssid[sizeof(s->ap_ssid) - 1] = '\0';
    }
    // Passwords can be empty (open AP/STA).
    // sta_ssid empty means "no STA configured".
}

static bool system_settings_validate_(system_settings_t* s, bool* changed)
{
    if (s == nullptr) return false;
    bool local_changed = false;

    if ((int)s->wifi_mode < (int)WifiMode::Ap || (int)s->wifi_mode > (int)WifiMode::ApSta) {
        s->wifi_mode = WifiMode::Ap;
        local_changed = true;
    }

    // SSID length clamp
    s->ap_ssid[kWifiSsidMaxLen] = '\0';
    s->sta_ssid[kWifiSsidMaxLen] = '\0';
    s->ap_password[kWifiPassMaxLen] = '\0';
    s->sta_password[kWifiPassMaxLen] = '\0';

    // If AP password is set but too short, clear it (open AP)
    const size_t ap_pass_len = strnlen(s->ap_password, sizeof(s->ap_password));
    if (ap_pass_len > 0 && ap_pass_len < 8) {
        s->ap_password[0] = '\0';
        local_changed = true;
    }

    // If STA password is set but too short, clear it (open STA)
    const size_t sta_pass_len = strnlen(s->sta_password, sizeof(s->sta_password));
    if (sta_pass_len > 0 && sta_pass_len < 8) {
        s->sta_password[0] = '\0';
        local_changed = true;
    }

    system_settings_set_defaults_(s);
    if (changed) *changed = local_changed;
    return true;
}

static uint32_t uptime_ms_()
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool is_hex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static uint8_t hex_val(char c)
{
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
    if (c >= 'a' && c <= 'f') return (uint8_t)(10 + (c - 'a'));
    if (c >= 'A' && c <= 'F') return (uint8_t)(10 + (c - 'A'));
    return 0;
}

static bool parse_color_hex(const char* s, konki_rgb8_t* out)
{
    if (s == nullptr || out == nullptr) return false;
    // Format: "#RRGGBB"
    if (strlen(s) != 7 || s[0] != '#') return false;
    if (!is_hex(s[1]) || !is_hex(s[2]) || !is_hex(s[3]) || !is_hex(s[4]) || !is_hex(s[5]) || !is_hex(s[6])) {
        return false;
    }
    const uint8_t r = (uint8_t)((hex_val(s[1]) << 4) | hex_val(s[2]));
    const uint8_t g = (uint8_t)((hex_val(s[3]) << 4) | hex_val(s[4]));
    const uint8_t b = (uint8_t)((hex_val(s[5]) << 4) | hex_val(s[6]));
    out->r = r;
    out->g = g;
    out->b = b;
    return true;
}

static void color_to_hex(char out[8], const konki_rgb8_t& c)
{
    static const char* HEX = "0123456789ABCDEF";
    out[0] = '#';
    out[1] = HEX[(c.r >> 4) & 0x0F];
    out[2] = HEX[(c.r >> 0) & 0x0F];
    out[3] = HEX[(c.g >> 4) & 0x0F];
    out[4] = HEX[(c.g >> 0) & 0x0F];
    out[5] = HEX[(c.b >> 4) & 0x0F];
    out[6] = HEX[(c.b >> 0) & 0x0F];
    out[7] = '\0';
}

static const char* mode_to_name(ModeId m)
{
    switch (m) {
        case ModeId::Static: return "static";
        case ModeId::ColorCycle: return "color_cycle";
        case ModeId::Rainbow: return "wave";
        case ModeId::DynamicDirection: return "dynamic_direction";
        case ModeId::DynamicSpeed: return "dynamic_speed";
        case ModeId::DynamicBrightnessUp: return "dynamic_brightness_up";
        case ModeId::DynamicBrightnessDown: return "dynamic_brightness_down";
        default: return "wave";
    }
}

static bool name_to_mode(const char* s, ModeId* out)
{
    if (s == nullptr || out == nullptr) return false;
    if (strcmp(s, "static") == 0) { *out = ModeId::Static; return true; }
    if (strcmp(s, "color_cycle") == 0) { *out = ModeId::ColorCycle; return true; }
    if (strcmp(s, "wave") == 0) { *out = ModeId::Rainbow; return true; }
    if (strcmp(s, "rainbow") == 0) { *out = ModeId::Rainbow; return true; } // backward compatible alias
    if (strcmp(s, "dynamic_direction") == 0) { *out = ModeId::DynamicDirection; return true; }
    if (strcmp(s, "dynamic_speed") == 0) { *out = ModeId::DynamicSpeed; return true; }
    if (strcmp(s, "dynamic_brightness_up") == 0) { *out = ModeId::DynamicBrightnessUp; return true; }
    if (strcmp(s, "dynamic_brightness_down") == 0) { *out = ModeId::DynamicBrightnessDown; return true; }
    return false;
}

static const char* persist_to_str(PersistPolicy p)
{
    switch (p) {
        case PersistPolicy::Debounced: return "debounced";
        case PersistPolicy::Manual: return "manual";
        case PersistPolicy::None:
        default: return "none";
    }
}

static void snapshot_get_(snapshot_t* out)
{
    if (out == nullptr) return;
    if (s_snapshot_mu == nullptr) {
        memset(out, 0, sizeof(*out));
        return;
    }
    (void)xSemaphoreTake(s_snapshot_mu, portMAX_DELAY);
    *out = s_snapshot;
    (void)xSemaphoreGive(s_snapshot_mu);
}

void update_snapshot(const snapshot_t& snap)
{
    if (s_snapshot_mu == nullptr) {
        return;
    }
    (void)xSemaphoreTake(s_snapshot_mu, portMAX_DELAY);
    s_snapshot = snap;
    (void)xSemaphoreGive(s_snapshot_mu);
}

// ---- NVS helpers ----

static bool s_nvs_inited = false;

bool nvs_init_once()
{
    if (s_nvs_inited) {
        return true;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "nvs init: need erase (%s)", esp_err_to_name(err));
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "nvs erase failed");
        ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "nvs init failed after erase");
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs init failed: %s", esp_err_to_name(err));
        return false;
    }

    s_nvs_inited = true;
    return true;
}

static esp_err_t nvs_open_rw_(nvs_handle_t* out)
{
    if (!nvs_init_once()) return ESP_FAIL;
    return nvs_open("konki", NVS_READWRITE, out);
}

bool nvs_load_system_settings(system_settings_t* out)
{
    if (out == nullptr) return false;
    memset(out, 0, sizeof(*out));

    nvs_handle_t h = 0;
    const esp_err_t err = nvs_open_rw_(&h);
    if (err != ESP_OK) {
        return false;
    }

    // Wifi mode
    uint32_t mode = 0;
    esp_err_t r = nvs_get_u32(h, "sys_wifi_mode", &mode);
    if (r == ESP_OK) {
        out->wifi_mode = (WifiMode)mode;
    } else {
        out->wifi_mode = WifiMode::Ap;
    }

    size_t len = 0;
    len = sizeof(out->ap_ssid);
    r = nvs_get_str(h, "sys_ap_ssid", out->ap_ssid, &len);
    if (r != ESP_OK) out->ap_ssid[0] = '\0';

    len = sizeof(out->ap_password);
    r = nvs_get_str(h, "sys_ap_pass", out->ap_password, &len);
    if (r != ESP_OK) out->ap_password[0] = '\0';

    len = sizeof(out->sta_ssid);
    r = nvs_get_str(h, "sys_sta_ssid", out->sta_ssid, &len);
    if (r != ESP_OK) out->sta_ssid[0] = '\0';

    len = sizeof(out->sta_password);
    r = nvs_get_str(h, "sys_sta_pass", out->sta_password, &len);
    if (r != ESP_OK) out->sta_password[0] = '\0';

    nvs_close(h);
    (void)system_settings_validate_(out, nullptr);
    return true;
}

bool nvs_save_system_settings(const system_settings_t& s)
{
    nvs_handle_t h = 0;
    const esp_err_t err = nvs_open_rw_(&h);
    if (err != ESP_OK) {
        return false;
    }

    esp_err_t r = nvs_set_u32(h, "sys_wifi_mode", (uint32_t)s.wifi_mode);
    if (r == ESP_OK) r = nvs_set_str(h, "sys_ap_ssid", s.ap_ssid);
    if (r == ESP_OK) r = nvs_set_str(h, "sys_ap_pass", s.ap_password);
    if (r == ESP_OK) r = nvs_set_str(h, "sys_sta_ssid", s.sta_ssid);
    if (r == ESP_OK) r = nvs_set_str(h, "sys_sta_pass", s.sta_password);
    if (r == ESP_OK) {
        r = nvs_commit(h);
    }
    nvs_close(h);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "nvs save system failed: %s", esp_err_to_name(r));
        return false;
    }
    return true;
}

bool nvs_load_user_settings(user_settings_t* out)
{
    if (out == nullptr) return false;
    memset(out, 0, sizeof(*out));

    nvs_handle_t h = 0;
    const esp_err_t err = nvs_open_rw_(&h);
    if (err != ESP_OK) {
        return false;
    }

    uint32_t ver = 0;
    esp_err_t r = nvs_get_u32(h, "user_ver", &ver);
    if (r != ESP_OK || ver != kSettingsVersion) {
        nvs_close(h);
        return false;
    }

    size_t sz = 0;
    r = nvs_get_blob(h, "user_blob", nullptr, &sz);
    if (r != ESP_OK || sz != sizeof(*out)) {
        nvs_close(h);
        return false;
    }

    r = nvs_get_blob(h, "user_blob", out, &sz);
    nvs_close(h);
    return (r == ESP_OK);
}

bool nvs_save_user_settings(const user_settings_t& s)
{
    nvs_handle_t h = 0;
    const esp_err_t err = nvs_open_rw_(&h);
    if (err != ESP_OK) {
        return false;
    }

    esp_err_t r = nvs_set_u32(h, "user_ver", kSettingsVersion);
    if (r == ESP_OK) {
        r = nvs_set_blob(h, "user_blob", &s, sizeof(s));
    }
    if (r == ESP_OK) {
        r = nvs_commit(h);
    }
    nvs_close(h);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "nvs save user failed: %s", esp_err_to_name(r));
        return false;
    }
    return true;
}

// ---- Wi-Fi (SoftAP) ----

static esp_netif_t* s_ap_netif = nullptr;
static esp_netif_t* s_sta_netif = nullptr;
static bool s_wifi_started = false;

static bool s_wifi_handlers_registered = false;
static esp_timer_handle_t s_sta_reconnect_timer = nullptr;
static bool s_sta_reconnect_scheduled = false;
static uint32_t s_sta_reconnect_backoff_ms = 1000;
static portMUX_TYPE s_wifi_lock = portMUX_INITIALIZER_UNLOCKED;

// STA status for UI (schema/state).
static bool s_sta_connected = false;
static bool s_sta_connected_event = false;
static char s_sta_ip[16] = {0};
static int s_sta_rssi = 0;
static char s_sta_status[24] = "disconnected";
static char s_sta_message[96] = "not connected";

static void sta_status_set_(const char* status,
                            const char* message,
                            const char* ip,
                            int rssi,
                            bool connected,
                            bool raise_event)
{
    portENTER_CRITICAL(&s_wifi_lock);
    s_sta_connected = connected;
    if (status != nullptr) {
        strncpy(s_sta_status, status, sizeof(s_sta_status));
        s_sta_status[sizeof(s_sta_status) - 1] = '\0';
    }
    if (message != nullptr) {
        strncpy(s_sta_message, message, sizeof(s_sta_message));
        s_sta_message[sizeof(s_sta_message) - 1] = '\0';
    }
    if (ip != nullptr) {
        strncpy(s_sta_ip, ip, sizeof(s_sta_ip));
        s_sta_ip[sizeof(s_sta_ip) - 1] = '\0';
    } else {
        s_sta_ip[0] = '\0';
    }
    s_sta_rssi = rssi;
    if (raise_event) {
        s_sta_connected_event = true;
    }
    portEXIT_CRITICAL(&s_wifi_lock);
}

bool take_sta_connected_event()
{
    bool ev = false;
    portENTER_CRITICAL(&s_wifi_lock);
    ev = s_sta_connected_event;
    s_sta_connected_event = false;
    portEXIT_CRITICAL(&s_wifi_lock);
    return ev;
}

static void sta_reconnect_timer_cb_(void* arg)
{
    (void)arg;
    portENTER_CRITICAL(&s_wifi_lock);
    s_sta_reconnect_scheduled = false;
    portEXIT_CRITICAL(&s_wifi_lock);

    const esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
    }
}

static void schedule_sta_reconnect_()
{
    if (s_sta_reconnect_timer == nullptr) {
        return;
    }
    uint32_t delay_ms = 0;
    portENTER_CRITICAL(&s_wifi_lock);
    if (s_sta_reconnect_scheduled) {
        portEXIT_CRITICAL(&s_wifi_lock);
        return;
    }
    delay_ms = s_sta_reconnect_backoff_ms;
    if (delay_ms < 1000) delay_ms = 1000;
    if (delay_ms > 30000) delay_ms = 30000;
    s_sta_reconnect_scheduled = true;
    if (s_sta_reconnect_backoff_ms < 30000) {
        s_sta_reconnect_backoff_ms *= 2;
        if (s_sta_reconnect_backoff_ms > 30000) s_sta_reconnect_backoff_ms = 30000;
    }
    portEXIT_CRITICAL(&s_wifi_lock);

    const esp_err_t err = esp_timer_start_once(s_sta_reconnect_timer, (uint64_t)delay_ms * 1000ULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "sta reconnect timer start failed: %s", esp_err_to_name(err));
        portENTER_CRITICAL(&s_wifi_lock);
        s_sta_reconnect_scheduled = false;
        portEXIT_CRITICAL(&s_wifi_lock);
        return;
    }
}

static void wifi_event_handler_(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    (void)arg;
    (void)event_data;

    if (event_base == WIFI_EVENT) {
        if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            const wifi_event_sta_disconnected_t* ev = (const wifi_event_sta_disconnected_t*)event_data;
            ESP_LOGW(TAG, "STA disconnected (reason=%d)", ev ? (int)ev->reason : -1);
            {
                char msg[96];
                const int reason = ev ? (int)ev->reason : -1;
                snprintf(msg, sizeof(msg), "disconnected (reason=%d)", reason);
                sta_status_set_("disconnected", msg, nullptr, 0, /*connected=*/false, /*raise_event=*/false);
            }
            const WifiMode mode = s_system_runtime.wifi_mode;
            if ((mode == WifiMode::Sta || mode == WifiMode::ApSta) && s_system_runtime.sta_ssid[0] != '\0') {
                schedule_sta_reconnect_();
            }
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t* ev = (const ip_event_got_ip_t*)event_data;
        portENTER_CRITICAL(&s_wifi_lock);
        s_sta_reconnect_backoff_ms = 1000;
        const bool had_timer = s_sta_reconnect_scheduled;
        s_sta_reconnect_scheduled = false;
        portEXIT_CRITICAL(&s_wifi_lock);
        if (s_sta_reconnect_timer != nullptr && had_timer) {
            (void)esp_timer_stop(s_sta_reconnect_timer);
        }
        if (ev != nullptr) {
            ESP_LOGI(TAG, "STA: got ip=" IPSTR, IP2STR(&ev->ip_info.ip));
            char ip_buf[16];
            snprintf(ip_buf, sizeof(ip_buf), IPSTR, IP2STR(&ev->ip_info.ip));
            int rssi = 0;
            wifi_ap_record_t ap_info = {};
            if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
                rssi = (int)ap_info.rssi;
            }
            sta_status_set_("connected", "connected", ip_buf, rssi, /*connected=*/true, /*raise_event=*/true);
        } else {
            ESP_LOGI(TAG, "STA: got ip");
            sta_status_set_("connected", "connected", nullptr, 0, /*connected=*/true, /*raise_event=*/true);
        }
        return;
    }
}

static bool wifi_register_handlers_()
{
    if (s_wifi_handlers_registered) {
        return true;
    }

    // Register Wi-Fi and IP events (used for STA reconnect + logging).
    const esp_err_t e1 = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &wifi_event_handler_, nullptr);
    const esp_err_t e2 = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler_, nullptr);
    if (e1 != ESP_OK || e2 != ESP_OK) {
        ESP_LOGE(TAG, "wifi handlers register failed: wifi=%s ip=%s", esp_err_to_name(e1), esp_err_to_name(e2));
        return false;
    }

    // Reconnect timer (one-shot).
    esp_timer_create_args_t targs = {};
    targs.callback = &sta_reconnect_timer_cb_;
    targs.arg = nullptr;
    targs.dispatch_method = ESP_TIMER_TASK;
    targs.name = "sta_reconnect";
    const esp_err_t et = esp_timer_create(&targs, &s_sta_reconnect_timer);
    if (et != ESP_OK) {
        ESP_LOGE(TAG, "sta reconnect timer create failed: %s", esp_err_to_name(et));
        return false;
    }

    s_wifi_handlers_registered = true;
    return true;
}

static bool wifi_common_init_(bool need_ap, bool need_sta)
{
    // netif/event loop (idempotent)
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event_loop_create_default failed: %s", esp_err_to_name(err));
        return false;
    }

    if (need_ap && s_ap_netif == nullptr) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
        if (s_ap_netif == nullptr) {
            ESP_LOGE(TAG, "esp_netif_create_default_wifi_ap failed");
            return false;
        }
    }
    if (need_sta && s_sta_netif == nullptr) {
        s_sta_netif = esp_netif_create_default_wifi_sta();
        if (s_sta_netif == nullptr) {
            ESP_LOGE(TAG, "esp_netif_create_default_wifi_sta failed");
            return false;
        }
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK && err != ESP_ERR_WIFI_INIT_STATE) {
        ESP_LOGE(TAG, "esp_wifi_init failed: %s", esp_err_to_name(err));
        return false;
    }

    return wifi_register_handlers_();
}

static const char* pick_ap_ssid_(const char* default_ssid, const system_settings_t& sys)
{
    if (sys.ap_ssid[0] != '\0') {
        return sys.ap_ssid;
    }
    if (default_ssid != nullptr && default_ssid[0] != '\0') {
        return default_ssid;
    }
    return "KonkiLED";
}

static bool wifi_start_softap_(const system_settings_t& sys, const char* default_ssid)
{
    const char* ssid = pick_ap_ssid_(default_ssid, sys);

    if (!wifi_common_init_(/*need_ap=*/true, /*need_sta=*/false)) {
        return false;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));

    wifi_config_t ap_cfg = {};
    strncpy((char*)ap_cfg.ap.ssid, ssid, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid[sizeof(ap_cfg.ap.ssid) - 1] = '\0';
    ap_cfg.ap.ssid_len = (uint8_t)strlen((char*)ap_cfg.ap.ssid);
    ap_cfg.ap.channel = 1;
    ap_cfg.ap.max_connection = 4;
    if (sys.ap_password[0] != '\0') {
        strncpy((char*)ap_cfg.ap.password, sys.ap_password, sizeof(ap_cfg.ap.password));
        ap_cfg.ap.password[sizeof(ap_cfg.ap.password) - 1] = '\0';
        ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));

    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start failed: %s", esp_err_to_name(err));
        return false;
    }

    s_wifi_started = true;

    // Log IP
    esp_netif_ip_info_t ip = {};
    if (esp_netif_get_ip_info(s_ap_netif, &ip) == ESP_OK) {
    ESP_LOGI(TAG, "SoftAP: SSID='%s' ip=" IPSTR, ssid, IP2STR(&ip.ip));
    } else {
        ESP_LOGI(TAG, "SoftAP: SSID='%s'", ssid);
    }

    return true;
}

static bool wifi_start_sta_(const system_settings_t& sys)
{
    if (sys.sta_ssid[0] == '\0') {
        ESP_LOGW(TAG, "STA: ssid empty, skip");
        sta_status_set_("disconnected", "sta ssid not set", nullptr, 0, /*connected=*/false, /*raise_event=*/false);
        return false;
    }

    if (!wifi_common_init_(/*need_ap=*/false, /*need_sta=*/true)) {
        return false;
    }

    wifi_config_t sta_cfg = {};
    strncpy((char*)sta_cfg.sta.ssid, sys.sta_ssid, sizeof(sta_cfg.sta.ssid));
    sta_cfg.sta.ssid[sizeof(sta_cfg.sta.ssid) - 1] = '\0';
    strncpy((char*)sta_cfg.sta.password, sys.sta_password, sizeof(sta_cfg.sta.password));
    sta_cfg.sta.password[sizeof(sta_cfg.sta.password) - 1] = '\0';
    sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start failed: %s", esp_err_to_name(err));
        return false;
    }

    s_wifi_started = true;
    s_sta_reconnect_backoff_ms = 1000;
    s_sta_reconnect_scheduled = false;

    err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
        sta_status_set_("disconnected", "sta connect failed", nullptr, 0, /*connected=*/false, /*raise_event=*/false);
    } else {
        sta_status_set_("connecting", "connecting", nullptr, 0, /*connected=*/false, /*raise_event=*/false);
    }
    return true;
}

static bool wifi_start_apsta_(const system_settings_t& sys, const char* default_ssid)
{
    const char* ssid = pick_ap_ssid_(default_ssid, sys);

    if (!wifi_common_init_(/*need_ap=*/true, /*need_sta=*/true)) {
        return false;
    }

    wifi_config_t ap_cfg = {};
    strncpy((char*)ap_cfg.ap.ssid, ssid, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid[sizeof(ap_cfg.ap.ssid) - 1] = '\0';
    ap_cfg.ap.ssid_len = (uint8_t)strlen((char*)ap_cfg.ap.ssid);
    ap_cfg.ap.channel = 1;
    ap_cfg.ap.max_connection = 4;
    if (sys.ap_password[0] != '\0') {
        strncpy((char*)ap_cfg.ap.password, sys.ap_password, sizeof(ap_cfg.ap.password));
        ap_cfg.ap.password[sizeof(ap_cfg.ap.password) - 1] = '\0';
        ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
    }

    wifi_config_t sta_cfg = {};
    strncpy((char*)sta_cfg.sta.ssid, sys.sta_ssid, sizeof(sta_cfg.sta.ssid));
    sta_cfg.sta.ssid[sizeof(sta_cfg.sta.ssid) - 1] = '\0';
    strncpy((char*)sta_cfg.sta.password, sys.sta_password, sizeof(sta_cfg.sta.password));
    sta_cfg.sta.password[sizeof(sta_cfg.sta.password) - 1] = '\0';
    sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    if (sys.sta_ssid[0] != '\0') {
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
    }

    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start failed: %s", esp_err_to_name(err));
        return false;
    }

    s_wifi_started = true;
    s_sta_reconnect_backoff_ms = 1000;
    s_sta_reconnect_scheduled = false;

    if (sys.sta_ssid[0] != '\0') {
        err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
            sta_status_set_("disconnected", "sta connect failed", nullptr, 0, /*connected=*/false, /*raise_event=*/false);
        } else {
            sta_status_set_("connecting", "connecting", nullptr, 0, /*connected=*/false, /*raise_event=*/false);
        }
    } else {
        ESP_LOGW(TAG, "STA: ssid empty, APSTA will run AP only");
        sta_status_set_("disconnected", "sta ssid not set", nullptr, 0, /*connected=*/false, /*raise_event=*/false);
    }

    // Log AP IP
    esp_netif_ip_info_t ip = {};
    if (s_ap_netif != nullptr && esp_netif_get_ip_info(s_ap_netif, &ip) == ESP_OK) {
        ESP_LOGI(TAG, "SoftAP: SSID='%s' ip=" IPSTR, ssid, IP2STR(&ip.ip));
    } else {
        ESP_LOGI(TAG, "SoftAP: SSID='%s'", ssid);
    }
    return true;
}

void apply_system_settings(const system_settings_t& s)
{
    // Apply Wi-Fi settings: restart with new mode/credentials if needed.
    if (!s_wifi_started) {
        s_system_runtime = s;
        return;
    }

    const bool same_mode = (s_system_runtime.wifi_mode == s.wifi_mode);
    const bool same_ap = (strncmp(s_system_runtime.ap_ssid, s.ap_ssid, sizeof(s.ap_ssid)) == 0) &&
                         (strncmp(s_system_runtime.ap_password, s.ap_password, sizeof(s.ap_password)) == 0);
    const bool same_sta = (strncmp(s_system_runtime.sta_ssid, s.sta_ssid, sizeof(s.sta_ssid)) == 0) &&
                          (strncmp(s_system_runtime.sta_password, s.sta_password, sizeof(s.sta_password)) == 0);
    if (same_mode && same_ap && same_sta) {
        s_system_runtime = s;
        return;
    }

    ESP_LOGW(TAG, "Applying system settings: restarting Wi-Fi");
    (void)esp_wifi_stop();
    s_system_runtime = s;

    const WifiMode mode = s_system_runtime.wifi_mode;
    if (mode == WifiMode::Ap) {
        (void)wifi_start_softap_(s_system_runtime, s_cfg.ap_ssid_default);
    } else if (mode == WifiMode::Sta) {
        (void)wifi_start_sta_(s_system_runtime);
    } else { // ApSta
        (void)wifi_start_apsta_(s_system_runtime, s_cfg.ap_ssid_default);
    }
}

// ---- LittleFS ----

static bool s_fs_mounted = false;

static bool littlefs_mount_(const char* label, const char* base_path)
{
    if (s_fs_mounted) {
        return true;
    }

    esp_vfs_littlefs_conf_t conf = {};
    conf.base_path = base_path;
    conf.partition_label = label;
    conf.format_if_mount_failed = true;
    conf.dont_mount = false;

    const esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "littlefs mount failed: %s", esp_err_to_name(err));
        return false;
    }

    size_t total = 0, used = 0;
    if (esp_littlefs_info(label, &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "LittleFS '%s': total=%u used=%u", label, (unsigned)total, (unsigned)used);
    }

    s_fs_mounted = true;
    return true;
}

// ---- HTTP JSON helpers ----

static cJSON* json_meta_(uint32_t settings_revision)
{
    cJSON* meta = cJSON_CreateObject();
    cJSON_AddNumberToObject(meta, "uptime_ms", (double)uptime_ms_());
    cJSON_AddNullToObject(meta, "unix_ts");
    cJSON_AddBoolToObject(meta, "unix_ts_valid", 0);
    cJSON_AddNumberToObject(meta, "settings_revision", (double)settings_revision);
    return meta;
}

static esp_err_t http_send_json_(httpd_req_t* req, int http_status, cJSON* root)
{
    char* json = cJSON_PrintUnformatted(root);
    if (json == nullptr) {
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_status(req, (http_status == 200) ? HTTPD_200 : HTTPD_400);
    const esp_err_t err = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    free(json);
    return err;
}

static esp_err_t http_send_ok_(httpd_req_t* req, cJSON* data, uint32_t settings_revision)
{
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "status", "ok");
    cJSON_AddNullToObject(root, "error");
    cJSON_AddItemToObject(root, "meta", json_meta_(settings_revision));
    cJSON_AddItemToObject(root, "data", (data != nullptr) ? data : cJSON_CreateObject());

    const esp_err_t err = http_send_json_(req, 200, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t http_send_error_(httpd_req_t* req,
                                 const char* code,
                                 const char* message,
                                 uint32_t settings_revision)
{
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "status", "error");

    cJSON* err_obj = cJSON_CreateObject();
    cJSON_AddStringToObject(err_obj, "code", (code != nullptr) ? code : "ERROR");
    cJSON_AddStringToObject(err_obj, "message", (message != nullptr) ? message : "");
    cJSON_AddItemToObject(root, "error", err_obj);

    cJSON_AddItemToObject(root, "meta", json_meta_(settings_revision));
    cJSON_AddItemToObject(root, "data", cJSON_CreateObject());

    const esp_err_t err = http_send_json_(req, 400, root);
    cJSON_Delete(root);
    return err;
}

static char* http_read_body_(httpd_req_t* req, int* out_len)
{
    if (out_len != nullptr) *out_len = 0;
    if (req == nullptr || req->content_len <= 0) {
        return nullptr;
    }

    const int total = req->content_len;
    char* buf = (char*)calloc(1, (size_t)total + 1);
    if (buf == nullptr) {
        return nullptr;
    }

    int read_total = 0;
    while (read_total < total) {
        const int r = httpd_req_recv(req, buf + read_total, total - read_total);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            free(buf);
            return nullptr;
        }
        read_total += r;
    }
    buf[read_total] = '\0';
    if (out_len != nullptr) *out_len = read_total;
    return buf;
}

static void sta_status_get_(bool* connected_out,
                            char* status_out,
                            size_t status_cap,
                            char* message_out,
                            size_t message_cap,
                            char* ip_out,
                            size_t ip_cap,
                            int* rssi_out)
{
    if (connected_out) *connected_out = false;
    if (status_out && status_cap > 0) status_out[0] = '\0';
    if (message_out && message_cap > 0) message_out[0] = '\0';
    if (ip_out && ip_cap > 0) ip_out[0] = '\0';
    if (rssi_out) *rssi_out = 0;

    portENTER_CRITICAL(&s_wifi_lock);
    if (connected_out) *connected_out = s_sta_connected;
    if (status_out && status_cap > 0) {
        strncpy(status_out, s_sta_status, status_cap);
        status_out[status_cap - 1] = '\0';
    }
    if (message_out && message_cap > 0) {
        strncpy(message_out, s_sta_message, message_cap);
        message_out[message_cap - 1] = '\0';
    }
    if (ip_out && ip_cap > 0) {
        strncpy(ip_out, s_sta_ip, ip_cap);
        ip_out[ip_cap - 1] = '\0';
    }
    if (rssi_out) *rssi_out = s_sta_rssi;
    portEXIT_CRITICAL(&s_wifi_lock);
}

// ---- API: GET /api/state ----

static esp_err_t api_state_get_(httpd_req_t* req)
{
    snapshot_t snap = {};
    snapshot_get_(&snap);

    cJSON* data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "active_mode", mode_to_name(snap.user.mode));
    cJSON_AddNumberToObject(data, "settings_version", (double)kSettingsVersion);

    // settings
    cJSON* settings = cJSON_CreateObject();
    cJSON* global = cJSON_CreateObject();
    cJSON* user = cJSON_CreateObject();
    cJSON* system = cJSON_CreateObject();

    cJSON_AddNumberToObject(user, "max_brightness_pct", (double)snap.user.max_brightness_pct);
    cJSON_AddNumberToObject(user, "led_count", (double)snap.user.led_count);
    const char* axis = (snap.user.forward_axis == ForwardAxis::X) ? "X" : (snap.user.forward_axis == ForwardAxis::Z) ? "Z" : "Y";
    cJSON_AddStringToObject(user, "forward_axis", axis);
    cJSON_AddNumberToObject(user, "forward_sign", (double)snap.user.forward_sign);

    const char* mode_str = (snap.system.wifi_mode == WifiMode::Sta) ? "sta" :
                           (snap.system.wifi_mode == WifiMode::ApSta) ? "ap+sta" : "ap";
    cJSON_AddStringToObject(system, "wifi_mode", mode_str);
    cJSON_AddStringToObject(system, "ap_ssid", snap.system.ap_ssid);
    cJSON_AddStringToObject(system, "ap_password", snap.system.ap_password);
    cJSON_AddStringToObject(system, "sta_ssid", snap.system.sta_ssid);
    cJSON_AddStringToObject(system, "sta_password", snap.system.sta_password);

    cJSON_AddItemToObject(global, "user", user);
    cJSON_AddItemToObject(global, "system", system);
    cJSON_AddItemToObject(settings, "global", global);

    // per-mode settings
    {
        cJSON* st = cJSON_CreateObject();
        char c_hex[8];
        color_to_hex(c_hex, snap.user.static_color);
        cJSON_AddStringToObject(st, "color", c_hex);
        cJSON_AddNumberToObject(st, "brightness_pct", (double)snap.user.static_brightness_pct);
        cJSON_AddItemToObject(settings, "static", st);
    }
    {
        cJSON* cc = cJSON_CreateObject();
        cJSON* arr = cJSON_CreateArray();
        const uint32_t n = (uint32_t)snap.user.color_cycle_color_count;
        for (uint32_t i = 0; i < n && i < kColorCycleMaxColors; i++) {
            char c_hex[8];
            color_to_hex(c_hex, snap.user.color_cycle_colors[i]);
            cJSON_AddItemToArray(arr, cJSON_CreateString(c_hex));
        }
        cJSON_AddItemToObject(cc, "colors", arr);
        cJSON_AddNumberToObject(cc, "interval_ms", (double)snap.user.color_cycle_interval_ms);
        cJSON_AddNumberToObject(cc, "brightness_pct", (double)snap.user.color_cycle_brightness_pct);
        cJSON_AddItemToObject(settings, "color_cycle", cc);
    }
    {
        cJSON* rb = cJSON_CreateObject();
        cJSON_AddNumberToObject(rb, "speed_pct", (double)snap.user.rainbow_speed_pct);
        cJSON_AddNumberToObject(rb, "brightness_pct", (double)snap.user.rainbow_brightness_pct);
        cJSON_AddItemToObject(settings, "wave", rb);
        // backward compatible alias (old UI)
        cJSON* rb2 = cJSON_Duplicate(rb, 1);
        cJSON_AddItemToObject(settings, "rainbow", rb2);
    }
    {
        cJSON* dd = cJSON_CreateObject();
        char c1[8], c2[8], c3[8];
        color_to_hex(c1, snap.user.dyn_dir_color_forward);
        color_to_hex(c2, snap.user.dyn_dir_color_backward);
        color_to_hex(c3, snap.user.dyn_dir_color_idle);
        cJSON_AddStringToObject(dd, "color_forward", c1);
        cJSON_AddStringToObject(dd, "color_backward", c2);
        cJSON_AddStringToObject(dd, "color_idle", c3);
        cJSON_AddNumberToObject(dd, "brightness_pct", (double)snap.user.dyn_dir_brightness_pct);
        cJSON_AddNumberToObject(dd, "sensitivity_pct", (double)snap.user.dyn_dir_sensitivity_pct);
        cJSON_AddBoolToObject(dd, "adaptive_brightness", snap.user.dyn_dir_adaptive_brightness);
        cJSON_AddNumberToObject(dd, "min_brightness_pct", (double)snap.user.dyn_dir_min_brightness_pct);
        cJSON_AddNumberToObject(dd, "max_brightness_pct", (double)snap.user.dyn_dir_max_brightness_pct);
        cJSON_AddItemToObject(settings, "dynamic_direction", dd);
    }
    {
        cJSON* ds = cJSON_CreateObject();
        cJSON_AddNumberToObject(ds, "brightness_pct", (double)snap.user.dyn_speed_brightness_pct);
        cJSON_AddNumberToObject(ds, "sensitivity_pct", (double)snap.user.dyn_speed_sensitivity_pct);
        cJSON_AddItemToObject(settings, "dynamic_speed", ds);
    }
    {
        cJSON* dbu = cJSON_CreateObject();
        char c_hex[8];
        color_to_hex(c_hex, snap.user.dyn_brightness_color);
        cJSON_AddStringToObject(dbu, "color", c_hex);
        cJSON_AddNumberToObject(dbu, "min_brightness_pct", (double)snap.user.dyn_brightness_min_pct);
        cJSON_AddNumberToObject(dbu, "max_brightness_pct", (double)snap.user.dyn_brightness_max_pct);
        cJSON_AddNumberToObject(dbu, "sensitivity_pct", (double)snap.user.dyn_brightness_sensitivity_pct);
        cJSON_AddItemToObject(settings, "dynamic_brightness_up", dbu);

        // Down uses the same params in MVP
        cJSON* dbd = cJSON_Duplicate(dbu, 1);
        cJSON_AddItemToObject(settings, "dynamic_brightness_down", dbd);
    }

    cJSON_AddItemToObject(data, "settings", settings);

    // persist_state
    cJSON* persist_state = cJSON_CreateObject();
    {
        cJSON* u = cJSON_CreateObject();
        cJSON_AddStringToObject(u, "policy", "debounced");
        cJSON_AddBoolToObject(u, "dirty", snap.persist.user_dirty);
        cJSON_AddBoolToObject(u, "saving", snap.persist.user_saving);
        cJSON_AddItemToObject(persist_state, "user", u);
    }
    {
        cJSON* s = cJSON_CreateObject();
        cJSON_AddStringToObject(s, "policy", "manual");
        cJSON_AddBoolToObject(s, "dirty", snap.persist.system_dirty);
        cJSON_AddItemToObject(persist_state, "system", s);
    }
    cJSON_AddItemToObject(data, "persist_state", persist_state);

    // telemetry_groups
    cJSON* tg = cJSON_CreateObject();
    {
        cJSON* cpu = cJSON_CreateObject();
        cJSON_AddBoolToObject(cpu, "available", snap.cpu_temp_available);
        cJSON_AddItemToObject(tg, "cpu", cpu);
        cJSON* imu = cJSON_CreateObject();
        cJSON_AddBoolToObject(imu, "available", snap.caps.has_imu);
        cJSON_AddItemToObject(tg, "imu", imu);
        cJSON* wifi = cJSON_CreateObject();
        cJSON_AddBoolToObject(wifi, "available", true);
        cJSON_AddItemToObject(tg, "wifi", wifi);
    }
    cJSON_AddItemToObject(data, "telemetry_groups", tg);

    // telemetry
    const uint32_t now_ms = uptime_ms_();
    cJSON* telem = cJSON_CreateObject();
    {
        cJSON* cpu = cJSON_CreateObject();
        if (snap.cpu_temp_valid) {
            cJSON_AddNumberToObject(cpu, "value", (double)snap.cpu_temp_c);
            cJSON_AddNumberToObject(cpu, "uptime_ms", (double)now_ms);
            cJSON_AddBoolToObject(cpu, "valid", true);
            cJSON_AddBoolToObject(cpu, "stale", false);
        } else {
            cJSON_AddNullToObject(cpu, "value");
            cJSON_AddNumberToObject(cpu, "uptime_ms", (double)now_ms);
            cJSON_AddBoolToObject(cpu, "valid", false);
            cJSON_AddBoolToObject(cpu, "stale", true);
        }
        cJSON_AddItemToObject(telem, "cpu_temp", cpu);
    }
    {
        cJSON* ax = cJSON_CreateObject();
        bool stale = true;
        if (snap.has_last_imu) {
            const uint32_t age = (now_ms >= snap.last_imu.timestamp_ms) ? (now_ms - snap.last_imu.timestamp_ms) : 0;
            stale = age > 700;
        }
        if (snap.has_last_imu && !stale) {
            cJSON_AddNumberToObject(ax, "value", (double)snap.last_imu.ax_g);
            cJSON_AddNumberToObject(ax, "uptime_ms", (double)snap.last_imu.timestamp_ms);
            cJSON_AddBoolToObject(ax, "valid", true);
            cJSON_AddBoolToObject(ax, "stale", false);
        } else {
            cJSON_AddNullToObject(ax, "value");
            cJSON_AddNumberToObject(ax, "uptime_ms", (double)now_ms);
            cJSON_AddBoolToObject(ax, "valid", false);
            cJSON_AddBoolToObject(ax, "stale", true);
        }
        cJSON_AddItemToObject(telem, "imu_acc_x", ax);
    }
    {
        bool sta_connected = false;
        char sta_status[24];
        char sta_msg[96];
        char sta_ip[16];
        int sta_rssi = 0;
        sta_status_get_(&sta_connected, sta_status, sizeof(sta_status),
                        sta_msg, sizeof(sta_msg), sta_ip, sizeof(sta_ip), &sta_rssi);

        cJSON* st = cJSON_CreateObject();
        cJSON_AddStringToObject(st, "value", sta_status);
        cJSON_AddNumberToObject(st, "uptime_ms", (double)now_ms);
        cJSON_AddBoolToObject(st, "valid", true);
        cJSON_AddBoolToObject(st, "stale", false);
        cJSON_AddItemToObject(telem, "wifi_sta_status", st);

        cJSON* msg = cJSON_CreateObject();
        cJSON_AddStringToObject(msg, "value", sta_msg);
        cJSON_AddNumberToObject(msg, "uptime_ms", (double)now_ms);
        cJSON_AddBoolToObject(msg, "valid", true);
        cJSON_AddBoolToObject(msg, "stale", false);
        cJSON_AddItemToObject(telem, "wifi_sta_message", msg);

        cJSON* ip = cJSON_CreateObject();
        if (sta_connected && sta_ip[0] != '\0') {
            cJSON_AddStringToObject(ip, "value", sta_ip);
            cJSON_AddBoolToObject(ip, "valid", true);
            cJSON_AddBoolToObject(ip, "stale", false);
        } else {
            cJSON_AddNullToObject(ip, "value");
            cJSON_AddBoolToObject(ip, "valid", false);
            cJSON_AddBoolToObject(ip, "stale", true);
        }
        cJSON_AddNumberToObject(ip, "uptime_ms", (double)now_ms);
        cJSON_AddItemToObject(telem, "wifi_sta_ip", ip);

        cJSON* rssi = cJSON_CreateObject();
        if (sta_connected) {
            cJSON_AddNumberToObject(rssi, "value", (double)sta_rssi);
            cJSON_AddBoolToObject(rssi, "valid", true);
            cJSON_AddBoolToObject(rssi, "stale", false);
        } else {
            cJSON_AddNullToObject(rssi, "value");
            cJSON_AddBoolToObject(rssi, "valid", false);
            cJSON_AddBoolToObject(rssi, "stale", true);
        }
        cJSON_AddNumberToObject(rssi, "uptime_ms", (double)now_ms);
        cJSON_AddItemToObject(telem, "wifi_sta_rssi", rssi);
    }
    cJSON_AddItemToObject(data, "telemetry", telem);

    return http_send_ok_(req, data, snap.settings_revision);
}

// ---- API: GET /api/schema ----

static void json_add_param_int_(cJSON* arr,
                               const char* name,
                               const char* title,
                               const char* description,
                               int min_v,
                               int max_v,
                               int step,
                               int def_v,
                               const char* unit,
                               const char* persist)
{
    cJSON* p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", name);
    cJSON_AddStringToObject(p, "title", title);
    if (description != nullptr && description[0] != '\0') cJSON_AddStringToObject(p, "description", description);
    cJSON_AddStringToObject(p, "type", "int");
    cJSON_AddNumberToObject(p, "min", (double)min_v);
    cJSON_AddNumberToObject(p, "max", (double)max_v);
    cJSON_AddNumberToObject(p, "step", (double)step);
    cJSON_AddNumberToObject(p, "default", (double)def_v);
    if (unit != nullptr) cJSON_AddStringToObject(p, "unit", unit);
    if (persist != nullptr) cJSON_AddStringToObject(p, "persist", persist);
    cJSON_AddItemToArray(arr, p);
}

static void json_add_param_color_(cJSON* arr,
                                 const char* name,
                                 const char* title,
                                 const char* description,
                                 const char* def_hex,
                                 const char* persist)
{
    cJSON* p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", name);
    cJSON_AddStringToObject(p, "title", title);
    if (description != nullptr && description[0] != '\0') cJSON_AddStringToObject(p, "description", description);
    cJSON_AddStringToObject(p, "type", "color");
    cJSON_AddStringToObject(p, "default", def_hex);
    if (persist != nullptr) cJSON_AddStringToObject(p, "persist", persist);
    cJSON_AddItemToArray(arr, p);
}

static void json_add_param_enum_(cJSON* arr,
                                const char* name,
                                const char* title,
                                const char* description,
                                const char* def_value_s,
                                int def_value_i,
                                bool def_is_string,
                                cJSON* options,
                                const char* persist)
{
    cJSON* p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", name);
    cJSON_AddStringToObject(p, "title", title);
    if (description != nullptr && description[0] != '\0') cJSON_AddStringToObject(p, "description", description);
    cJSON_AddStringToObject(p, "type", "enum");
    if (def_is_string) {
        cJSON_AddStringToObject(p, "default", def_value_s);
    } else {
        cJSON_AddNumberToObject(p, "default", (double)def_value_i);
    }
    if (persist != nullptr) cJSON_AddStringToObject(p, "persist", persist);
    cJSON_AddItemToObject(p, "options", options);
    cJSON_AddItemToArray(arr, p);
}

static void json_add_param_bool_(cJSON* arr,
                                const char* name,
                                const char* title,
                                const char* description,
                                bool def_value,
                                const char* persist)
{
    cJSON* p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", name);
    cJSON_AddStringToObject(p, "title", title);
    if (description != nullptr && description[0] != '\0') cJSON_AddStringToObject(p, "description", description);
    cJSON_AddStringToObject(p, "type", "bool");
    cJSON_AddBoolToObject(p, "default", def_value);
    if (persist != nullptr) cJSON_AddStringToObject(p, "persist", persist);
    cJSON_AddItemToArray(arr, p);
}

static esp_err_t api_schema_get_(httpd_req_t* req)
{
    snapshot_t snap = {};
    snapshot_get_(&snap);

    cJSON* data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "schema_version", (double)kSchemaVersion);
    cJSON_AddNumberToObject(data, "settings_version", (double)kSettingsVersion);

    // device
    cJSON* device = cJSON_CreateObject();
    cJSON_AddStringToObject(device, "model", "KonkiLED");
    cJSON_AddStringToObject(device, "fw_version", esp_app_get_description()->version);
    char build[64];
    snprintf(build, sizeof(build), "%s %s", __DATE__, __TIME__);
    cJSON_AddStringToObject(device, "build", build);
    cJSON* caps = cJSON_CreateObject();
    cJSON_AddNumberToObject(caps, "led_count_physical", (double)snap.caps.led_count_physical);
    cJSON_AddBoolToObject(caps, "has_imu", snap.caps.has_imu);
    cJSON_AddBoolToObject(caps, "has_button", snap.caps.has_button);
    cJSON_AddItemToObject(device, "caps", caps);
    cJSON_AddItemToObject(data, "device", device);

    // global_settings
    cJSON* global_settings = cJSON_CreateObject();
    cJSON* user_params = cJSON_CreateArray();
    cJSON* system_params = cJSON_CreateArray();

    json_add_param_int_(user_params, "max_brightness_pct", "Максимальная яркость (лимитер)",
                        nullptr,
                        0, 100, 1, 30, "pct", "debounced");
    json_add_param_int_(user_params, "led_count", "Кол-во диодов (логическое)",
                        nullptr,
                        1, (int)(snap.caps.led_count_physical ? snap.caps.led_count_physical : 60),
                        1,
                        (int)(snap.caps.led_count_physical ? snap.caps.led_count_physical : 60),
                        "count",
                        "debounced");

    // forward_axis enum
    {
        cJSON* options = cJSON_CreateArray();
        cJSON* o1 = cJSON_CreateObject(); cJSON_AddStringToObject(o1, "value", "X"); cJSON_AddStringToObject(o1, "title", "X"); cJSON_AddItemToArray(options, o1);
        cJSON* o2 = cJSON_CreateObject(); cJSON_AddStringToObject(o2, "value", "Y"); cJSON_AddStringToObject(o2, "title", "Y"); cJSON_AddItemToArray(options, o2);
        cJSON* o3 = cJSON_CreateObject(); cJSON_AddStringToObject(o3, "value", "Z"); cJSON_AddStringToObject(o3, "title", "Z"); cJSON_AddItemToArray(options, o3);
        json_add_param_enum_(user_params, "forward_axis", "Ось “вперёд”", nullptr, "Y", 0, true, options, "debounced");
    }
    // forward_sign enum
    {
        cJSON* options = cJSON_CreateArray();
        cJSON* o1 = cJSON_CreateObject(); cJSON_AddNumberToObject(o1, "value", 1); cJSON_AddStringToObject(o1, "title", "+1"); cJSON_AddItemToArray(options, o1);
        cJSON* o2 = cJSON_CreateObject(); cJSON_AddNumberToObject(o2, "value", -1); cJSON_AddStringToObject(o2, "title", "-1"); cJSON_AddItemToArray(options, o2);
        json_add_param_enum_(user_params, "forward_sign", "Направление оси", nullptr, nullptr, 1, false, options, "debounced");
    }

    // system: wifi
    {
        cJSON* p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "wifi_mode");
        cJSON_AddStringToObject(p, "title", "Режим Wi‑Fi");
        cJSON_AddStringToObject(p, "type", "enum");
        cJSON_AddStringToObject(p, "default", "ap");
        cJSON_AddStringToObject(p, "persist", "manual");
        cJSON* options = cJSON_CreateArray();
        cJSON* o1 = cJSON_CreateObject(); cJSON_AddStringToObject(o1, "value", "ap"); cJSON_AddStringToObject(o1, "title", "Точка доступа (AP)"); cJSON_AddItemToArray(options, o1);
        cJSON* o2 = cJSON_CreateObject(); cJSON_AddStringToObject(o2, "value", "sta"); cJSON_AddStringToObject(o2, "title", "Клиент (STA)"); cJSON_AddItemToArray(options, o2);
        cJSON* o3 = cJSON_CreateObject(); cJSON_AddStringToObject(o3, "value", "ap+sta"); cJSON_AddStringToObject(o3, "title", "AP + STA"); cJSON_AddItemToArray(options, o3);
        cJSON_AddItemToObject(p, "options", options);
        cJSON_AddItemToArray(system_params, p);
    }
    {
        cJSON* p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "ap_ssid");
        cJSON_AddStringToObject(p, "title", "AP SSID");
        cJSON_AddStringToObject(p, "type", "string");
        cJSON_AddStringToObject(p, "default", "KonkiLED");
        cJSON_AddStringToObject(p, "persist", "manual");
        cJSON_AddItemToArray(system_params, p);
    }
    {
        cJSON* p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "ap_password");
        cJSON_AddStringToObject(p, "title", "AP пароль");
        cJSON_AddStringToObject(p, "type", "string");
        cJSON_AddStringToObject(p, "default", "");
        cJSON_AddStringToObject(p, "persist", "manual");
        cJSON_AddItemToArray(system_params, p);
    }
    {
        cJSON* p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "sta_ssid");
        cJSON_AddStringToObject(p, "title", "STA SSID");
        cJSON_AddStringToObject(p, "type", "string");
        cJSON_AddStringToObject(p, "default", "");
        cJSON_AddStringToObject(p, "persist", "manual");
        cJSON_AddItemToArray(system_params, p);
    }
    {
        cJSON* p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "sta_password");
        cJSON_AddStringToObject(p, "title", "STA пароль");
        cJSON_AddStringToObject(p, "type", "string");
        cJSON_AddStringToObject(p, "default", "");
        cJSON_AddStringToObject(p, "persist", "manual");
        cJSON_AddItemToArray(system_params, p);
    }

    cJSON_AddItemToObject(global_settings, "user", user_params);
    cJSON_AddItemToObject(global_settings, "system", system_params);
    cJSON_AddItemToObject(data, "global_settings", global_settings);

    // modes
    cJSON* modes = cJSON_CreateArray();
    auto add_mode = [&](const char* name, const char* title, const char* desc, const char* group, cJSON* params) {
        cJSON* m = cJSON_CreateObject();
        cJSON_AddStringToObject(m, "name", name);
        cJSON_AddStringToObject(m, "title", title);
        cJSON_AddStringToObject(m, "description", desc);
        cJSON_AddStringToObject(m, "ui_group", group);
        cJSON_AddItemToObject(m, "params", params);
        cJSON_AddItemToArray(modes, m);
    };

    // static
    {
        cJSON* params = cJSON_CreateArray();
        json_add_param_color_(params, "color", "Цвет", nullptr, "#FFFFFF", "debounced");
        json_add_param_int_(params,
                            "brightness_pct",
                            "Яркость",
                            "Яркость этого режима. Реальная яркость всё равно ограничивается глобальным max_brightness_pct. Если слишком ярко — уменьшите.",
                            0,
                            100,
                            1,
                            100,
                            "pct",
                            "debounced");
        add_mode("static", "Статичный", "Заливка выбранным цветом", "effects", params);
    }
    // color_cycle
    {
        cJSON* params = cJSON_CreateArray();
        // colors array
        cJSON* p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "colors");
        cJSON_AddStringToObject(p, "title", "Цвета");
        cJSON_AddStringToObject(p,
                                "description",
                                "Список цветов, по которым режим будет плавно переходить по кругу. Порядок важен: после последнего цвета идёт переход к первому. Минимум 2 цвета, максимум 8.");
        cJSON_AddStringToObject(p, "type", "array");
        cJSON_AddNumberToObject(p, "min_items", 2);
        cJSON_AddNumberToObject(p, "max_items", 8);
        cJSON* items = cJSON_CreateObject();
        cJSON_AddStringToObject(items, "type", "color");
        cJSON_AddItemToObject(p, "items", items);
        cJSON* def = cJSON_CreateArray();
        cJSON_AddItemToArray(def, cJSON_CreateString("#FF0000"));
        cJSON_AddItemToArray(def, cJSON_CreateString("#00FF00"));
        cJSON_AddItemToArray(def, cJSON_CreateString("#0000FF"));
        cJSON_AddItemToObject(p, "default", def);
        cJSON_AddStringToObject(p, "persist", "debounced");
        cJSON_AddItemToArray(params, p);

        json_add_param_int_(params,
                            "interval_ms",
                            "Интервал",
                            "Время плавного перехода от одного цвета к следующему. Чем больше значение — тем медленнее смена. Для динамики уменьшите, для спокойной подсветки увеличьте.",
                            50,
                            10000,
                            10,
                            1200,
                            "ms",
                            "debounced");
        json_add_param_int_(params,
                            "brightness_pct",
                            "Яркость",
                            "Яркость этого режима. Реальная яркость всё равно ограничивается глобальным max_brightness_pct. Если слишком ярко — уменьшите.",
                            0,
                            100,
                            1,
                            100,
                            "pct",
                            "debounced");
        add_mode("color_cycle", "Смена цветов", "Плавная смена цветов по списку", "effects", params);
    }
    // rainbow
    {
        cJSON* params = cJSON_CreateArray();
        json_add_param_int_(params,
                            "speed_pct",
                            "Скорость",
                            "Скорость движения радуги по ленте. Чем выше — тем быстрее меняются цвета. Если хочется спокойнее — уменьшите.",
                            0,
                            100,
                            1,
                            30,
                            "pct",
                            "debounced");
        json_add_param_int_(params,
                            "brightness_pct",
                            "Яркость",
                            "Яркость этого режима. Реальная яркость всё равно ограничивается глобальным max_brightness_pct. Если слишком ярко — уменьшите.",
                            0,
                            100,
                            1,
                            100,
                            "pct",
                            "debounced");
        add_mode("wave", "Волна", "Цветовая волна", "effects", params);
    }
    // dynamic_direction
    {
        cJSON* params = cJSON_CreateArray();
        json_add_param_color_(params, "color_forward", "Цвет вперёд", nullptr, "#0060FF", "debounced");
        json_add_param_color_(params, "color_backward", "Цвет назад", nullptr, "#FF0000", "debounced");
        json_add_param_color_(params, "color_idle", "Цвет покоя", "Цвет, который показывается в покое (когда устройство не движется).", "#0060FF", "debounced");
        json_add_param_int_(params,
                            "brightness_pct",
                            "Яркость",
                            "Яркость этого режима при выключенной «адаптивной яркости». Реальная яркость всё равно ограничивается глобальным max_brightness_pct. Если слишком ярко — уменьшите.",
                            0,
                            100,
                            1,
                            100,
                            "pct",
                            "debounced");
        json_add_param_int_(params,
                            "sensitivity_pct",
                            "Чувствительность",
                            "Определяет, насколько сильно режим реагирует на движение вперёд/назад. Чем выше чувствительность, тем меньше движения нужно, чтобы цвет заметно сместился к «Цвет вперёд» или «Цвет назад». Если на месте цвета дёргаются — уменьшите. Если реакция слишком слабая — увеличьте.",
                            0,
                            100,
                            1,
                            60,
                            "pct",
                            "debounced");
        json_add_param_bool_(params,
                             "adaptive_brightness",
                             "Адаптивная яркость",
                             "Если включено, яркость зависит от скорости: при движении растёт до максимума, в покое падает до минимума.",
                             false,
                             "debounced");
        json_add_param_int_(params,
                            "min_brightness_pct",
                            "Мин. яркость",
                            "Минимальная яркость при спокойствии (когда почти не движешься).",
                            0,
                            100,
                            1,
                            10,
                            "pct",
                            "debounced");
        json_add_param_int_(params,
                            "max_brightness_pct",
                            "Макс. яркость",
                            "Максимальная яркость при активном движении. Реальная яркость всё равно ограничивается глобальным max_brightness_pct.",
                            0,
                            100,
                            1,
                            100,
                            "pct",
                            "debounced");
        add_mode("dynamic_direction", "Динамика: направление", "Цвет по направлению движения", "dynamic", params);
    }
    // dynamic_speed
    {
        cJSON* params = cJSON_CreateArray();
        json_add_param_int_(params,
                            "brightness_pct",
                            "Яркость",
                            "Яркость этого режима. Реальная яркость всё равно ограничивается глобальным max_brightness_pct. Если слишком ярко — уменьшите.",
                            0,
                            100,
                            1,
                            100,
                            "pct",
                            "debounced");
        json_add_param_int_(params,
                            "sensitivity_pct",
                            "Чувствительность",
                            "Определяет, какую скорость считать «быстрой». Чем выше чувствительность, тем раньше цвет становится жёлтым/красным даже при спокойном катании. Чем ниже — тем сильнее нужно разгоняться, чтобы увидеть красный. Детям обычно ставят выше, взрослым — ниже.",
                            0,
                            100,
                            1,
                            60,
                            "pct",
                            "debounced");
        add_mode("dynamic_speed", "Динамика: скорость", "Цвет по скорости (зелёный→красный)", "dynamic", params);
    }
    // dynamic_brightness_up/down
    {
        cJSON* params = cJSON_CreateArray();
        json_add_param_color_(params, "color", "Цвет", nullptr, "#FFFFFF", "debounced");
        json_add_param_int_(params,
                            "min_brightness_pct",
                            "Мин. яркость",
                            "Яркость при спокойствии (когда почти не движешься). Если слишком тускло — увеличьте. Если хочется экономить батарею или не слепить — уменьшите.",
                            0,
                            100,
                            1,
                            10,
                            "pct",
                            "debounced");
        json_add_param_int_(params,
                            "max_brightness_pct",
                            "Макс. яркость",
                            "Яркость при активном движении. Реальная яркость всё равно ограничивается глобальным max_brightness_pct. Если хочется ярче на скорости — увеличьте, но помните про батарею.",
                            0,
                            100,
                            1,
                            100,
                            "pct",
                            "debounced");
        json_add_param_int_(params,
                            "sensitivity_pct",
                            "Чувствительность",
                            "Определяет, насколько быстро меняется яркость от движения. Чем выше чувствительность, тем сильнее реакция на небольшие движения. Если яркость прыгает от мелких трясок — уменьшите. Если почти не меняется — увеличьте.",
                            0,
                            100,
                            1,
                            60,
                            "pct",
                            "debounced");
        add_mode("dynamic_brightness_up", "Динамика: яркость ↑", "Яркость растёт с интенсивностью", "dynamic", cJSON_Duplicate(params, 1));
        add_mode("dynamic_brightness_down", "Динамика: яркость ↓", "Яркость падает с интенсивностью", "dynamic", params);
    }

    cJSON_AddItemToObject(data, "modes", modes);

    // telemetry schema (minimal MVP)
    cJSON* tg = cJSON_CreateArray();
    {
        cJSON* cpu = cJSON_CreateObject();
        cJSON_AddStringToObject(cpu, "name", "cpu");
        cJSON_AddStringToObject(cpu, "title", "CPU");
        cJSON_AddBoolToObject(cpu, "available", snap.cpu_temp_available);
        cJSON_AddItemToArray(tg, cpu);

        cJSON* imu = cJSON_CreateObject();
        cJSON_AddStringToObject(imu, "name", "imu");
        cJSON_AddStringToObject(imu, "title", "MPU/IMU");
        cJSON_AddBoolToObject(imu, "available", snap.caps.has_imu);
        cJSON_AddItemToArray(tg, imu);

        cJSON* wifi = cJSON_CreateObject();
        cJSON_AddStringToObject(wifi, "name", "wifi");
        cJSON_AddStringToObject(wifi, "title", "Wi-Fi");
        cJSON_AddBoolToObject(wifi, "available", true);
        cJSON_AddItemToArray(tg, wifi);
    }
    cJSON_AddItemToObject(data, "telemetry_groups", tg);

    cJSON* telemetry = cJSON_CreateArray();
    {
        cJSON* cpu_temp = cJSON_CreateObject();
        cJSON_AddStringToObject(cpu_temp, "name", "cpu_temp");
        cJSON_AddStringToObject(cpu_temp, "title", "Температура CPU");
        cJSON_AddStringToObject(cpu_temp, "type", "float");
        cJSON_AddStringToObject(cpu_temp, "unit", "C");
        cJSON_AddStringToObject(cpu_temp, "group", "cpu");
        cJSON_AddItemToArray(telemetry, cpu_temp);

        cJSON* imu_ax = cJSON_CreateObject();
        cJSON_AddStringToObject(imu_ax, "name", "imu_acc_x");
        cJSON_AddStringToObject(imu_ax, "title", "Ускорение X");
        cJSON_AddStringToObject(imu_ax, "type", "float");
        cJSON_AddStringToObject(imu_ax, "unit", "g");
        cJSON_AddStringToObject(imu_ax, "group", "imu");
        cJSON_AddItemToArray(telemetry, imu_ax);

        cJSON* sta_status = cJSON_CreateObject();
        cJSON_AddStringToObject(sta_status, "name", "wifi_sta_status");
        cJSON_AddStringToObject(sta_status, "title", "Wi-Fi STA статус");
        cJSON_AddStringToObject(sta_status, "type", "string");
        cJSON_AddStringToObject(sta_status, "group", "wifi");
        cJSON_AddItemToArray(telemetry, sta_status);

        cJSON* sta_msg = cJSON_CreateObject();
        cJSON_AddStringToObject(sta_msg, "name", "wifi_sta_message");
        cJSON_AddStringToObject(sta_msg, "title", "Wi-Fi STA сообщение");
        cJSON_AddStringToObject(sta_msg, "type", "string");
        cJSON_AddStringToObject(sta_msg, "group", "wifi");
        cJSON_AddItemToArray(telemetry, sta_msg);

        cJSON* sta_ip = cJSON_CreateObject();
        cJSON_AddStringToObject(sta_ip, "name", "wifi_sta_ip");
        cJSON_AddStringToObject(sta_ip, "title", "Wi-Fi STA IP");
        cJSON_AddStringToObject(sta_ip, "type", "string");
        cJSON_AddStringToObject(sta_ip, "group", "wifi");
        cJSON_AddItemToArray(telemetry, sta_ip);

        cJSON* sta_rssi = cJSON_CreateObject();
        cJSON_AddStringToObject(sta_rssi, "name", "wifi_sta_rssi");
        cJSON_AddStringToObject(sta_rssi, "title", "Wi-Fi STA RSSI");
        cJSON_AddStringToObject(sta_rssi, "type", "int");
        cJSON_AddStringToObject(sta_rssi, "unit", "dBm");
        cJSON_AddStringToObject(sta_rssi, "group", "wifi");
        cJSON_AddItemToArray(telemetry, sta_rssi);
    }
    cJSON_AddItemToObject(data, "telemetry", telemetry);

    return http_send_ok_(req, data, snap.settings_revision);
}

// ---- API: POST helpers (enqueue request) ----

static bool enqueue_request_(request_t* r)
{
    if (r == nullptr || s_cfg.request_queue == nullptr) return false;
    return xQueueSend(s_cfg.request_queue, &r, 0) == pdTRUE;
}

static esp_err_t begin_async_(httpd_req_t* req, void** out_async)
{
    httpd_req_t* async_req = nullptr;
    const esp_err_t err = httpd_req_async_handler_begin(req, &async_req);
    if (err != ESP_OK) {
        return err;
    }
    *out_async = async_req;
    return ESP_OK;
}

static ForwardAxis parse_forward_axis_(const char* s, bool* ok)
{
    if (ok) *ok = true;
    if (s == nullptr) {
        if (ok) *ok = false;
        return ForwardAxis::Y;
    }
    if (strcmp(s, "X") == 0) return ForwardAxis::X;
    if (strcmp(s, "Y") == 0) return ForwardAxis::Y;
    if (strcmp(s, "Z") == 0) return ForwardAxis::Z;
    if (ok) *ok = false;
    return ForwardAxis::Y;
}

static esp_err_t api_mode_post_(httpd_req_t* req)
{
    snapshot_t snap = {};
    snapshot_get_(&snap);

    int len = 0;
    char* body = http_read_body_(req, &len);
    if (body == nullptr) {
        return http_send_error_(req, "INVALID_BODY", "empty body", snap.settings_revision);
    }

    cJSON* root = cJSON_Parse(body);
    free(body);
    if (root == nullptr) {
        return http_send_error_(req, "INVALID_JSON", "parse failed", snap.settings_revision);
    }

    const cJSON* mode = cJSON_GetObjectItemCaseSensitive(root, "mode");
    if (!cJSON_IsString(mode) || mode->valuestring == nullptr) {
        cJSON_Delete(root);
        return http_send_error_(req, "INVALID_PARAM", "mode is required", snap.settings_revision);
    }

    ModeId mid;
    if (!name_to_mode(mode->valuestring, &mid)) {
        cJSON_Delete(root);
        return http_send_error_(req, "INVALID_PARAM", "unknown mode", snap.settings_revision);
    }

    request_t* r = new request_t();
    memset(r, 0, sizeof(*r));
    r->type = RequestType::SetMode;
    r->persist = PersistPolicy::Debounced;
    r->cmd_count = 1;
    r->cmds[0].type = SettingsCommandType::SetMode;
    r->cmds[0].mode = mid;

    esp_err_t err = begin_async_(req, &r->http_req_async);
    if (err != ESP_OK) {
        delete r;
        cJSON_Delete(root);
        return http_send_error_(req, "HTTP_ASYNC_FAIL", "can't start async request", snap.settings_revision);
    }

    cJSON_Delete(root);

    if (!enqueue_request_(r)) {
        reply_error(r, "SERVER_BUSY", "request queue full", snap.settings_revision);
        return ESP_OK;
    }

    // Response will be sent later from app loop.
    return ESP_OK;
}

static esp_err_t api_settings_post_(httpd_req_t* req)
{
    snapshot_t snap = {};
    snapshot_get_(&snap);

    int len = 0;
    char* body = http_read_body_(req, &len);
    if (body == nullptr) {
        return http_send_error_(req, "INVALID_BODY", "empty body", snap.settings_revision);
    }

    cJSON* root = cJSON_Parse(body);
    free(body);
    if (root == nullptr) {
        return http_send_error_(req, "INVALID_JSON", "parse failed", snap.settings_revision);
    }

    const cJSON* target = cJSON_GetObjectItemCaseSensitive(root, "target");
    const cJSON* values = cJSON_GetObjectItemCaseSensitive(root, "values");
    if (!cJSON_IsObject(target) || !cJSON_IsObject(values)) {
        cJSON_Delete(root);
        return http_send_error_(req, "INVALID_PARAM", "target/values required", snap.settings_revision);
    }

    const cJSON* type = cJSON_GetObjectItemCaseSensitive(target, "type");
    if (!cJSON_IsString(type) || type->valuestring == nullptr) {
        cJSON_Delete(root);
        return http_send_error_(req, "INVALID_PARAM", "target.type required", snap.settings_revision);
    }

    request_t* r = new request_t();
    memset(r, 0, sizeof(*r));
    r->type = RequestType::ApplySettings;

    const char* t = type->valuestring;
    if (strcmp(t, "global") == 0) {
        const cJSON* scope = cJSON_GetObjectItemCaseSensitive(target, "scope");
        if (!cJSON_IsString(scope) || scope->valuestring == nullptr) {
            delete r;
            cJSON_Delete(root);
            return http_send_error_(req, "INVALID_PARAM", "target.scope required", snap.settings_revision);
        }
        if (strcmp(scope->valuestring, "user") == 0) {
            r->persist = PersistPolicy::Debounced;
            // Parse global user values
            const cJSON* v = nullptr;
            v = cJSON_GetObjectItemCaseSensitive(values, "max_brightness_pct");
            if (cJSON_IsNumber(v)) {
                r->cmds[r->cmd_count].type = SettingsCommandType::SetMaxBrightnessPct;
                r->cmds[r->cmd_count].max_brightness_pct = (uint8_t)v->valuedouble;
                r->cmd_count++;
            }
            v = cJSON_GetObjectItemCaseSensitive(values, "led_count");
            if (cJSON_IsNumber(v)) {
                r->cmds[r->cmd_count].type = SettingsCommandType::SetLedCount;
                r->cmds[r->cmd_count].led_count = (uint32_t)v->valuedouble;
                r->cmd_count++;
            }
            v = cJSON_GetObjectItemCaseSensitive(values, "forward_axis");
            if (cJSON_IsString(v)) {
                bool ok_axis = false;
                const ForwardAxis ax = parse_forward_axis_(v->valuestring, &ok_axis);
                if (ok_axis) {
                    r->cmds[r->cmd_count].type = SettingsCommandType::SetForwardAxis;
                    r->cmds[r->cmd_count].forward_axis = ax;
                    r->cmd_count++;
                }
            }
            v = cJSON_GetObjectItemCaseSensitive(values, "forward_sign");
            if (cJSON_IsNumber(v)) {
                r->cmds[r->cmd_count].type = SettingsCommandType::SetForwardSign;
                r->cmds[r->cmd_count].forward_sign = (int8_t)v->valuedouble;
                r->cmd_count++;
            }
        } else if (strcmp(scope->valuestring, "system") == 0) {
            r->persist = PersistPolicy::Manual;

            const cJSON* v = nullptr;

            v = cJSON_GetObjectItemCaseSensitive(values, "wifi_mode");
            if (cJSON_IsString(v) && v->valuestring != nullptr) {
                if (strcmp(v->valuestring, "ap") == 0) {
                    r->system_patch.wifi_mode = WifiMode::Ap;
                    r->system_patch_mask |= kSysPatchWifiMode;
                } else if (strcmp(v->valuestring, "sta") == 0) {
                    r->system_patch.wifi_mode = WifiMode::Sta;
                    r->system_patch_mask |= kSysPatchWifiMode;
                } else if (strcmp(v->valuestring, "ap+sta") == 0) {
                    r->system_patch.wifi_mode = WifiMode::ApSta;
                    r->system_patch_mask |= kSysPatchWifiMode;
                }
            }

            v = cJSON_GetObjectItemCaseSensitive(values, "ap_ssid");
            if (cJSON_IsString(v) && v->valuestring != nullptr) {
                strncpy(r->system_patch.ap_ssid, v->valuestring, sizeof(r->system_patch.ap_ssid));
                r->system_patch.ap_ssid[sizeof(r->system_patch.ap_ssid) - 1] = '\0';
                r->system_patch_mask |= kSysPatchApSsid;
            }
            v = cJSON_GetObjectItemCaseSensitive(values, "ap_password");
            if (cJSON_IsString(v) && v->valuestring != nullptr) {
                strncpy(r->system_patch.ap_password, v->valuestring, sizeof(r->system_patch.ap_password));
                r->system_patch.ap_password[sizeof(r->system_patch.ap_password) - 1] = '\0';
                r->system_patch_mask |= kSysPatchApPassword;
            }
            v = cJSON_GetObjectItemCaseSensitive(values, "sta_ssid");
            if (cJSON_IsString(v) && v->valuestring != nullptr) {
                strncpy(r->system_patch.sta_ssid, v->valuestring, sizeof(r->system_patch.sta_ssid));
                r->system_patch.sta_ssid[sizeof(r->system_patch.sta_ssid) - 1] = '\0';
                r->system_patch_mask |= kSysPatchStaSsid;
            }
            v = cJSON_GetObjectItemCaseSensitive(values, "sta_password");
            if (cJSON_IsString(v) && v->valuestring != nullptr) {
                strncpy(r->system_patch.sta_password, v->valuestring, sizeof(r->system_patch.sta_password));
                r->system_patch.sta_password[sizeof(r->system_patch.sta_password) - 1] = '\0';
                r->system_patch_mask |= kSysPatchStaPassword;
            }
        } else {
            delete r;
            cJSON_Delete(root);
            return http_send_error_(req, "INVALID_PARAM", "unknown scope", snap.settings_revision);
        }
    } else if (strcmp(t, "mode") == 0) {
        r->persist = PersistPolicy::Debounced;
        const cJSON* mode = cJSON_GetObjectItemCaseSensitive(target, "mode");
        if (!cJSON_IsString(mode) || mode->valuestring == nullptr) {
            delete r;
            cJSON_Delete(root);
            return http_send_error_(req, "INVALID_PARAM", "target.mode required", snap.settings_revision);
        }

        const char* m = mode->valuestring;
        // Parse mode params. We accept partial updates.
        auto add_u8 = [&](SettingsCommandType ct, const cJSON* vv) {
            if (!cJSON_IsNumber(vv)) return;
            r->cmds[r->cmd_count].type = ct;
            // Put into the matching field by command type.
            switch (ct) {
                case SettingsCommandType::SetStaticBrightnessPct:
                    r->cmds[r->cmd_count].static_brightness_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetColorCycleBrightnessPct:
                    r->cmds[r->cmd_count].color_cycle_brightness_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetRainbowSpeedPct:
                    r->cmds[r->cmd_count].rainbow_speed_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetRainbowBrightnessPct:
                    r->cmds[r->cmd_count].rainbow_brightness_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicDirectionBrightnessPct:
                    r->cmds[r->cmd_count].dyn_dir_brightness_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicDirectionSensitivityPct:
                    r->cmds[r->cmd_count].dyn_dir_sensitivity_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicDirectionMinBrightnessPct:
                    r->cmds[r->cmd_count].dyn_dir_min_brightness_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicDirectionMaxBrightnessPct:
                    r->cmds[r->cmd_count].dyn_dir_max_brightness_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicSpeedBrightnessPct:
                    r->cmds[r->cmd_count].dyn_speed_brightness_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicSpeedSensitivityPct:
                    r->cmds[r->cmd_count].dyn_speed_sensitivity_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicBrightnessMinBrightnessPct:
                    r->cmds[r->cmd_count].dyn_brightness_min_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicBrightnessMaxBrightnessPct:
                    r->cmds[r->cmd_count].dyn_brightness_max_pct = (uint8_t)vv->valuedouble;
                    break;
                case SettingsCommandType::SetDynamicBrightnessSensitivityPct:
                    r->cmds[r->cmd_count].dyn_brightness_sensitivity_pct = (uint8_t)vv->valuedouble;
                    break;
                default:
                    break;
            }
            r->cmd_count++;
        };

        auto add_u32 = [&](SettingsCommandType ct, const cJSON* vv) {
            if (!cJSON_IsNumber(vv)) return;
            r->cmds[r->cmd_count].type = ct;
            r->cmds[r->cmd_count].color_cycle_interval_ms = (uint32_t)vv->valuedouble;
            r->cmd_count++;
        };

        auto add_color = [&](SettingsCommandType ct, const cJSON* vv) {
            if (!cJSON_IsString(vv) || vv->valuestring == nullptr) return;
            konki_rgb8_t c = {};
            if (!parse_color_hex(vv->valuestring, &c)) return;
            r->cmds[r->cmd_count].type = ct;
            switch (ct) {
                case SettingsCommandType::SetStaticColor:
                    r->cmds[r->cmd_count].static_color = c;
                    break;
                case SettingsCommandType::SetDynamicDirectionColorForward:
                    r->cmds[r->cmd_count].dyn_dir_color_forward = c;
                    break;
                case SettingsCommandType::SetDynamicDirectionColorBackward:
                    r->cmds[r->cmd_count].dyn_dir_color_backward = c;
                    break;
                case SettingsCommandType::SetDynamicDirectionColorIdle:
                    r->cmds[r->cmd_count].dyn_dir_color_idle = c;
                    break;
                case SettingsCommandType::SetDynamicBrightnessColor:
                    r->cmds[r->cmd_count].dyn_brightness_color = c;
                    break;
                default:
                    break;
            }
            r->cmd_count++;
        };

        if (strcmp(m, "static") == 0) {
            add_color(SettingsCommandType::SetStaticColor, cJSON_GetObjectItemCaseSensitive(values, "color"));
            add_u8(SettingsCommandType::SetStaticBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "brightness_pct"));
        } else if (strcmp(m, "color_cycle") == 0) {
            add_u32(SettingsCommandType::SetColorCycleIntervalMs, cJSON_GetObjectItemCaseSensitive(values, "interval_ms"));
            add_u8(SettingsCommandType::SetColorCycleBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "brightness_pct"));

            const cJSON* colors = cJSON_GetObjectItemCaseSensitive(values, "colors");
            if (cJSON_IsArray(colors)) {
                const int n = cJSON_GetArraySize(colors);
                const int max_n = (n > 8) ? 8 : n;
                // color_count
                r->cmds[r->cmd_count].type = SettingsCommandType::SetColorCycleColorCount;
                r->cmds[r->cmd_count].color_cycle_color_count = (uint8_t)max_n;
                r->cmd_count++;
                for (int i = 0; i < max_n && r->cmd_count < kMaxCommandsPerRequest; i++) {
                    const cJSON* it = cJSON_GetArrayItem(colors, i);
                    if (!cJSON_IsString(it) || it->valuestring == nullptr) continue;
                    konki_rgb8_t c = {};
                    if (!parse_color_hex(it->valuestring, &c)) continue;
                    r->cmds[r->cmd_count].type = SettingsCommandType::SetColorCycleColorAt;
                    r->cmds[r->cmd_count].color_cycle_color_index = (uint8_t)i;
                    r->cmds[r->cmd_count].color_cycle_color = c;
                    r->cmd_count++;
                }
            }
        } else if (strcmp(m, "wave") == 0 || strcmp(m, "rainbow") == 0) {
            add_u8(SettingsCommandType::SetRainbowSpeedPct, cJSON_GetObjectItemCaseSensitive(values, "speed_pct"));
            add_u8(SettingsCommandType::SetRainbowBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "brightness_pct"));
        } else if (strcmp(m, "dynamic_direction") == 0) {
            add_color(SettingsCommandType::SetDynamicDirectionColorForward, cJSON_GetObjectItemCaseSensitive(values, "color_forward"));
            add_color(SettingsCommandType::SetDynamicDirectionColorBackward, cJSON_GetObjectItemCaseSensitive(values, "color_backward"));
            add_color(SettingsCommandType::SetDynamicDirectionColorIdle, cJSON_GetObjectItemCaseSensitive(values, "color_idle"));
            add_u8(SettingsCommandType::SetDynamicDirectionBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "brightness_pct"));
            add_u8(SettingsCommandType::SetDynamicDirectionSensitivityPct, cJSON_GetObjectItemCaseSensitive(values, "sensitivity_pct"));
            add_u8(SettingsCommandType::SetDynamicDirectionMinBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "min_brightness_pct"));
            add_u8(SettingsCommandType::SetDynamicDirectionMaxBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "max_brightness_pct"));
            const cJSON* ab = cJSON_GetObjectItemCaseSensitive(values, "adaptive_brightness");
            if (cJSON_IsBool(ab)) {
                r->cmds[r->cmd_count].type = SettingsCommandType::SetDynamicDirectionAdaptiveBrightness;
                r->cmds[r->cmd_count].dyn_dir_adaptive_brightness = cJSON_IsTrue(ab);
                r->cmd_count++;
            }
        } else if (strcmp(m, "dynamic_speed") == 0) {
            add_u8(SettingsCommandType::SetDynamicSpeedBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "brightness_pct"));
            add_u8(SettingsCommandType::SetDynamicSpeedSensitivityPct, cJSON_GetObjectItemCaseSensitive(values, "sensitivity_pct"));
        } else if (strcmp(m, "dynamic_brightness_up") == 0 || strcmp(m, "dynamic_brightness_down") == 0) {
            add_color(SettingsCommandType::SetDynamicBrightnessColor, cJSON_GetObjectItemCaseSensitive(values, "color"));
            add_u8(SettingsCommandType::SetDynamicBrightnessMinBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "min_brightness_pct"));
            add_u8(SettingsCommandType::SetDynamicBrightnessMaxBrightnessPct, cJSON_GetObjectItemCaseSensitive(values, "max_brightness_pct"));
            add_u8(SettingsCommandType::SetDynamicBrightnessSensitivityPct, cJSON_GetObjectItemCaseSensitive(values, "sensitivity_pct"));
        } else {
            delete r;
            cJSON_Delete(root);
            return http_send_error_(req, "INVALID_PARAM", "unknown mode name", snap.settings_revision);
        }
    } else {
        delete r;
        cJSON_Delete(root);
        return http_send_error_(req, "INVALID_PARAM", "unknown target.type", snap.settings_revision);
    }

    cJSON_Delete(root);

    if (r->cmd_count == 0 && r->system_patch_mask == 0) {
        delete r;
        return http_send_error_(req, "INVALID_PARAM", "no values to apply", snap.settings_revision);
    }

    esp_err_t err = begin_async_(req, &r->http_req_async);
    if (err != ESP_OK) {
        delete r;
        return http_send_error_(req, "HTTP_ASYNC_FAIL", "can't start async request", snap.settings_revision);
    }

    if (!enqueue_request_(r)) {
        reply_error(r, "SERVER_BUSY", "request queue full", snap.settings_revision);
        return ESP_OK;
    }

    return ESP_OK;
}

static esp_err_t api_action_post_(httpd_req_t* req)
{
    snapshot_t snap = {};
    snapshot_get_(&snap);

    int len = 0;
    char* body = http_read_body_(req, &len);
    if (body == nullptr) {
        return http_send_error_(req, "INVALID_BODY", "empty body", snap.settings_revision);
    }

    cJSON* root = cJSON_Parse(body);
    free(body);
    if (root == nullptr) {
        return http_send_error_(req, "INVALID_JSON", "parse failed", snap.settings_revision);
    }

    const cJSON* name = cJSON_GetObjectItemCaseSensitive(root, "name");
    if (!cJSON_IsString(name) || name->valuestring == nullptr) {
        cJSON_Delete(root);
        return http_send_error_(req, "INVALID_PARAM", "name is required", snap.settings_revision);
    }

    request_t* r = new request_t();
    memset(r, 0, sizeof(*r));
    r->type = RequestType::Action;
    r->persist = PersistPolicy::None;

    if (strcmp(name->valuestring, "reboot") == 0) {
        r->action_reboot = true;
    } else if (strcmp(name->valuestring, "settings_commit") == 0) {
        const cJSON* scope = cJSON_GetObjectItemCaseSensitive(root, "scope");
        if (cJSON_IsString(scope) && scope->valuestring != nullptr && strcmp(scope->valuestring, "system") == 0) {
            r->action_settings_commit_system = true;
        } else {
            delete r;
            cJSON_Delete(root);
            return http_send_error_(req, "INVALID_PARAM", "scope=system required", snap.settings_revision);
        }
    } else {
        delete r;
        cJSON_Delete(root);
        return http_send_error_(req, "INVALID_PARAM", "unknown action", snap.settings_revision);
    }

    esp_err_t err = begin_async_(req, &r->http_req_async);
    if (err != ESP_OK) {
        delete r;
        cJSON_Delete(root);
        return http_send_error_(req, "HTTP_ASYNC_FAIL", "can't start async request", snap.settings_revision);
    }

    cJSON_Delete(root);

    if (!enqueue_request_(r)) {
        reply_error(r, "SERVER_BUSY", "request queue full", snap.settings_revision);
        return ESP_OK;
    }
    return ESP_OK;
}

// ---- Static files + SPA fallback ----

static const char* content_type_for_path_(const char* path)
{
    const char* ext = strrchr(path, '.');
    if (!ext) return "application/octet-stream";
    if (strcmp(ext, ".html") == 0) return "text/html; charset=utf-8";
    if (strcmp(ext, ".js") == 0) return "application/javascript; charset=utf-8";
    if (strcmp(ext, ".css") == 0) return "text/css; charset=utf-8";
    if (strcmp(ext, ".svg") == 0) return "image/svg+xml";
    if (strcmp(ext, ".png") == 0) return "image/png";
    if (strcmp(ext, ".jpg") == 0 || strcmp(ext, ".jpeg") == 0) return "image/jpeg";
    if (strcmp(ext, ".json") == 0) return "application/json; charset=utf-8";
    if (strcmp(ext, ".ico") == 0) return "image/x-icon";
    return "application/octet-stream";
}

static bool is_safe_uri_(const char* uri)
{
    if (uri == nullptr) return false;
    // Reject path traversal.
    return strstr(uri, "..") == nullptr;
}

static esp_err_t send_file_(httpd_req_t* req, const char* fs_path)
{
    FILE* f = fopen(fs_path, "rb");
    if (f == nullptr) {
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, content_type_for_path_(fs_path));
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");

    char buf[1024];
    while (true) {
        const size_t r = fread(buf, 1, sizeof(buf), f);
        if (r > 0) {
            const esp_err_t err = httpd_resp_send_chunk(req, buf, r);
            if (err != ESP_OK) {
                fclose(f);
                return err;
            }
        }
        if (r < sizeof(buf)) {
            break;
        }
    }

    fclose(f);
    return httpd_resp_send_chunk(req, nullptr, 0);
}

static esp_err_t static_get_(httpd_req_t* req)
{
    snapshot_t snap = {};
    snapshot_get_(&snap);

    if (!is_safe_uri_(req->uri)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad uri");
    }
    if (strncmp(req->uri, "/api/", 5) == 0) {
        // Unknown API endpoint
        return http_send_error_(req, "NOT_FOUND", "unknown api endpoint", snap.settings_revision);
    }

    char path[256];
    const char* base = (s_cfg.fs_base_path != nullptr) ? s_cfg.fs_base_path : "/www";
    const char* uri = req->uri;
    if (strcmp(uri, "/") == 0) {
        uri = "/index.html";
    }
    const size_t base_len = strnlen(base, sizeof(path) - 1);
    const size_t uri_len = strnlen(uri, sizeof(path) - 1);
    if (base_len + uri_len + 1 > sizeof(path)) {
        return httpd_resp_send_err(req, HTTPD_414_URI_TOO_LONG, "uri too long");
    }
    memcpy(path, base, base_len);
    memcpy(path + base_len, uri, uri_len);
    path[base_len + uri_len] = '\0';

    // Try to serve file, otherwise SPA fallback to index.html.
    if (send_file_(req, path) == ESP_OK) {
        return ESP_OK;
    }

    const char* idx = "/index.html";
    const size_t idx_len = strlen(idx);
    if (base_len + idx_len + 1 > sizeof(path)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "path too long");
    }
    memcpy(path, base, base_len);
    memcpy(path + base_len, idx, idx_len);
    path[base_len + idx_len] = '\0';
    if (send_file_(req, path) == ESP_OK) {
        return ESP_OK;
    }

    return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
}

// ---- SSE: /api/telemetry/stream ----

typedef struct {
    httpd_req_t* req;
    uint32_t seq;
} sse_ctx_t;

static void sse_task_(void* arg)
{
    sse_ctx_t* ctx = (sse_ctx_t*)arg;
    if (ctx == nullptr) {
        vTaskDelete(nullptr);
        return;
    }

    // Send headers once (first chunk sends headers implicitly).
    while (true) {
        snapshot_t snap = {};
        snapshot_get_(&snap);

        const uint32_t now_ms = uptime_ms_();
        ctx->seq++;

        // Build unified event JSON.
        cJSON* root = cJSON_CreateObject();
        cJSON_AddStringToObject(root, "type", "telemetry");
        cJSON* meta = cJSON_CreateObject();
        cJSON_AddNumberToObject(meta, "uptime_ms", (double)now_ms);
        cJSON_AddNullToObject(meta, "unix_ts");
        cJSON_AddBoolToObject(meta, "unix_ts_valid", 0);
        cJSON_AddNumberToObject(meta, "seq", (double)ctx->seq);
        cJSON_AddItemToObject(root, "meta", meta);

        cJSON* data = cJSON_CreateObject();
        cJSON* telem = cJSON_CreateObject();

        // cpu_temp
        {
            cJSON* cpu = cJSON_CreateObject();
            if (snap.cpu_temp_valid) {
                cJSON_AddNumberToObject(cpu, "value", (double)snap.cpu_temp_c);
                cJSON_AddNumberToObject(cpu, "uptime_ms", (double)now_ms);
                cJSON_AddBoolToObject(cpu, "valid", true);
                cJSON_AddBoolToObject(cpu, "stale", false);
            } else {
                cJSON_AddNullToObject(cpu, "value");
                cJSON_AddNumberToObject(cpu, "uptime_ms", (double)now_ms);
                cJSON_AddBoolToObject(cpu, "valid", false);
                cJSON_AddBoolToObject(cpu, "stale", true);
            }
            cJSON_AddItemToObject(telem, "cpu_temp", cpu);
        }

        // imu_acc_x
        {
            cJSON* ax = cJSON_CreateObject();
            bool stale = true;
            if (snap.has_last_imu) {
                const uint32_t age = (now_ms >= snap.last_imu.timestamp_ms) ? (now_ms - snap.last_imu.timestamp_ms) : 0;
                stale = age > 700;
            }
            if (snap.has_last_imu && !stale) {
                cJSON_AddNumberToObject(ax, "value", (double)snap.last_imu.ax_g);
                cJSON_AddNumberToObject(ax, "uptime_ms", (double)snap.last_imu.timestamp_ms);
                cJSON_AddBoolToObject(ax, "valid", true);
                cJSON_AddBoolToObject(ax, "stale", false);
            } else {
                cJSON_AddNullToObject(ax, "value");
                cJSON_AddNumberToObject(ax, "uptime_ms", (double)now_ms);
                cJSON_AddBoolToObject(ax, "valid", false);
                cJSON_AddBoolToObject(ax, "stale", true);
            }
            cJSON_AddItemToObject(telem, "imu_acc_x", ax);
        }

        cJSON_AddItemToObject(data, "telemetry", telem);
        cJSON_AddItemToObject(root, "data", data);

        char* json = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        if (json == nullptr) {
            break;
        }

        // FIX: задача "sse" падала с Stack protection fault внутри `_vfprintf_r` (snprintf),
        // что приводило к панике/ребуту и выглядело как "отвал Wi‑Fi" при открытии экрана.
        // Не формируем большую строку SSE в один буфер на стеке — отправляем chunk'ами.
        char id_line[32];
        const int id_n = snprintf(id_line, sizeof(id_line), "id: %" PRIu32 "\n", ctx->seq);
        const size_t json_len = strlen(json);
        const esp_err_t err =
            (id_n <= 0 || id_n >= (int)sizeof(id_line)) ? ESP_FAIL
            : (httpd_resp_send_chunk(ctx->req, id_line, id_n) != ESP_OK) ? ESP_FAIL
            : (httpd_resp_send_chunk(ctx->req, "data: ", 6) != ESP_OK) ? ESP_FAIL
            : (httpd_resp_send_chunk(ctx->req, json, (ssize_t)json_len) != ESP_OK) ? ESP_FAIL
            : (httpd_resp_send_chunk(ctx->req, "\n\n", 2) != ESP_OK) ? ESP_FAIL
            : ESP_OK;
        free(json);
        if (err != ESP_OK) {
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(250));
    }

    (void)httpd_resp_send_chunk(ctx->req, nullptr, 0);
    (void)httpd_req_async_handler_complete(ctx->req);
    portENTER_CRITICAL(&s_sse_lock);
    s_sse_active = false;
    portEXIT_CRITICAL(&s_sse_lock);
    free(ctx);
    vTaskDelete(nullptr);
}

static esp_err_t api_telemetry_sse_get_(httpd_req_t* req)
{
    // Only one SSE client at a time (prevents task/memory exhaustion).
    bool allow = false;
    portENTER_CRITICAL(&s_sse_lock);
    if (!s_sse_active) {
        s_sse_active = true;
        allow = true;
    }
    portEXIT_CRITICAL(&s_sse_lock);
    if (!allow) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "sse busy");
    }

    httpd_resp_set_type(req, "text/event-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "Connection", "keep-alive");

    httpd_req_t* async_req = nullptr;
    const esp_err_t err = httpd_req_async_handler_begin(req, &async_req);
    if (err != ESP_OK) {
        portENTER_CRITICAL(&s_sse_lock);
        s_sse_active = false;
        portEXIT_CRITICAL(&s_sse_lock);
        return ESP_FAIL;
    }

    sse_ctx_t* ctx = (sse_ctx_t*)calloc(1, sizeof(sse_ctx_t));
    if (ctx == nullptr) {
        (void)httpd_req_async_handler_complete(async_req);
        portENTER_CRITICAL(&s_sse_lock);
        s_sse_active = false;
        portEXIT_CRITICAL(&s_sse_lock);
        return ESP_ERR_NO_MEM;
    }
    ctx->req = async_req;
    ctx->seq = 0;

    // Run SSE loop on a separate task (so server can continue serving POST requests).
    // FIX: увеличиваем стек, т.к. ранее были ребуты (stack protection fault) в задаче "sse".
    if (xTaskCreate(sse_task_, "sse", 8192, ctx, 5, nullptr) != pdPASS) {
        free(ctx);
        (void)httpd_req_async_handler_complete(async_req);
        portENTER_CRITICAL(&s_sse_lock);
        s_sse_active = false;
        portEXIT_CRITICAL(&s_sse_lock);
        return ESP_FAIL;
    }

    return ESP_OK;
}

// ---- Handlers registration ----

static httpd_uri_t s_api_schema = {.uri = "/api/schema", .method = HTTP_GET, .handler = api_schema_get_, .user_ctx = nullptr};
static httpd_uri_t s_api_state = {.uri = "/api/state", .method = HTTP_GET, .handler = api_state_get_, .user_ctx = nullptr};
static httpd_uri_t s_api_mode = {.uri = "/api/mode", .method = HTTP_POST, .handler = api_mode_post_, .user_ctx = nullptr};
static httpd_uri_t s_api_settings = {.uri = "/api/settings", .method = HTTP_POST, .handler = api_settings_post_, .user_ctx = nullptr};
static httpd_uri_t s_api_action = {.uri = "/api/action", .method = HTTP_POST, .handler = api_action_post_, .user_ctx = nullptr};
static httpd_uri_t s_api_sse = {.uri = "/api/telemetry/stream", .method = HTTP_GET, .handler = api_telemetry_sse_get_, .user_ctx = nullptr};

static httpd_uri_t s_static = {.uri = "/*", .method = HTTP_GET, .handler = static_get_, .user_ctx = nullptr};

// ---- Public: start ----

bool start(const config_t& cfg)
{
    if (s_started) {
        return true;
    }

    s_cfg = cfg;

    if (s_cfg.request_queue == nullptr) {
        ESP_LOGE(TAG, "request_queue is NULL");
        return false;
    }
    if (s_cfg.fs_partition_label == nullptr) s_cfg.fs_partition_label = "storage";
    if (s_cfg.fs_base_path == nullptr) s_cfg.fs_base_path = "/www";
    if (s_cfg.ap_ssid_default == nullptr) s_cfg.ap_ssid_default = "KonkiLED";

    s_snapshot_mu = xSemaphoreCreateMutex();
    if (s_snapshot_mu == nullptr) {
        ESP_LOGE(TAG, "OOM: snapshot mutex");
        return false;
    }

    // Init NVS early (for system settings and later user settings persist)
    (void)nvs_init_once();

    // Apply initial system settings (from app) to runtime and start Wi-Fi.
    s_system_runtime = cfg.system_initial;
    (void)system_settings_validate_(&s_system_runtime, nullptr);

    const WifiMode mode = s_system_runtime.wifi_mode;
    bool ok = true;
    if (mode == WifiMode::Ap) {
        ok = wifi_start_softap_(s_system_runtime, s_cfg.ap_ssid_default);
    } else if (mode == WifiMode::Sta) {
        ok = wifi_start_sta_(s_system_runtime);
    } else { // ApSta
        ok = wifi_start_apsta_(s_system_runtime, s_cfg.ap_ssid_default);
    }
    if (!ok) {
        // Fail-safe: always provide AP access for recovery.
        ESP_LOGW(TAG, "wifi start failed, fallback to AP");
        ok = wifi_start_softap_(s_system_runtime, s_cfg.ap_ssid_default);
        if (!ok) {
            ESP_LOGE(TAG, "wifi start failed (AP fallback)");
            return false;
        }
    }

    if (!littlefs_mount_(s_cfg.fs_partition_label, s_cfg.fs_base_path)) {
        ESP_LOGW(TAG, "LittleFS not mounted; static UI may not work");
    }

    httpd_config_t http_cfg = HTTPD_DEFAULT_CONFIG();
    http_cfg.max_uri_handlers = 20;
    http_cfg.lru_purge_enable = true;
    http_cfg.uri_match_fn = httpd_uri_match_wildcard;
    http_cfg.keep_alive_enable = true;
    http_cfg.keep_alive_idle = 15;
    http_cfg.keep_alive_interval = 10;
    http_cfg.keep_alive_count = 3;

    ESP_LOGI(TAG, "Starting HTTP server on port %d", http_cfg.server_port);
    if (httpd_start(&s_server, &http_cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return false;
    }

    // API handlers
    (void)httpd_register_uri_handler(s_server, &s_api_schema);
    (void)httpd_register_uri_handler(s_server, &s_api_state);
    (void)httpd_register_uri_handler(s_server, &s_api_mode);
    (void)httpd_register_uri_handler(s_server, &s_api_settings);
    (void)httpd_register_uri_handler(s_server, &s_api_action);
    (void)httpd_register_uri_handler(s_server, &s_api_sse);
    // Static/fallback (register last)
    (void)httpd_register_uri_handler(s_server, &s_static);

    s_started = true;
    return true;
}

// ---- Public: reply ----

void reply_ok(request_t* req, uint32_t settings_revision, PersistPolicy persist)
{
    if (req == nullptr || req->http_req_async == nullptr) {
        return;
    }
    httpd_req_t* r = (httpd_req_t*)req->http_req_async;

    cJSON* data = cJSON_CreateObject();
    cJSON_AddBoolToObject(data, "ok", true);
    cJSON_AddBoolToObject(data, "applied", true);
    cJSON_AddStringToObject(data, "persist", persist_to_str(persist));

    (void)http_send_ok_(r, data, settings_revision);
    (void)httpd_req_async_handler_complete(r);
    delete req;
}

void reply_error(request_t* req, const char* code, const char* message, uint32_t settings_revision)
{
    if (req == nullptr || req->http_req_async == nullptr) {
        return;
    }
    httpd_req_t* r = (httpd_req_t*)req->http_req_async;
    (void)http_send_error_(r, code, message, settings_revision);
    (void)httpd_req_async_handler_complete(r);
    delete req;
}

} // namespace konki::web

