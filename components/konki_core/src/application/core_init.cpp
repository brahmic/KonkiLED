/*
 * KonkiLED core implementation (split from monolith).
 *
 * NOTE: Public API lives in `include/konki_core.hpp`.
 * This file implements lifecycle methods of `konki::Core`.
 */

#include "konki_core.hpp"

#include <stdlib.h>

namespace konki {

Core::~Core()
{
    if (frame_ != nullptr) {
        free(frame_);
        frame_ = nullptr;
    }
    frame_capacity_ = 0;
}

void Core::init(const konki_platform_caps_t& caps)
{
    caps_ = caps;

    // Allocate frame buffer once (capacity == physical strip length).
    frame_capacity_ = caps_.led_count_physical;
    if (frame_capacity_ != 0) {
        frame_ = (konki_rgb8_t*)calloc(frame_capacity_, sizeof(konki_rgb8_t));
    }

    // Defaults for MVP (Gate 3): simple rainbow with a global brightness limiter.
    settings_.led_count = (caps_.led_count_physical != 0) ? caps_.led_count_physical : 0;
    settings_.max_brightness_pct = 100; // safe default
    settings_.mode = ModeId::Rainbow;
    settings_.forward_axis = ForwardAxis::Y;
    settings_.forward_sign = 1;

    // Static defaults (MVP)
    settings_.static_color = {255, 255, 255};
    settings_.static_brightness_pct = 100;

    // ColorCycle defaults (MVP)
    settings_.color_cycle_interval_ms = 1200;
    settings_.color_cycle_brightness_pct = 100;
    settings_.color_cycle_color_count = 6;
    settings_.color_cycle_colors[0] = {255, 0, 0};     // red
    settings_.color_cycle_colors[1] = {0, 255, 0};     // green
    settings_.color_cycle_colors[2] = {0, 0, 255};     // blue
    settings_.color_cycle_colors[3] = {255, 255, 0};   // yellow
    settings_.color_cycle_colors[4] = {0, 255, 255};   // cyan
    settings_.color_cycle_colors[5] = {255, 0, 255};   // magenta

    // Rainbow defaults (MVP)
    settings_.rainbow_brightness_pct = 100;
    settings_.rainbow_speed_pct = 30;

    // DynamicDirection defaults (MVP)
    settings_.dyn_dir_color_forward = {0, 96, 255};
    settings_.dyn_dir_color_backward = {255, 0, 0};
    settings_.dyn_dir_color_idle = settings_.dyn_dir_color_forward;
    settings_.dyn_dir_brightness_pct = 100;
    settings_.dyn_dir_sensitivity_pct = 60;
    settings_.dyn_dir_adaptive_brightness = false;
    settings_.dyn_dir_min_brightness_pct = 10;
    settings_.dyn_dir_max_brightness_pct = 100;

    // DynamicSpeed defaults (MVP)
    settings_.dyn_speed_brightness_pct = 100;
    settings_.dyn_speed_sensitivity_pct = 60;

    // DynamicBrightness defaults (MVP)
    settings_.dyn_brightness_color = {255, 255, 255};
    settings_.dyn_brightness_min_pct = 10;
    settings_.dyn_brightness_max_pct = 100;
    settings_.dyn_brightness_sensitivity_pct = 60;

    clamp_settings_();

    last_mode_ = settings_.mode;
}

} // namespace konki

