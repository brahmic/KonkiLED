/*
 * KonkiLED core implementation (split from monolith).
 *
 * This file contains the main "tick" loop and global brightness limiter.
 */

#include "konki_core.hpp"

#include <math.h>

#include "effects/dynamic_sensitivity.hpp"
#include "util/sensitivity.hpp"
#include "util/math.hpp"
#include "motion/motion_tuning.hpp"

namespace konki {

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
        if (stale_ms > kImuStaleTimeoutMs) {
            activity_ = 0.0f;
            is_stationary_ = true;
            a_forward_g_ = 0.0f;
            v_forward_est_ = 0.0f;
        }
    }

    // Обновляем motion-сигналы "для глаз" один раз на кадр (для динамических режимов).
    // Внутри: сглаживание, envelope скорости (attack/release), hold в deadband для направления.
    update_motion_display_(dt_ms);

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
                // Адаптивная яркость завязана на "скорость" (speed envelope), а не на activity.
                // activity естественно пульсирует на толчках, что визуально даёт мигание.
                //
                // speed_disp_ — псевдо-скорость (0..1), сглаженная attack/release (см. motion_tuning.hpp).
                // sensitivity — масштабирует диапазон скоростей: выше => max яркость достигается раньше.
                const float speed_for_br = motion_idle_ ? 0.0f : speed_disp_;
                const float s = apply_sensitivity01(
                    speed_for_br, settings_.dyn_dir_sensitivity_pct, kSensitivityGainForward);
                mode_brightness_pct = lerp_brightness_pct(
                    settings_.dyn_dir_min_brightness_pct, settings_.dyn_dir_max_brightness_pct, s);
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

} // namespace konki

