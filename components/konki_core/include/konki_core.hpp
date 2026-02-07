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

static constexpr uint8_t kColorCycleMaxColors = 8;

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
    uint8_t max_brightness_pct;  // 0..100 (global max brightness cap for any mode)
    ModeId mode;
    ForwardAxis forward_axis;    // for motion service (later)
    int8_t forward_sign;         // +1 or -1

    // Mode params (MVP).
    //
    // Static
    konki_rgb8_t static_color;
    uint8_t static_brightness_pct; // 0..100

    // ColorCycle
    uint32_t color_cycle_interval_ms;     // >0 (how fast colors are changing)
    uint8_t color_cycle_brightness_pct;   // 0..100
    uint8_t color_cycle_color_count;      // 1..kColorCycleMaxColors
    konki_rgb8_t color_cycle_colors[kColorCycleMaxColors];

    // Rainbow
    uint8_t rainbow_brightness_pct; // 0..100
    uint8_t rainbow_speed_pct;      // 0..100 (0 = static, 100 = fastest)

    // DynamicDirection
    konki_rgb8_t dyn_dir_color_forward;
    konki_rgb8_t dyn_dir_color_backward;
    konki_rgb8_t dyn_dir_color_idle;     // цвет в покое
    uint8_t dyn_dir_brightness_pct;    // 0..100
    uint8_t dyn_dir_sensitivity_pct;   // 0..100
    bool dyn_dir_adaptive_brightness;  // if true: use min/max based on "speed" (motion envelope)
    uint8_t dyn_dir_min_brightness_pct; // 0..100
    uint8_t dyn_dir_max_brightness_pct; // 0..100

    // DynamicSpeed
    uint8_t dyn_speed_brightness_pct;   // 0..100
    uint8_t dyn_speed_sensitivity_pct;  // 0..100

    // DynamicBrightnessUp/Down (shared params)
    konki_rgb8_t dyn_brightness_color;
    uint8_t dyn_brightness_min_pct;        // 0..100
    uint8_t dyn_brightness_max_pct;        // 0..100
    uint8_t dyn_brightness_sensitivity_pct; // 0..100
} user_settings_t;

enum class SettingsCommandType : uint8_t {
    SetMode = 0,
    SetMaxBrightnessPct = 1,
    SetLedCount = 2,
    SetForwardAxis = 3,
    SetForwardSign = 4,

    // ColorCycle
    SetColorCycleIntervalMs = 5,
    SetColorCycleBrightnessPct = 6,
    SetColorCycleColorCount = 7,
    SetColorCycleColorAt = 8,

    // Static
    SetStaticColor = 9,
    SetStaticBrightnessPct = 10,

    // Rainbow
    SetRainbowSpeedPct = 11,
    SetRainbowBrightnessPct = 12,

    // DynamicDirection
    SetDynamicDirectionColorForward = 13,
    SetDynamicDirectionColorBackward = 14,
    SetDynamicDirectionColorIdle = 15,
    SetDynamicDirectionBrightnessPct = 16,
    SetDynamicDirectionSensitivityPct = 17,

    // DynamicSpeed
    SetDynamicSpeedBrightnessPct = 18,
    SetDynamicSpeedSensitivityPct = 19,

    // DynamicBrightnessUp/Down
    SetDynamicBrightnessColor = 20,
    SetDynamicBrightnessMinBrightnessPct = 21,
    SetDynamicBrightnessMaxBrightnessPct = 22,
    SetDynamicBrightnessSensitivityPct = 23,

    // DynamicDirection (adaptive brightness)
    SetDynamicDirectionAdaptiveBrightness = 24,
    SetDynamicDirectionMinBrightnessPct = 25,
    SetDynamicDirectionMaxBrightnessPct = 26,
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

    // For ColorCycle commands
    uint32_t color_cycle_interval_ms;
    uint8_t color_cycle_brightness_pct;
    uint8_t color_cycle_color_count;
    uint8_t color_cycle_color_index;
    konki_rgb8_t color_cycle_color;

    // For Static
    konki_rgb8_t static_color;
    uint8_t static_brightness_pct;

    // For Rainbow
    uint8_t rainbow_speed_pct;
    uint8_t rainbow_brightness_pct;

    // For DynamicDirection
    konki_rgb8_t dyn_dir_color_forward;
    konki_rgb8_t dyn_dir_color_backward;
    konki_rgb8_t dyn_dir_color_idle;
    uint8_t dyn_dir_brightness_pct;
    uint8_t dyn_dir_sensitivity_pct;
    bool dyn_dir_adaptive_brightness;
    uint8_t dyn_dir_min_brightness_pct;
    uint8_t dyn_dir_max_brightness_pct;

    // For DynamicSpeed
    uint8_t dyn_speed_brightness_pct;
    uint8_t dyn_speed_sensitivity_pct;

    // For DynamicBrightnessUp/Down
    konki_rgb8_t dyn_brightness_color;
    uint8_t dyn_brightness_min_pct;
    uint8_t dyn_brightness_max_pct;
    uint8_t dyn_brightness_sensitivity_pct;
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
    ApplyStatus set_settings_snapshot(const user_settings_t& settings);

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
    uint32_t rainbow_phase_mdeg_ = 0;
    uint32_t color_cycle_t_ms_ = 0;
    ModeId last_mode_ = ModeId::Rainbow;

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
    float v_forward_est_ = 0.0f; // crude forward "quasi-velocity" estimate for dynamic modes (arbitrary units)
    float v_forward_disp_ = 0.0f; // smoothed display value for dynamic modes ([-1..1] after normalization)

    // Motion "display-grade" signals (для UX динамических режимов).
    // Все параметры фильтров/порогов вынесены в `src/motion/motion_tuning.hpp` с комментариями.
    float v_forward_color_disp_ = 0.0f; // [-1..1] направление для цвета (hold в deadband + slew)
    float speed_disp_ = 0.0f;           // [0..1] псевдо-скорость (envelope |dir| с attack/release)
    float activity_disp_ = 0.0f;        // [0..1] сглаженная активность (на всякий случай для будущих эффектов)
    bool motion_idle_ = true;           // true, если считаем устройство в покое (для UI-логики)
    uint32_t idle_enter_hold_ms_ = 0;
    uint32_t idle_exit_hold_ms_ = 0;

    void clamp_settings_();
    void update_motion_display_(uint32_t dt_ms);

    void render_static_(uint32_t n);
    void render_color_cycle_(uint32_t n, uint32_t dt_ms);
    void render_rainbow_(uint32_t n, uint32_t dt_ms);
    void render_dynamic_direction_(uint32_t n, uint32_t dt_ms);
    void render_dynamic_speed_(uint32_t n, uint32_t dt_ms);
    uint8_t render_dynamic_brightness_(uint32_t n, bool invert);
    void apply_max_brightness_(uint32_t n, uint8_t mode_brightness_pct);
};

} // namespace konki

