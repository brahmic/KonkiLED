/*
 * KonkiLED core skeleton implementation (Gate 1).
 */

#include "konki_core.hpp"

namespace konki {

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

void Core::init(const konki_platform_caps_t& caps)
{
    caps_ = caps;

    // Sensible defaults for Gate 1; real defaults will be refined in core/settings.
    settings_.led_count = (caps_.led_count_physical != 0) ? caps_.led_count_physical : 0;
    settings_.max_brightness_pct = 100;
    settings_.mode = ModeId::Rainbow;
    settings_.forward_axis = ForwardAxis::Y;
    settings_.forward_sign = 1;

    clamp_settings_();
}

void Core::tick(uint32_t now_ms, uint32_t dt_ms)
{
    (void)now_ms;
    (void)dt_ms;

    // Skeleton: effects/motion/settings will be implemented in later steps.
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
        default:
            return ApplyStatus::Invalid;
    }

    // Clamp "без фанатизма"
    const user_settings_t prev = settings_;
    settings_ = next;
    clamp_settings_();

    const bool changed =
        (settings_.led_count != prev.led_count) ||
        (settings_.max_brightness_pct != prev.max_brightness_pct) ||
        (settings_.mode != prev.mode) ||
        (settings_.forward_axis != prev.forward_axis) ||
        (settings_.forward_sign != prev.forward_sign);

    if (!changed) {
        return ApplyStatus::NoChange;
    }

    settings_revision_++;
    return ApplyStatus::Applied;
}

} // namespace konki

