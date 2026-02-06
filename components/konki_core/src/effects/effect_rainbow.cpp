/*
 * KonkiLED core implementation (split from monolith).
 *
 * Rainbow effect.
 */

#include "konki_core.hpp"

#include "domain/color.hpp"

namespace konki {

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

} // namespace konki

