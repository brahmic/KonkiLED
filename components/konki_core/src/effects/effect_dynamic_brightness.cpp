/*
 * KonkiLED core implementation (split from monolith).
 *
 * DynamicBrightnessUp/Down effect.
 */

#include "konki_core.hpp"

#include "effects/dynamic_sensitivity.hpp"
#include "util/math.hpp"

namespace konki {

uint8_t Core::render_dynamic_brightness_(uint32_t n, bool invert)
{
    const uint8_t min_br = settings_.dyn_brightness_min_pct; // when standing still (Up)
    const uint8_t max_br = settings_.dyn_brightness_max_pct; // when moving actively (Up)

    float t = sensitivity_shape01(
        clamp_f(activity_, 0.0f, 1.0f), settings_.dyn_brightness_sensitivity_pct, k_activity_shaper); // 0..1
    if (invert) t = 1.0f - t;
    uint8_t br = lerp_brightness_pct(min_br, max_br, t);

    // Fixed color (for MVP). Effective brightness is applied later by the global limiter.
    const konki_rgb8_t c = settings_.dyn_brightness_color;
    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }

    return br;
}

} // namespace konki

