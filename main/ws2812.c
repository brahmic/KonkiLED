/*
 * WS2812B helper for ESP-IDF (ESP32-C3) using led_strip (RMT backend).
 */

#include "ws2812.h"

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "led_strip_rmt.h"

ws2812_config_t ws2812_config = {
    .gpio_num = 10,
    .led_count = 70,
    .active_leds = 40,
    .brightness_pct = 70,
    .run_time_ms = 15000,
    .frame_ms = 30,
};

static led_strip_handle_t s_strip = NULL;
static ws2812_config_t s_applied_config;
static bool s_has_applied_config = false;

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

static void ws2812_off(void)
{
    if (s_strip == NULL) {
        return;
    }
    ESP_ERROR_CHECK(led_strip_clear(s_strip));
    ESP_ERROR_CHECK(led_strip_refresh(s_strip));
}

static void ws2812_init_once(void)
{
    // Если уже инициализировано, но изменили ключевые параметры - переинициализировать.
    if (s_strip != NULL && s_has_applied_config) {
        if (ws2812_config.gpio_num != s_applied_config.gpio_num ||
            ws2812_config.led_count != s_applied_config.led_count) {
            ESP_ERROR_CHECK(led_strip_del(s_strip));
            s_strip = NULL;
            s_has_applied_config = false;
        } else {
            return;
        }
    } else if (s_strip != NULL) {
        return;
    }

    // Защита от нулевой длины
    if (ws2812_config.led_count == 0) {
        return;
    }

    led_strip_config_t strip_config = {
        .strip_gpio_num = ws2812_config.gpio_num,
        .max_leds = ws2812_config.led_count,
        .led_model = LED_MODEL_WS2812,
        // Для управляемых компонентов `espressif/led_strip` формат задаётся так
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags.invert_out = false,
    };

    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000, // 10 MHz
        .mem_block_symbols = 64,
    };

    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip));
    s_applied_config = ws2812_config;
    s_has_applied_config = true;
    ws2812_off();
}

void ws2812_light_first_10_30pct(void)
{
    ws2812_init_once();
    if (s_strip == NULL) {
        return;
    }

    // яркость в % -> 0..255
    const uint8_t br = clamp_u8(ws2812_config.brightness_pct, 0, 100);
    const uint8_t v = (uint8_t)((255 * br + 50) / 100);

    // Зажечь первые N белым (R,G,B), но не выходить за реальное число светодиодов
    const uint32_t n = u32_min(ws2812_config.active_leds, ws2812_config.led_count);
    for (uint32_t i = 0; i < n; i++) {
        ESP_ERROR_CHECK(led_strip_set_pixel(s_strip, i, v, v, v));
    }

    ESP_ERROR_CHECK(led_strip_refresh(s_strip));
}

void ws2812_rainbow_wave_10_for_15s_then_off(void)
{
    ws2812_init_once();
    if (s_strip == NULL) {
        return;
    }

    const uint8_t br = clamp_u8(ws2812_config.brightness_pct, 0, 100);
    const uint8_t v = (uint8_t)((255 * br + 50) / 100);
    const uint32_t duration_ms = ws2812_config.run_time_ms;
    const uint32_t step_ms = ws2812_config.frame_ms ? ws2812_config.frame_ms : 30;
    const uint32_t physical = ws2812_config.led_count;
    const uint32_t active_virtual = ws2812_config.active_leds ? ws2812_config.active_leds : physical;

    if (physical == 0 || active_virtual == 0 || duration_ms == 0) {
        ws2812_off();
        return;
    }

    // кол-во кадров (округляем вверх, чтобы точно "дотянуть" до времени)
    const uint32_t steps = (duration_ms + step_ms - 1) / step_ms;

    int base_hue = 0;
    for (uint32_t t = 0; t < steps; t++) {
        // Рисуем только по реальным светодиодам, но "шаг" оттенка берём от active_virtual.
        for (uint32_t i = 0; i < physical; i++) {
            const uint32_t hue_off = (i * 360U) / active_virtual;
            const int hue = (base_hue + (int)hue_off) % 360;
            ESP_ERROR_CHECK(led_strip_set_pixel_hsv(s_strip, i, (uint16_t)hue, 255, v));
        }
        ESP_ERROR_CHECK(led_strip_refresh(s_strip));
        vTaskDelay(pdMS_TO_TICKS(step_ms));
        base_hue = (base_hue + 3) % 360; // скорость "бега" радуги
    }

    // Выключить
    ws2812_off();
}

