/*
 * KonkiLED core implementation (split from monolith).
 *
 * DynamicDirection effect.
 */

#include "konki_core.hpp"

#include "domain/color.hpp"
#include "util/sensitivity.hpp"
#include "util/math.hpp"

namespace konki {

void Core::render_dynamic_direction_(uint32_t n, uint32_t dt_ms)
{
    (void)dt_ms;

    // Цвета для направлений + цвет покоя.
    const konki_rgb8_t c_backward = settings_.dyn_dir_color_backward;
    const konki_rgb8_t c_forward = settings_.dyn_dir_color_forward;
    const konki_rgb8_t c_idle = settings_.dyn_dir_color_idle;

    if (motion_idle_) {
        for (uint32_t i = 0; i < n; i++) {
            frame_[i] = c_idle;
        }
        return;
    }

    // Направление для цвета:
    // - `v_forward_color_disp_` уже подготовлен как непрерывный сигнал [-1..1]
    //   (hold‑в‑deadband + slew‑rate, чтобы убрать дрожание около 0).
    // - sensitivity трактуем как "мой диапазон скоростей": выше => эффект насыщается раньше.
    //
    // Важно: мы НЕ дискретизируем направление (никаких sign()) — плавность обеспечивается через lerp.
    const float dir = apply_sensitivity_signed(
        v_forward_color_disp_, settings_.dyn_dir_sensitivity_pct, kSensitivityGainForward);
    const float t = smoothstep((dir + 1.0f) * 0.5f); // 0..1
    const konki_rgb8_t c = rgb_lerp(c_backward, c_forward, t);

    for (uint32_t i = 0; i < n; i++) {
        frame_[i] = c;
    }
}

} // namespace konki

