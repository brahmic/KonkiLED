/*
 * KonkiLED core implementation (split from monolith).
 *
 * This file contains settings validation and application logic.
 */

#include "konki_core.hpp"

#include "domain/color.hpp"
#include "util/math.hpp"

namespace konki {

static bool settings_equal_(const user_settings_t& a, const user_settings_t& b)
{
    if (a.led_count != b.led_count) return false;
    if (a.max_brightness_pct != b.max_brightness_pct) return false;
    if (a.mode != b.mode) return false;
    if (a.forward_axis != b.forward_axis) return false;
    if (a.forward_sign != b.forward_sign) return false;

    // Static
    if (!rgb_equal(a.static_color, b.static_color)) return false;
    if (a.static_brightness_pct != b.static_brightness_pct) return false;

    // ColorCycle
    if (a.color_cycle_interval_ms != b.color_cycle_interval_ms) return false;
    if (a.color_cycle_brightness_pct != b.color_cycle_brightness_pct) return false;
    if (a.color_cycle_color_count != b.color_cycle_color_count) return false;
    for (uint32_t i = 0; i < (uint32_t)kColorCycleMaxColors; i++) {
        if (!rgb_equal(a.color_cycle_colors[i], b.color_cycle_colors[i])) return false;
    }

    // Rainbow
    if (a.rainbow_brightness_pct != b.rainbow_brightness_pct) return false;
    if (a.rainbow_speed_pct != b.rainbow_speed_pct) return false;

    // DynamicDirection
    if (!rgb_equal(a.dyn_dir_color_forward, b.dyn_dir_color_forward)) return false;
    if (!rgb_equal(a.dyn_dir_color_backward, b.dyn_dir_color_backward)) return false;
    if (!rgb_equal(a.dyn_dir_color_idle, b.dyn_dir_color_idle)) return false;
    if (a.dyn_dir_brightness_pct != b.dyn_dir_brightness_pct) return false;
    if (a.dyn_dir_sensitivity_pct != b.dyn_dir_sensitivity_pct) return false;
    if (a.dyn_dir_adaptive_brightness != b.dyn_dir_adaptive_brightness) return false;
    if (a.dyn_dir_min_brightness_pct != b.dyn_dir_min_brightness_pct) return false;
    if (a.dyn_dir_max_brightness_pct != b.dyn_dir_max_brightness_pct) return false;

    // DynamicSpeed
    if (a.dyn_speed_brightness_pct != b.dyn_speed_brightness_pct) return false;
    if (a.dyn_speed_sensitivity_pct != b.dyn_speed_sensitivity_pct) return false;

    // DynamicBrightnessUp/Down
    if (!rgb_equal(a.dyn_brightness_color, b.dyn_brightness_color)) return false;
    if (a.dyn_brightness_min_pct != b.dyn_brightness_min_pct) return false;
    if (a.dyn_brightness_max_pct != b.dyn_brightness_max_pct) return false;
    if (a.dyn_brightness_sensitivity_pct != b.dyn_brightness_sensitivity_pct) return false;

    return true;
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
        case SettingsCommandType::SetDynamicDirectionColorIdle: {
            next.dyn_dir_color_idle = cmd.dyn_dir_color_idle;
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

    if (settings_equal_(settings_, prev)) {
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

    if (settings_equal_(settings_, prev)) {
        return ApplyStatus::NoChange;
    }

    settings_revision_++;
    return ApplyStatus::Applied;
}

} // namespace konki

