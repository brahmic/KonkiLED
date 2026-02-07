/*
 * KonkiLED Web layer (app adapter): Wi-Fi + HTTP server + SPA static + API + SSE.
 *
 * This is an "app/UI adapter" layer: it may use ESP-IDF headers, but must not
 * leak ESP-IDF details into `core`. `core` remains ESP-IDF free.
 */

#pragma once

#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "konki_core.hpp"
#include "konki_platform.h"

namespace konki::web {

static constexpr uint32_t kSchemaVersion = 1;
static constexpr uint32_t kSettingsVersion = 3;

// Max number of settings commands produced by a single HTTP request.
static constexpr uint32_t kMaxCommandsPerRequest = 24;

static constexpr uint32_t kWifiSsidMaxLen = 32;
static constexpr uint32_t kWifiPassMaxLen = 64;

enum class WifiMode : uint8_t {
    Ap = 0,
    Sta = 1,
    ApSta = 2,
};

enum class PersistPolicy : uint8_t {
    None = 0,
    Debounced = 1,
    Manual = 2,
};

enum class RequestType : uint8_t {
    SetMode = 0,
    ApplySettings = 1,
    Action = 2,
};

// System settings (scope=system, persist=manual)
typedef struct {
    WifiMode wifi_mode; // AP / STA / AP+STA
    char ap_ssid[kWifiSsidMaxLen + 1];
    char ap_password[kWifiPassMaxLen + 1];
    char sta_ssid[kWifiSsidMaxLen + 1];
    char sta_password[kWifiPassMaxLen + 1];
} system_settings_t;

// Minimal persist status for UI.
typedef struct {
    bool user_dirty;
    bool user_saving;
    bool system_dirty;
} persist_state_t;

// Snapshot used by HTTP GET endpoints (no direct access to `core` from HTTP handlers).
typedef struct {
    konki_platform_caps_t caps;

    uint32_t settings_revision;
    user_settings_t user; // includes current mode + all mode params
    system_settings_t system;
    persist_state_t persist;

    // Motion/IMU telemetry (optional; depends on caps.has_imu)
    motion_metrics_t motion;
    konki_imu_sample_t last_imu;
    bool has_last_imu;

    // CPU temperature telemetry (optional)
    float cpu_temp_c;
    bool cpu_temp_available;
    bool cpu_temp_valid;
} snapshot_t;

// Request produced by HTTP POST handlers and consumed by `app` loop.
typedef struct {
    // Opaque pointer to async HTTP request copy. Owned by konki_web.
    void* http_req_async;

    RequestType type;
    PersistPolicy persist;

    // Commands to apply to core (single-writer: app loop).
    uint8_t cmd_count;
    settings_command_t cmds[kMaxCommandsPerRequest];

    // System settings staged changes
    uint32_t system_patch_mask;
    system_settings_t system_patch;

    // Actions
    bool action_reboot;
    bool action_settings_commit_system;
} request_t;

enum SystemPatchMask : uint32_t {
    kSysPatchWifiMode = 1u << 0,
    kSysPatchApSsid = 1u << 1,
    kSysPatchApPassword = 1u << 2,
    kSysPatchStaSsid = 1u << 3,
    kSysPatchStaPassword = 1u << 4,
};

typedef struct {
    // Where konki_web will push parsed POST requests for `app` to apply.
    QueueHandle_t request_queue;

    // LittleFS mount
    const char* fs_partition_label; // usually "storage"
    const char* fs_base_path;       // e.g. "/www"

    // SoftAP defaults (system setting may override after load/commit)
    const char* ap_ssid_default;    // e.g. "KonkiLED"

    // Initial system settings to use for Wi-Fi/AP at startup.
    system_settings_t system_initial;
} config_t;

// Start Wi-Fi + LittleFS + HTTP server.
// Returns true on success.
bool start(const config_t& cfg);

// Update the current snapshot (called from app loop).
void update_snapshot(const snapshot_t& snap);

// One-shot event: STA connected (got IP).
// Returns true once per connection event.
bool take_sta_connected_event();

// Called from app loop to finish an async HTTP request with a JSON response.
void reply_ok(request_t* req, uint32_t settings_revision, PersistPolicy persist);
void reply_error(request_t* req, const char* code, const char* message, uint32_t settings_revision);

// Apply system settings that affect Web/Wi-Fi runtime (e.g., update SoftAP SSID).
void apply_system_settings(const system_settings_t& s);

// NVS helpers (used by app layer).
bool nvs_init_once();
bool nvs_load_system_settings(system_settings_t* out);
bool nvs_save_system_settings(const system_settings_t& s);
bool nvs_load_user_settings(user_settings_t* out);
bool nvs_save_user_settings(const user_settings_t& s);

} // namespace konki::web

