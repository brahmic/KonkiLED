/*
 * KonkiLED core skeleton implementation (Gate 1).
 */

#include "konki_core.hpp"

#include <math.h>
#include <stdlib.h>

namespace konki {

// --- Stage 5 tuning knobs (MVP defaults) ---
// NOTE: These values are in "practical units" (g, deg/s, ms), tuned empirically.
// You can change them later without touching the overall architecture.
static const float V_FORWARD_EST_MAX = 0.60f; // max abs value of v_forward_est_ (g*s), used for normalization/clamping

// System-level tuning knobs for dynamic modes (debug/calibration).
// These are NOT user settings (UI doesn't need to know), but help adapt to different mounting,
// skating style, or IMU noise without rewriting formulas.
static const float DYN_FORWARD_INPUT_GAIN = 1.8f;  // scales v_forward_disp_ before sensitivity shaping (direction/speed)
static const float DYN_ACTIVITY_INPUT_GAIN = 1.0f; // scales activity_ before sensitivity shaping (brightness up/down)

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

static float clamp_f(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float smoothstep(float t)
{
    t = clamp_f(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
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

static konki_rgb8_t rgb_lerp(const konki_rgb8_t& a, const konki_rgb8_t& b, float t)
{
    t = clamp_f(t, 0.0f, 1.0f);
    const float it = 1.0f - t;

    konki_rgb8_t out = {};
    out.r = (uint8_t)(it * (float)a.r + t * (float)b.r + 0.5f);
    out.g = (uint8_t)(it * (float)a.g + t * (float)b.g + 0.5f);
    out.b = (uint8_t)(it * (float)a.b + t * (float)b.b + 0.5f);
    return out;
}

static bool rgb_equal(const konki_rgb8_t& a, const konki_rgb8_t& b)
{
    return (a.r == b.r) && (a.g == b.g) && (a.b == b.b);
}

typedef struct {
    // gamma at sensitivity 0% and 100%
    float gamma_lo; // low sensitivity (needs stronger motion)
    float gamma_hi; // high sensitivity (reacts faster)

    // how fast sensitivity influences the curve (0.5 = sqrt, 1.0 = linear)
    float pct_exp;

    // additional input gain (system-level)
    float input_gain;
} sensitivity_shaper_t;

static float sensitivity_shape01(float x01, uint8_t sensitivity_pct, const sensitivity_shaper_t& sh)
{
    x01 = clamp_f(x01, 0.0f, 1.0f);
    const float p = (float)clamp_u8(sensitivity_pct, 0, 100) / 100.0f;
    const float pb = powf(p, (sh.pct_exp > 0.001f) ? sh.pct_exp : 1.0f);

    // gamma decreases with sensitivity (more sensitive => smaller gamma)
    float gamma = sh.gamma_lo + (sh.gamma_hi - sh.gamma_lo) * pb;
    gamma = clamp_f(gamma, 0.05f, 6.0f);

    const float x = clamp_f(x01 * sh.input_gain, 0.0f, 1.0f);
    // NOTE: pow(x, gamma) with gamma<1 expands small inputs (more sensitive).
    return clamp_f(powf(x, gamma), 0.0f, 1.0f);
}

static float sensitivity_shape_signed(float v_signed, uint8_t sensitivity_pct, const sensitivity_shaper_t& sh)
{
    const float v = clamp_f(v_signed, -1.0f, 1.0f);
    const float mag = sensitivity_shape01(fabsf(v), sensitivity_pct, sh);
    return copysignf(mag, v);
}

static uint8_t adaptive_brightness_pct(float activity01,
                                       uint8_t sensitivity_pct,
                                       uint8_t min_br_pct,
                                       uint8_t max_br_pct,
                                       const sensitivity_shaper_t& sh)
{
    float t = sensitivity_shape01(clamp_f(activity01, 0.0f, 1.0f), sensitivity_pct, sh); // 0..1
    if (max_br_pct < min_br_pct) {
        const uint8_t tmp = max_br_pct;
        max_br_pct = min_br_pct;
        min_br_pct = tmp;
    }
    const uint8_t br = (uint8_t)(min_br_pct + (uint8_t)((float)(max_br_pct - min_br_pct) * t + 0.5f));
    return br;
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
    settings_.max_brightness_pct = 100; // safe default
    settings_.mode = ModeId::Rainbow;
    settings_.forward_axis = ForwardAxis::Y;
    settings_.forward_sign = 1;

    // Static defaults (MVP)
    settings_.static_color = {255, 255, 255};
    settings_.static_brightness_pct = 100;

    // ColorCycle defaults (MVP)
    settings_.color_cycle_interval_ms = 1200;
    settings_.color_cycle_brightness_pct = 100;
    settings_.color_cycle_color_count = 6;
    settings_.color_cycle_colors[0] = {255, 0, 0};     // red
    settings_.color_cycle_colors[1] = {0, 255, 0};     // green
    settings_.color_cycle_colors[2] = {0, 0, 255};     // blue
    settings_.color_cycle_colors[3] = {255, 255, 0};   // yellow
    settings_.color_cycle_colors[4] = {0, 255, 255};   // cyan
    settings_.color_cycle_colors[5] = {255, 0, 255};   // magenta

    // Rainbow defaults (MVP)
    settings_.rainbow_brightness_pct = 100;
    settings_.rainbow_speed_pct = 30;

    // DynamicDirection defaults (MVP)
    settings_.dyn_dir_color_forward = {0, 96, 255};
    settings_.dyn_dir_color_backward = {255, 0, 0};
    settings_.dyn_dir_brightness_pct = 100;
    settings_.dyn_dir_sensitivity_pct = 60;
    settings_.dyn_dir_adaptive_brightness = false;
    settings_.dyn_dir_min_brightness_pct = 10;
    settings_.dyn_dir_max_brightness_pct = 100;

    // DynamicSpeed defaults (MVP)
    settings_.dyn_speed_brightness_pct = 100;
    settings_.dyn_speed_sensitivity_pct = 60;

    // DynamicBrightness defaults (MVP)
    settings_.dyn_brightness_color = {255, 255, 255};
    settings_.dyn_brightness_min_pct = 10;
    settings_.dyn_brightness_max_pct = 100;
    settings_.dyn_brightness_sensitivity_pct = 60;

    clamp_settings_();

    last_mode_ = settings_.mode;
}

void Core::tick(uint32_t now_ms, uint32_t dt_ms)
{
    if (frame_ == nullptr) {
        return;
    }

    clamp_settings_();
    const uint32_t n = settings_.led_count;
    if (n == 0) {
        return;
    }

    // If IMU is stale (temporarily disconnected / I2C hiccup), degrade motion metrics safely.
    // This keeps dynamic modes stable and prevents "stuck" values.
    if (caps_.has_imu && last_imu_ms_ != 0) {
        const uint32_t stale_ms = now_ms - last_imu_ms_;
        if (stale_ms > 700) {
            activity_ = 0.0f;
            is_stationary_ = true;
            a_forward_g_ = 0.0f;
            v_forward_est_ = 0.0f;
        }
    }

    // Smooth a single "display" value once per frame (used by dynamic modes).
    // This is on top of IMU-side filtering and helps avoid visual flicker.
    if (dt_ms == 0) dt_ms = 1;
    {
        const float target = clamp_f(v_forward_est_ / V_FORWARD_EST_MAX, -1.0f, 1.0f);
        const float tau_ms = 150.0f; // bigger = smoother, smaller = snappier
        const float a = (float)dt_ms / (tau_ms + (float)dt_ms);
        v_forward_disp_ = v_forward_disp_ + a * (target - v_forward_disp_);
        if (fabsf(v_forward_disp_) < 0.0005f) v_forward_disp_ = 0.0f;
    }

    // Reset per-mode state on entry.
    if (settings_.mode != last_mode_) {
        switch (settings_.mode) {
            case ModeId::Rainbow:
                rainbow_base_hue_ = 0;
                rainbow_phase_mdeg_ = 0;
                break;
            case ModeId::ColorCycle:
                color_cycle_t_ms_ = 0;
                break;
            default:
                break;
        }
        last_mode_ = settings_.mode;
    }

    uint8_t mode_brightness_pct = 100; // 0..100 (will be capped by settings_.max_brightness_pct)

    // Effects (Stage 5 MVP): static + rainbow + 4 dynamic variants.
    switch (settings_.mode) {
        case ModeId::Static:
            mode_brightness_pct = settings_.static_brightness_pct;
            render_static_(n);
            break;
        case ModeId::ColorCycle:
            mode_brightness_pct = settings_.color_cycle_brightness_pct;
            render_color_cycle_(n, dt_ms);
            break;
        case ModeId::DynamicDirection:
            if (settings_.dyn_dir_adaptive_brightness) {
                static const sensitivity_shaper_t sh = {
                    .gamma_lo = 2.2f,
                    .gamma_hi = 0.30f,
                    .pct_exp = 0.50f,
                    .input_gain = DYN_ACTIVITY_INPUT_GAIN,
                };
                mode_brightness_pct = adaptive_brightness_pct(
                    activity_,
                    settings_.dyn_dir_sensitivity_pct,
                    settings_.dyn_dir_min_brightness_pct,
                    settings_.dyn_dir_max_brightness_pct,
                    sh);
            } else {
                mode_brightness_pct = settings_.dyn_dir_brightness_pct;
            }
            render_dynamic_direction_(n, dt_ms);
            break;
        case ModeId::DynamicSpeed:
            mode_brightness_pct = settings_.dyn_speed_brightness_pct;
            render_dynamic_speed_(n, dt_ms);
            break;
        case ModeId::DynamicBrightnessUp:
            mode_brightness_pct = render_dynamic_brightness_(n, /*invert=*/false);
            break;
        case ModeId::DynamicBrightnessDown:
            mode_brightness_pct = render_dynamic_brightness_(n, /*invert=*/true);
            break;
        case ModeId::Rainbow:
            mode_brightness_pct = settings_.rainbow_brightness_pct;
            render_rainbow_(n, dt_ms);
            break;
        default:
            // Unknown mode: fallback to rainbow.
            mode_brightness_pct = settings_.rainbow_brightness_pct;
            render_rainbow_(n, dt_ms);
            break;
    }

    apply_max_brightness_(n, mode_brightness_pct);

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

    // Static params
    settings_.static_brightness_pct = clamp_u8(settings_.static_brightness_pct, 0, 100);

    // ColorCycle params (minimal validation)
    if (settings_.color_cycle_interval_ms == 0) {
        settings_.color_cycle_interval_ms = 1200;
    }
    settings_.color_cycle_brightness_pct = clamp_u8(settings_.color_cycle_brightness_pct, 0, 100);
    if (settings_.color_cycle_color_count == 0) {
        settings_.color_cycle_color_count = 2;
    }
    if (settings_.color_cycle_color_count > kColorCycleMaxColors) {
        settings_.color_cycle_color_count = kColorCycleMaxColors;
    }

    // Rainbow params
    settings_.rainbow_brightness_pct = clamp_u8(settings_.rainbow_brightness_pct, 0, 100);
    settings_.rainbow_speed_pct = clamp_u8(settings_.rainbow_speed_pct, 0, 100);

    // DynamicDirection params
    settings_.dyn_dir_brightness_pct = clamp_u8(settings_.dyn_dir_brightness_pct, 0, 100);
    settings_.dyn_dir_sensitivity_pct = clamp_u8(settings_.dyn_dir_sensitivity_pct, 0, 100);
    settings_.dyn_dir_min_brightness_pct = clamp_u8(settings_.dyn_dir_min_brightness_pct, 0, 100);
    settings_.dyn_dir_max_brightness_pct = clamp_u8(settings_.dyn_dir_max_brightness_pct, 0, 100);
    if (settings_.dyn_dir_min_brightness_pct > settings_.dyn_dir_max_brightness_pct) {
        const uint8_t tmp = settings_.dyn_dir_min_brightness_pct;
        settings_.dyn_dir_min_brightness_pct = settings_.dyn_dir_max_brightness_pct;
        settings_.dyn_dir_max_brightness_pct = tmp;
    }

    // DynamicSpeed params
    settings_.dyn_speed_brightness_pct = clamp_u8(settings_.dyn_speed_brightness_pct, 0, 100);
    settings_.dyn_speed_sensitivity_pct = clamp_u8(settings_.dyn_speed_sensitivity_pct, 0, 100);

    // DynamicBrightness params
    settings_.dyn_brightness_min_pct = clamp_u8(settings_.dyn_brightness_min_pct, 0, 100);
    settings_.dyn_brightness_max_pct = clamp_u8(settings_.dyn_brightness_max_pct, 0, 100);
    if (settings_.dyn_brightness_min_pct > settings_.dyn_brightness_max_pct) {
        const uint8_t tmp = settings_.dyn_brightness_min_pct;
        settings_.dyn_brightness_min_pct = settings_.dyn_brightness_max_pct;
        settings_.dyn_brightness_max_pct = tmp;
    }
    settings_.dyn_brightness_sensitivity_pct = clamp_u8(settings_.dyn_brightness_sensitivity_pct, 0, 100);
}

void Core::render_static_(uint32_t n)
{
    const konki_rgb8_t c = settings_.static_color;
    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

void Core::render_color_cycle_(uint32_t n, uint32_t dt_ms)
{
    uint32_t interval_ms = settings_.color_cycle_interval_ms;
    if (interval_ms == 0) interval_ms = 1200;

    uint32_t count = (uint32_t)settings_.color_cycle_color_count;
    if (count == 0) count = 1;
    if (count > (uint32_t)kColorCycleMaxColors) count = (uint32_t)kColorCycleMaxColors;

    const uint32_t step = color_cycle_t_ms_ / interval_ms;
    const uint32_t phase_ms = color_cycle_t_ms_ - step * interval_ms; // cheaper than %

    const uint32_t i0 = step % count;
    const uint32_t i1 = (i0 + 1) % count;

    float t = (float)phase_ms / (float)interval_ms; // 0..1
    t = smoothstep(t);
    const konki_rgb8_t c = rgb_lerp(settings_.color_cycle_colors[i0], settings_.color_cycle_colors[i1], t);

    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }

    if (dt_ms == 0) dt_ms = 1;
    color_cycle_t_ms_ += dt_ms;
}

void Core::render_rainbow_(uint32_t n, uint32_t dt_ms)
{
    // Simple rainbow gradient; hue shifts over time.
    for (uint32_t i = 0; i < n; i++) {
        const uint16_t hue = (uint16_t)((rainbow_base_hue_ + (i * 360U) / n) % 360U);
        frame_[i] = hsv_to_rgb(hue, 255, 255);
    }

    // Advance hue based on "human" speed setting (0..100).
    if (dt_ms == 0) dt_ms = 1;
    const uint32_t deg_per_s = ((uint32_t)settings_.rainbow_speed_pct * 360U + 50U) / 100U; // 0..360
    const uint32_t period_mdeg = 360U * 1000U;
    rainbow_phase_mdeg_ += deg_per_s * dt_ms; // mdeg
    if (rainbow_phase_mdeg_ >= period_mdeg) {
        rainbow_phase_mdeg_ %= period_mdeg;
    }
    rainbow_base_hue_ = (uint16_t)((rainbow_phase_mdeg_ / 1000U) % 360U);
}

void Core::render_dynamic_direction_(uint32_t n, uint32_t dt_ms)
{
    (void)dt_ms;

    // Two colors for two directions; mixed in-between.
    const konki_rgb8_t c_backward = settings_.dyn_dir_color_backward;
    const konki_rgb8_t c_forward = settings_.dyn_dir_color_forward;

    // v_forward_disp_ is already normalized to [-1..1].
    // Sensitivity shaping is shared with other dynamic modes.
    // The curve is tuned so that the slider is useful across the whole 0..100 range.
    // - low sensitivity: gamma > 1 (needs stronger motion)
    // - high sensitivity: gamma < 1 (reacts even to small motion)
    static const sensitivity_shaper_t sh = {
        .gamma_lo = 2.2f,
        .gamma_hi = 0.30f,
        .pct_exp = 0.50f, // sqrt => "more effect earlier" vs linear
        .input_gain = DYN_FORWARD_INPUT_GAIN,
    };
    const float v_shaped = sensitivity_shape_signed(v_forward_disp_, settings_.dyn_dir_sensitivity_pct, sh);
    const float t = smoothstep((v_shaped + 1.0f) * 0.5f); // 0..1
    const konki_rgb8_t c = rgb_lerp(c_backward, c_forward, t);

    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

void Core::render_dynamic_speed_(uint32_t n, uint32_t dt_ms)
{
    (void)dt_ms;

    // "Speed" is approximated by the magnitude of forward quasi-velocity.
    // 0 -> green, 1 -> red (via HSV hue 120..0).
    static const sensitivity_shaper_t sh = {
        .gamma_lo = 2.2f,
        .gamma_hi = 0.30f,
        .pct_exp = 0.50f,
        .input_gain = DYN_FORWARD_INPUT_GAIN,
    };
    const float speed = clamp_f(fabsf(v_forward_disp_), 0.0f, 1.0f);
    const float s = sensitivity_shape01(speed, settings_.dyn_speed_sensitivity_pct, sh);
    const uint16_t hue = (uint16_t)(120.0f * (1.0f - s)); // 120=green, 60=yellow, 0=red
    const konki_rgb8_t c = hsv_to_rgb(hue, 255, 255);

    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

uint8_t Core::render_dynamic_brightness_(uint32_t n, bool invert)
{
    const uint8_t min_br = settings_.dyn_brightness_min_pct; // when standing still (Up)
    const uint8_t max_br = settings_.dyn_brightness_max_pct; // when moving actively (Up)

    static const sensitivity_shaper_t sh = {
        .gamma_lo = 2.2f,
        .gamma_hi = 0.30f,
        .pct_exp = 0.50f,
        .input_gain = DYN_ACTIVITY_INPUT_GAIN,
    };
    float t = sensitivity_shape01(clamp_f(activity_, 0.0f, 1.0f), settings_.dyn_brightness_sensitivity_pct, sh); // 0..1
    if (invert) t = 1.0f - t;
    uint8_t br = (uint8_t)(min_br + (uint8_t)((float)(max_br - min_br) * t + 0.5f));

    // Fixed color (for MVP). Effective brightness is applied later by the global limiter.
    const konki_rgb8_t c = settings_.dyn_brightness_color;
    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }

    return br;
}

void Core::apply_max_brightness_(uint32_t n, uint8_t mode_brightness_pct)
{
    // Global brightness is a CAP (max for any mode), not a multiplier.
    // Effective brightness: min(mode_brightness, global_max).
    const uint8_t global_max = settings_.max_brightness_pct; // already clamped 0..100
    const uint8_t mode_br = clamp_u8(mode_brightness_pct, 0, 100);
    const uint8_t br = (mode_br < global_max) ? mode_br : global_max;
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

    // Forward quasi-velocity estimate (very simple integrator with dead-zone + ZUPT).
    // Used by Stage 5 dynamic modes:
    // - direction ~= sign(v_forward_est_)
    // - "speed" ~= |v_forward_est_|
    //
    // Tuning knobs:
    // - Increase `v_deadzone_g` if direction/speed slowly drifts when gliding.
    // - Increase `V_FORWARD_EST_MAX` (file-scope) if it saturates too early.
    const float v_deadzone_g = 0.02f; // ignore tiny accel noise/bias before integration (g)
    const float dt_s = (float)dt_ms * 0.001f;
    if (is_stationary_) {
        v_forward_est_ = 0.0f; // ZUPT: when stationary, kill drift aggressively
    } else {
        float a_int = a_forward_g_;
        if (fabsf(a_int) < v_deadzone_g) {
            a_int = 0.0f;
        }
        v_forward_est_ += a_int * dt_s;
        v_forward_est_ = clamp_f(v_forward_est_, -V_FORWARD_EST_MAX, V_FORWARD_EST_MAX);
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
        case SettingsCommandType::SetColorCycleIntervalMs: {
            next.color_cycle_interval_ms = cmd.color_cycle_interval_ms;
            break;
        }
        case SettingsCommandType::SetColorCycleBrightnessPct: {
            next.color_cycle_brightness_pct = cmd.color_cycle_brightness_pct;
            break;
        }
        case SettingsCommandType::SetColorCycleColorCount: {
            next.color_cycle_color_count = cmd.color_cycle_color_count;
            break;
        }
        case SettingsCommandType::SetColorCycleColorAt: {
            if (cmd.color_cycle_color_index >= kColorCycleMaxColors) {
                return ApplyStatus::Invalid;
            }
            next.color_cycle_colors[cmd.color_cycle_color_index] = cmd.color_cycle_color;
            // Make the change visible by default (optional but convenient for UI).
            const uint8_t min_count = (uint8_t)(cmd.color_cycle_color_index + 1);
            if (next.color_cycle_color_count < min_count) {
                next.color_cycle_color_count = min_count;
            }
            break;
        }
        case SettingsCommandType::SetStaticColor: {
            next.static_color = cmd.static_color;
            break;
        }
        case SettingsCommandType::SetStaticBrightnessPct: {
            next.static_brightness_pct = cmd.static_brightness_pct;
            break;
        }
        case SettingsCommandType::SetRainbowSpeedPct: {
            next.rainbow_speed_pct = cmd.rainbow_speed_pct;
            break;
        }
        case SettingsCommandType::SetRainbowBrightnessPct: {
            next.rainbow_brightness_pct = cmd.rainbow_brightness_pct;
            break;
        }
        case SettingsCommandType::SetDynamicDirectionColorForward: {
            next.dyn_dir_color_forward = cmd.dyn_dir_color_forward;
            break;
        }
        case SettingsCommandType::SetDynamicDirectionColorBackward: {
            next.dyn_dir_color_backward = cmd.dyn_dir_color_backward;
            break;
        }
        case SettingsCommandType::SetDynamicDirectionBrightnessPct: {
            next.dyn_dir_brightness_pct = cmd.dyn_dir_brightness_pct;
            break;
        }
        case SettingsCommandType::SetDynamicDirectionSensitivityPct: {
            next.dyn_dir_sensitivity_pct = cmd.dyn_dir_sensitivity_pct;
            break;
        }
        case SettingsCommandType::SetDynamicDirectionAdaptiveBrightness: {
            next.dyn_dir_adaptive_brightness = cmd.dyn_dir_adaptive_brightness;
            break;
        }
        case SettingsCommandType::SetDynamicDirectionMinBrightnessPct: {
            next.dyn_dir_min_brightness_pct = cmd.dyn_dir_min_brightness_pct;
            break;
        }
        case SettingsCommandType::SetDynamicDirectionMaxBrightnessPct: {
            next.dyn_dir_max_brightness_pct = cmd.dyn_dir_max_brightness_pct;
            break;
        }
        case SettingsCommandType::SetDynamicSpeedBrightnessPct: {
            next.dyn_speed_brightness_pct = cmd.dyn_speed_brightness_pct;
            break;
        }
        case SettingsCommandType::SetDynamicSpeedSensitivityPct: {
            next.dyn_speed_sensitivity_pct = cmd.dyn_speed_sensitivity_pct;
            break;
        }
        case SettingsCommandType::SetDynamicBrightnessColor: {
            next.dyn_brightness_color = cmd.dyn_brightness_color;
            break;
        }
        case SettingsCommandType::SetDynamicBrightnessMinBrightnessPct: {
            next.dyn_brightness_min_pct = cmd.dyn_brightness_min_pct;
            break;
        }
        case SettingsCommandType::SetDynamicBrightnessMaxBrightnessPct: {
            next.dyn_brightness_max_pct = cmd.dyn_brightness_max_pct;
            break;
        }
        case SettingsCommandType::SetDynamicBrightnessSensitivityPct: {
            next.dyn_brightness_sensitivity_pct = cmd.dyn_brightness_sensitivity_pct;
            break;
        }
        default:
            return ApplyStatus::Invalid;
    }

    // Clamp "без фанатизма"
    const user_settings_t prev = settings_;
    settings_ = next;
    clamp_settings_();

    bool cc_colors_changed = false;
    for (uint32_t i = 0; i < (uint32_t)kColorCycleMaxColors; i++) {
        const konki_rgb8_t a = settings_.color_cycle_colors[i];
        const konki_rgb8_t b = prev.color_cycle_colors[i];
        if (a.r != b.r || a.g != b.g || a.b != b.b) {
            cc_colors_changed = true;
            break;
        }
    }

    const bool changed =
        (settings_.led_count != prev.led_count) ||
        (settings_.max_brightness_pct != prev.max_brightness_pct) ||
        (settings_.mode != prev.mode) ||
        (settings_.forward_axis != prev.forward_axis) ||
        (settings_.forward_sign != prev.forward_sign) ||
        (!rgb_equal(settings_.static_color, prev.static_color)) ||
        (settings_.static_brightness_pct != prev.static_brightness_pct) ||
        (settings_.color_cycle_interval_ms != prev.color_cycle_interval_ms) ||
        (settings_.color_cycle_brightness_pct != prev.color_cycle_brightness_pct) ||
        (settings_.color_cycle_color_count != prev.color_cycle_color_count) ||
        cc_colors_changed ||
        (settings_.rainbow_brightness_pct != prev.rainbow_brightness_pct) ||
        (settings_.rainbow_speed_pct != prev.rainbow_speed_pct) ||
        (!rgb_equal(settings_.dyn_dir_color_forward, prev.dyn_dir_color_forward)) ||
        (!rgb_equal(settings_.dyn_dir_color_backward, prev.dyn_dir_color_backward)) ||
        (settings_.dyn_dir_brightness_pct != prev.dyn_dir_brightness_pct) ||
        (settings_.dyn_dir_sensitivity_pct != prev.dyn_dir_sensitivity_pct) ||
        (settings_.dyn_dir_adaptive_brightness != prev.dyn_dir_adaptive_brightness) ||
        (settings_.dyn_dir_min_brightness_pct != prev.dyn_dir_min_brightness_pct) ||
        (settings_.dyn_dir_max_brightness_pct != prev.dyn_dir_max_brightness_pct) ||
        (settings_.dyn_speed_brightness_pct != prev.dyn_speed_brightness_pct) ||
        (settings_.dyn_speed_sensitivity_pct != prev.dyn_speed_sensitivity_pct) ||
        (!rgb_equal(settings_.dyn_brightness_color, prev.dyn_brightness_color)) ||
        (settings_.dyn_brightness_min_pct != prev.dyn_brightness_min_pct) ||
        (settings_.dyn_brightness_max_pct != prev.dyn_brightness_max_pct) ||
        (settings_.dyn_brightness_sensitivity_pct != prev.dyn_brightness_sensitivity_pct);

    if (!changed) {
        return ApplyStatus::NoChange;
    }

    settings_revision_++;
    return ApplyStatus::Applied;
}

ApplyStatus Core::set_settings_snapshot(const user_settings_t& next_in)
{
    // Used by app layer to apply persisted settings at boot (NVS) or to apply a full snapshot.
    // It is intentionally "atomic" from the caller perspective.
    const user_settings_t prev = settings_;
    settings_ = next_in;
    clamp_settings_();

    bool cc_colors_changed = false;
    for (uint32_t i = 0; i < (uint32_t)kColorCycleMaxColors; i++) {
        if (!rgb_equal(settings_.color_cycle_colors[i], prev.color_cycle_colors[i])) {
            cc_colors_changed = true;
            break;
        }
    }

    const bool changed =
        (settings_.led_count != prev.led_count) ||
        (settings_.max_brightness_pct != prev.max_brightness_pct) ||
        (settings_.mode != prev.mode) ||
        (settings_.forward_axis != prev.forward_axis) ||
        (settings_.forward_sign != prev.forward_sign) ||
        (!rgb_equal(settings_.static_color, prev.static_color)) ||
        (settings_.static_brightness_pct != prev.static_brightness_pct) ||
        (settings_.color_cycle_interval_ms != prev.color_cycle_interval_ms) ||
        (settings_.color_cycle_brightness_pct != prev.color_cycle_brightness_pct) ||
        (settings_.color_cycle_color_count != prev.color_cycle_color_count) ||
        cc_colors_changed ||
        (settings_.rainbow_brightness_pct != prev.rainbow_brightness_pct) ||
        (settings_.rainbow_speed_pct != prev.rainbow_speed_pct) ||
        (!rgb_equal(settings_.dyn_dir_color_forward, prev.dyn_dir_color_forward)) ||
        (!rgb_equal(settings_.dyn_dir_color_backward, prev.dyn_dir_color_backward)) ||
        (settings_.dyn_dir_brightness_pct != prev.dyn_dir_brightness_pct) ||
        (settings_.dyn_dir_sensitivity_pct != prev.dyn_dir_sensitivity_pct) ||
        (settings_.dyn_dir_adaptive_brightness != prev.dyn_dir_adaptive_brightness) ||
        (settings_.dyn_dir_min_brightness_pct != prev.dyn_dir_min_brightness_pct) ||
        (settings_.dyn_dir_max_brightness_pct != prev.dyn_dir_max_brightness_pct) ||
        (settings_.dyn_speed_brightness_pct != prev.dyn_speed_brightness_pct) ||
        (settings_.dyn_speed_sensitivity_pct != prev.dyn_speed_sensitivity_pct) ||
        (!rgb_equal(settings_.dyn_brightness_color, prev.dyn_brightness_color)) ||
        (settings_.dyn_brightness_min_pct != prev.dyn_brightness_min_pct) ||
        (settings_.dyn_brightness_max_pct != prev.dyn_brightness_max_pct) ||
        (settings_.dyn_brightness_sensitivity_pct != prev.dyn_brightness_sensitivity_pct);

    if (!changed) {
        return ApplyStatus::NoChange;
    }

    settings_revision_++;
    return ApplyStatus::Applied;
}

} // namespace konki

