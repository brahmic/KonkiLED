/*
 * KonkiLED core implementation (split from monolith).
 *
 * DynamicSpeed effect.
 */

#include "konki_core.hpp"

#include <math.h>

#include "domain/color.hpp"
#include "effects/dynamic_sensitivity.hpp"
#include "util/math.hpp"

namespace konki {

void Core::render_dynamic_speed_(uint32_t n, uint32_t dt_ms)
{
    (void)dt_ms;

    // "Speed" is approximated by the magnitude of forward quasi-velocity.
    // 0 -> green, 1 -> red (via HSV hue 120..0).
    const float speed = clamp_f(fabsf(v_forward_disp_), 0.0f, 1.0f);
    const float s = sensitivity_shape01(speed, settings_.dyn_speed_sensitivity_pct, k_forward_shaper);
    const uint16_t hue = (uint16_t)(120.0f * (1.0f - s)); // 120=green, 60=yellow, 0=red
    const konki_rgb8_t c = hsv_to_rgb(hue, 255, 255);

    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

} // namespace konki

