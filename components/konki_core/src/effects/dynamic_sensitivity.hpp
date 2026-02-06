#pragma once

#include <math.h>
#include <stdint.h>

#include "util/math.hpp"

namespace konki {

// --- System-level tuning knobs for dynamic modes (debug/calibration).
// These are NOT user settings (UI doesn't need to know), but help adapt to different mounting,
// skating style, or IMU noise without rewriting formulas.
static constexpr float DYN_FORWARD_INPUT_GAIN = 1.8f;  // scales v_forward_disp_ before sensitivity shaping
static constexpr float DYN_ACTIVITY_INPUT_GAIN = 1.0f; // scales activity_ before sensitivity shaping

typedef struct {
    // gamma at sensitivity 0% and 100%
    float gamma_lo; // low sensitivity (needs stronger motion)
    float gamma_hi; // high sensitivity (reacts faster)

    // how fast sensitivity influences the curve (0.5 = sqrt, 1.0 = linear)
    float pct_exp;

    // additional input gain (system-level)
    float input_gain;
} sensitivity_shaper_t;

static inline float sensitivity_shape01(float x01, uint8_t sensitivity_pct, const sensitivity_shaper_t& sh)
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

static inline float sensitivity_shape_signed(float v_signed, uint8_t sensitivity_pct, const sensitivity_shaper_t& sh)
{
    const float v = clamp_f(v_signed, -1.0f, 1.0f);
    const float mag = sensitivity_shape01(fabsf(v), sensitivity_pct, sh);
    return copysignf(mag, v);
}

static inline uint8_t lerp_brightness_pct(uint8_t min_br_pct, uint8_t max_br_pct, float t)
{
    t = clamp_f(t, 0.0f, 1.0f);
    return (uint8_t)(min_br_pct + (uint8_t)((float)(max_br_pct - min_br_pct) * t + 0.5f));
}

static inline uint8_t adaptive_brightness_pct(float activity01,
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
    return lerp_brightness_pct(min_br_pct, max_br_pct, t);
}

// Shared shaper profiles (to avoid per-effect duplication).
static const sensitivity_shaper_t k_forward_shaper = {
    .gamma_lo = 2.2f,
    .gamma_hi = 0.30f,
    .pct_exp = 0.50f,
    .input_gain = DYN_FORWARD_INPUT_GAIN,
};

static const sensitivity_shaper_t k_activity_shaper = {
    .gamma_lo = 2.2f,
    .gamma_hi = 0.30f,
    .pct_exp = 0.50f,
    .input_gain = DYN_ACTIVITY_INPUT_GAIN,
};

} // namespace konki

