/*
 * KonkiLED platform skeleton implementation.
 *
 * This file is intentionally minimal (Gate 1).
 * Hardware functionality will be added during "platform smoke-tests".
 */

#include "konki_platform.h"

#include <string.h>

#include "esp_timer.h"

static bool s_inited = false;
static konki_board_config_t s_cfg;
static konki_platform_caps_t s_caps;

static bool is_gpio_valid(int gpio_num)
{
    return gpio_num >= 0;
}

konki_platform_status_t konki_platform_init(const konki_board_config_t* cfg)
{
    if (cfg == NULL) {
        return KONKI_PLATFORM_ERR_INVALID_ARG;
    }

    memset(&s_cfg, 0, sizeof(s_cfg));
    memcpy(&s_cfg, cfg, sizeof(s_cfg));

    s_caps.led_count_physical = s_cfg.led_count_physical;
    s_caps.has_imu = is_gpio_valid(s_cfg.i2c_sda_gpio) && is_gpio_valid(s_cfg.i2c_scl_gpio);
    s_caps.has_button = (s_cfg.button_source != KONKI_BUTTON_SOURCE_NONE);

    s_inited = true;
    return KONKI_PLATFORM_OK;
}

konki_platform_caps_t konki_platform_get_caps(void)
{
    if (!s_inited) {
        konki_platform_caps_t empty = {0};
        return empty;
    }
    return s_caps;
}

uint32_t konki_platform_now_ms(void)
{
    // esp_timer_get_time(): microseconds since boot (monotonic)
    return (uint32_t)(esp_timer_get_time() / 1000);
}

konki_platform_status_t konki_platform_led_write_frame(const konki_rgb8_t* frame_rgb, uint32_t led_count)
{
    (void)frame_rgb;
    (void)led_count;

    if (!s_inited) {
        return KONKI_PLATFORM_ERR_NOT_INITIALIZED;
    }

    // Skeleton: real implementation will be added in platform smoke-tests.
    return KONKI_PLATFORM_OK;
}

bool konki_platform_imu_read_sample(konki_imu_sample_t* out_sample)
{
    (void)out_sample;

    if (!s_inited) {
        return false;
    }

    // Skeleton: real implementation will be added in platform smoke-tests.
    return false;
}

bool konki_platform_input_poll(konki_button_event_t* out_event)
{
    (void)out_event;

    if (!s_inited) {
        return false;
    }

    // Skeleton: optional for MVP.
    return false;
}

