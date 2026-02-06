/*
 * KonkiLED core implementation (split from monolith).
 *
 * DynamicDirection effect.
 */

#include "konki_core.hpp"

#include "domain/color.hpp"
#include "effects/dynamic_sensitivity.hpp"
#include "util/math.hpp"

namespace konki {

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
    const float v_shaped = sensitivity_shape_signed(
        v_forward_disp_, settings_.dyn_dir_sensitivity_pct, k_forward_shaper);
    const float t = smoothstep((v_shaped + 1.0f) * 0.5f); // 0..1
    const konki_rgb8_t c = rgb_lerp(c_backward, c_forward, t);

    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

} // namespace konki

