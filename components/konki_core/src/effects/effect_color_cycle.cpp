/*
 * KonkiLED core implementation (split from monolith).
 *
 * ColorCycle effect.
 */

#include "konki_core.hpp"

#include "domain/color.hpp"
#include "util/math.hpp"

namespace konki {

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

} // namespace konki

