/*
 * WS2812B helper for ESP-IDF (ESP32-C3) using led_strip (RMT backend).
 */
#pragma once

#include <stdint.h>

typedef struct {
    int gpio_num;            // GPIO для DIN
    uint32_t led_count;      // всего светодиодов в ленте
    uint32_t active_leds;    // сколько первых светодиодов участвуют в эффекте
    uint8_t brightness_pct;  // яркость 0..100 (примерно)
    uint32_t run_time_ms;    // время работы эффекта (мс)
    uint32_t frame_ms;       // шаг обновления (мс)
} ws2812_config_t;

/**
 * @brief Глобальные настройки WS2812.
 * @note Меняй значения ДО первого вызова функций ws2812_* (до инициализации).
 */
extern ws2812_config_t ws2812_config;

/**
 * @brief Инициализировать ленту (если ещё не инициализирована) и
 *        зажечь первые ws2812_config.active_leds светодиодов белым цветом
 *        на ws2812_config.brightness_pct% яркости.
 */
void ws2812_light_first_10_30pct(void);

/**
 * @brief Запустить радужную "волну" по первым ws2812_config.active_leds светодиодам
 *        на ws2812_config.brightness_pct% яркости на протяжении ws2812_config.run_time_ms,
 *        затем выключить (clear + refresh).
 */
void ws2812_rainbow_wave_10_for_15s_then_off(void);

