/*
 * KonkiLED core (C++) public entry point.
 *
 * The core must not include ESP-IDF headers. It talks to hardware only via
 * the C-ABI contract from `konki_platform.h`.
 */

#pragma once

#include <stdint.h>

#include "konki_platform.h"

namespace konki {

// --- Settings & commands (Gate 1 "commands" API) ---

enum class ModeId : uint8_t {
    Static = 0,
    ColorCycle = 1,
    Rainbow = 2,
    DynamicDirection = 3,
    DynamicSpeed = 4,
    DynamicBrightnessUp = 5,
    DynamicBrightnessDown = 6,
};

enum class ForwardAxis : uint8_t {
    X = 0,
    Y = 1,
    Z = 2,
};

typedef struct {
    uint32_t led_count;          // logical (<= physical)
    uint8_t max_brightness_pct;  // 0..100 (global limiter)
    ModeId mode;
    ForwardAxis forward_axis;    // for motion service (later)
    int8_t forward_sign;         // +1 or -1
} user_settings_t;

enum class SettingsCommandType : uint8_t {
    SetMode = 0,
    SetMaxBrightnessPct = 1,
    SetLedCount = 2,
    SetForwardAxis = 3,
    SetForwardSign = 4,
};

typedef struct {
    SettingsCommandType type;

    // For SetMode
    ModeId mode;

    // For SetMaxBrightnessPct
    uint8_t max_brightness_pct;

    // For SetLedCount
    uint32_t led_count;

    // For SetForwardAxis / SetForwardSign
    ForwardAxis forward_axis;
    int8_t forward_sign;
} settings_command_t;

enum class ApplyStatus : uint8_t {
    Applied = 0,
    NoChange = 1,
    Invalid = 2,
};

// --- Motion metrics (Stage 4) ---

typedef struct {
    float activity;       // 0..1
    bool is_stationary;   // true if stable / low motion
    float a_forward_g;    // forward acceleration (g), gravity removed (approx.)
} motion_metrics_t;

class Core final {
public:
    ~Core();

    void init(const konki_platform_caps_t& caps);
    void tick(uint32_t now_ms, uint32_t dt_ms);

    uint32_t settings_revision() const;
    user_settings_t settings_snapshot() const;
    ApplyStatus apply_command(const settings_command_t& cmd);

    void on_imu_sample(const konki_imu_sample_t& sample);
    motion_metrics_t motion_snapshot() const;

private:
    konki_platform_caps_t caps_{};
    user_settings_t settings_{};
    uint32_t settings_revision_ = 0;

    // Frame buffer (RGB) owned by core; capacity == led_count_physical.
    konki_rgb8_t* frame_ = nullptr;
    uint32_t frame_capacity_ = 0;

    // Effect state (MVP)
    uint16_t rainbow_base_hue_ = 0; // 0..359

    // Motion state (Stage 4)
    uint32_t last_imu_ms_ = 0;
    float g_est_x_ = 0.0f;
    float g_est_y_ = 0.0f;
    float g_est_z_ = 1.0f;
    float activity_ = 0.0f;
    bool is_stationary_ = true;
    float a_forward_g_ = 0.0f;
    uint32_t stationary_hold_ms_ = 0;
    uint32_t moving_hold_ms_ = 0;

    void clamp_settings_();

    void render_static_(uint32_t n);
    void render_rainbow_(uint32_t n);
    void apply_max_brightness_(uint32_t n);
};

} // namespace konki

