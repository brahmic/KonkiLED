/*
 * KonkiLED core skeleton implementation (Gate 1).
 */

#include "konki_core.hpp"

#include <math.h>
#include <stdlib.h>

namespace konki {

static uint8_t clamp_u8(uint32_t v, uint32_t lo, uint32_t hi)
{
    if (v < lo) return (uint8_t)lo;
    if (v > hi) return (uint8_t)hi;
    return (uint8_t)v;
}

static uint32_t u32_min(uint32_t a, uint32_t b)
{
    return (a < b) ? a : b;
}

static konki_rgb8_t hsv_to_rgb(uint16_t hue_deg, uint8_t sat, uint8_t val)
{
    hue_deg = (uint16_t)(hue_deg % 360);
    const uint32_t region = hue_deg / 60; // 0..5
    const uint32_t rem = hue_deg % 60;    // 0..59

    const uint32_t p = ((uint32_t)val * (255 - sat)) / 255;
    const uint32_t q = ((uint32_t)val * (255 - ((uint32_t)sat * rem) / 60)) / 255;
    const uint32_t t = ((uint32_t)val * (255 - ((uint32_t)sat * (60 - rem)) / 60)) / 255;

    uint32_t r = 0;
    uint32_t g = 0;
    uint32_t b = 0;
    switch (region) {
        case 0: r = val; g = t;   b = p;   break;
        case 1: r = q;   g = val; b = p;   break;
        case 2: r = p;   g = val; b = t;   break;
        case 3: r = p;   g = q;   b = val; break;
        case 4: r = t;   g = p;   b = val; break;
        case 5: r = val; g = p;   b = q;   break;
        default: r = val; g = p; b = q; break;
    }

    const konki_rgb8_t out = {
        .r = (uint8_t)r,
        .g = (uint8_t)g,
        .b = (uint8_t)b,
    };
    return out;
}

Core::~Core()
{
    if (frame_ != nullptr) {
        free(frame_);
        frame_ = nullptr;
    }
    frame_capacity_ = 0;
}

void Core::init(const konki_platform_caps_t& caps)
{
    caps_ = caps;

    // Allocate frame buffer once (capacity == physical strip length).
    frame_capacity_ = caps_.led_count_physical;
    if (frame_capacity_ != 0) {
        frame_ = (konki_rgb8_t*)calloc(frame_capacity_, sizeof(konki_rgb8_t));
    }

    // Defaults for MVP (Gate 3): simple rainbow with a global brightness limiter.
    settings_.led_count = (caps_.led_count_physical != 0) ? caps_.led_count_physical : 0;
    settings_.max_brightness_pct = 30; // safe default
    settings_.mode = ModeId::Rainbow;
    settings_.forward_axis = ForwardAxis::Y;
    settings_.forward_sign = 1;

    clamp_settings_();
}

void Core::tick(uint32_t now_ms, uint32_t dt_ms)
{
    (void)now_ms;
    (void)dt_ms;

    if (frame_ == nullptr) {
        return;
    }

    clamp_settings_();
    const uint32_t n = settings_.led_count;
    if (n == 0) {
        return;
    }

    // Effects (Stage 3 MVP): static + rainbow.
    switch (settings_.mode) {
        case ModeId::Static:
            render_static_(n);
            break;
        case ModeId::Rainbow:
            render_rainbow_(n);
            break;
        default:
            // Other modes will be added later; for now fallback to rainbow.
            render_rainbow_(n);
            break;
    }

    apply_max_brightness_(n);

    // Output frame via platform (platform will also clamp to physical length and clear tail).
    (void)konki_platform_led_write_frame(frame_, n);
}

uint32_t Core::settings_revision() const
{
    return settings_revision_;
}

user_settings_t Core::settings_snapshot() const
{
    return settings_;
}

void Core::clamp_settings_()
{
    const uint32_t physical = caps_.led_count_physical;
    if (physical != 0) {
        settings_.led_count = u32_min(settings_.led_count, physical);
    }
    settings_.max_brightness_pct = clamp_u8(settings_.max_brightness_pct, 0, 100);
    if (settings_.forward_sign != 1 && settings_.forward_sign != -1) {
        settings_.forward_sign = 1;
    }
    switch (settings_.forward_axis) {
        case ForwardAxis::X:
        case ForwardAxis::Y:
        case ForwardAxis::Z:
            break;
        default:
            settings_.forward_axis = ForwardAxis::Y;
            break;
    }
}

void Core::render_static_(uint32_t n)
{
    // MVP default static color (can be made configurable later).
    const konki_rgb8_t c = {.r = 255, .g = 255, .b = 255};
    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

void Core::render_rainbow_(uint32_t n)
{
    // Simple rainbow gradient; hue shifts over time.
    for (uint32_t i = 0; i < n; i++) {
        const uint16_t hue = (uint16_t)((rainbow_base_hue_ + (i * 360U) / n) % 360U);
        frame_[i] = hsv_to_rgb(hue, 255, 255);
    }

    rainbow_base_hue_ = (uint16_t)((rainbow_base_hue_ + 3) % 360);
}

void Core::apply_max_brightness_(uint32_t n)
{
    const uint8_t br = settings_.max_brightness_pct; // already clamped 0..100
    if (br >= 100) {
        return;
    }

    for (uint32_t i = 0; i < n; i++) {
        konki_rgb8_t c = frame_[i];
        c.r = (uint8_t)(((uint32_t)c.r * br + 50) / 100);
        c.g = (uint8_t)(((uint32_t)c.g * br + 50) / 100);
        c.b = (uint8_t)(((uint32_t)c.b * br + 50) / 100);
        frame_[i] = c;
    }
}

void Core::on_imu_sample(const konki_imu_sample_t& s)
{
    // IMU sample dt for filters (ms). Clamp to sane bounds.
    uint32_t dt_ms = 10;
    if (last_imu_ms_ != 0) {
        dt_ms = s.timestamp_ms - last_imu_ms_;
        if (dt_ms == 0) dt_ms = 1;
        if (dt_ms > 100) dt_ms = 100;
    }
    last_imu_ms_ = s.timestamp_ms;

    // Low-pass gravity estimate (EMA). tau ~= 0.4s is a good practical default.
    const float gravity_tau_ms = 400.0f;
    const float alpha_g = (float)dt_ms / (gravity_tau_ms + (float)dt_ms);
    g_est_x_ = g_est_x_ + alpha_g * (s.ax_g - g_est_x_);
    g_est_y_ = g_est_y_ + alpha_g * (s.ay_g - g_est_y_);
    g_est_z_ = g_est_z_ + alpha_g * (s.az_g - g_est_z_);

    const float dax = s.ax_g - g_est_x_;
    const float day = s.ay_g - g_est_y_;
    const float daz = s.az_g - g_est_z_;

    const float dyn_mag = sqrtf(dax * dax + day * day + daz * daz); // g
    const float gyro_mag = sqrtf(s.gx_dps * s.gx_dps + s.gy_dps * s.gy_dps + s.gz_dps * s.gz_dps); // deg/s

    // Forward acceleration (gravity removed, approx) along configured axis/sign.
    float a_axis = 0.0f;
    switch (settings_.forward_axis) {
        case ForwardAxis::X: a_axis = dax; break;
        case ForwardAxis::Y: a_axis = day; break;
        case ForwardAxis::Z: a_axis = daz; break;
        default: a_axis = day; break;
    }
    a_forward_g_ = a_axis * (float)settings_.forward_sign;

    // Activity (0..1): combine accel dynamics + gyro magnitude, then smooth.
    const float dyn_norm = dyn_mag / 0.35f;   // ~0.35g -> 1.0
    const float gyro_norm = gyro_mag / 200.0f; // ~200 dps -> 1.0
    float target = fmaxf(dyn_norm, gyro_norm);
    if (target < 0.0f) target = 0.0f;
    if (target > 1.0f) target = 1.0f;

    const float activity_tau_ms = 200.0f;
    const float alpha_a = (float)dt_ms / (activity_tau_ms + (float)dt_ms);
    activity_ = activity_ + alpha_a * (target - activity_);

    // Stationary detection with hysteresis + hold time.
    //
    // Tuning knobs (Stage 4):
    // - If `is_stationary` occasionally flips to 0 when you stand still, increase:
    //     - `stationary_exit_mult` (raises "exit stationary" thresholds)
    //     - and/or `stationary_exit_hold_ms` (requires sustained "high" motion)
    // - If `is_stationary` is too slow to return to 1 after you stop moving, reduce:
    //     - `stationary_enter_hold_ms`
    const float stationary_exit_mult = 1.0f;         // 1.0 = base; 1.2..1.6 = less sensitive to spikes
    const uint32_t stationary_exit_hold_ms = 80;     // ms: "high-hold" before leaving stationary
    const uint32_t stationary_enter_hold_ms = 500;   // ms: "low-hold" before returning to stationary

    const float stationary_dyn_low_g = 0.03f;        // g
    const float stationary_gyro_low_dps = 5.0f;      // deg/s
    const float stationary_dyn_high_g = 0.06f * stationary_exit_mult;
    const float stationary_gyro_high_dps = 15.0f * stationary_exit_mult;

    const bool low = (dyn_mag < stationary_dyn_low_g) && (gyro_mag < stationary_gyro_low_dps);
    const bool high = (dyn_mag > stationary_dyn_high_g) || (gyro_mag > stationary_gyro_high_dps);

    if (is_stationary_) {
        if (high) {
            moving_hold_ms_ += dt_ms;
            if (moving_hold_ms_ >= stationary_exit_hold_ms) {
                is_stationary_ = false;
                moving_hold_ms_ = 0;
                stationary_hold_ms_ = 0;
            }
        } else {
            moving_hold_ms_ = 0;
        }
    } else {
        if (low) {
            stationary_hold_ms_ += dt_ms;
            if (stationary_hold_ms_ >= stationary_enter_hold_ms) {
                is_stationary_ = true;
                stationary_hold_ms_ = 0;
                moving_hold_ms_ = 0;
            }
        } else {
            stationary_hold_ms_ = 0;
        }
    }
}

motion_metrics_t Core::motion_snapshot() const
{
    const motion_metrics_t m = {
        .activity = activity_,
        .is_stationary = is_stationary_,
        .a_forward_g = a_forward_g_,
    };
    return m;
}

ApplyStatus Core::apply_command(const settings_command_t& cmd)
{
    // Apply-by-command for unified Settings API (single-writer lives in app layer).
    user_settings_t next = settings_;

    switch (cmd.type) {
        case SettingsCommandType::SetMode: {
            next.mode = cmd.mode;
            break;
        }
        case SettingsCommandType::SetMaxBrightnessPct: {
            next.max_brightness_pct = cmd.max_brightness_pct;
            break;
        }
        case SettingsCommandType::SetLedCount: {
            next.led_count = cmd.led_count;
            break;
        }
        case SettingsCommandType::SetForwardAxis: {
            next.forward_axis = cmd.forward_axis;
            break;
        }
        case SettingsCommandType::SetForwardSign: {
            next.forward_sign = cmd.forward_sign;
            break;
        }
        default:
            return ApplyStatus::Invalid;
    }

    // Clamp "без фанатизма"
    const user_settings_t prev = settings_;
    settings_ = next;
    clamp_settings_();

    const bool changed =
        (settings_.led_count != prev.led_count) ||
        (settings_.max_brightness_pct != prev.max_brightness_pct) ||
        (settings_.mode != prev.mode) ||
        (settings_.forward_axis != prev.forward_axis) ||
        (settings_.forward_sign != prev.forward_sign);

    if (!changed) {
        return ApplyStatus::NoChange;
    }

    settings_revision_++;
    return ApplyStatus::Applied;
}

} // namespace konki

