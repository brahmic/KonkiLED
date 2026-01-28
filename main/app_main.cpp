/*
 * KonkiLED app (composition root) - Gate 1 skeleton.
 *
 * Creates platform + core, starts a simple tick loop.
 */

#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"

#include "konki_core.hpp"
#include "konki_platform.h"

static const char* TAG = "KonkiLED";

extern "C" void app_main(void)
{
    const konki_board_config_t cfg = {
        // LED (WS2812B)
        .led_data_gpio = 10,
        .led_count_physical = 60,
        .led_color_order = KONKI_LED_COLOR_ORDER_GRB,

        // I2C / MPU6050 (recommended pins for ESP32-C3 SuperMini)
        .i2c_port = 0,
        .i2c_sda_gpio = 6,
        .i2c_scl_gpio = 7,
        .i2c_freq_hz = 400000,
        .mpu_i2c_addr = 0x68,
        .mpu_acce_fs = KONKI_MPU_ACCE_FS_4G,
        .mpu_gyro_fs = KONKI_MPU_GYRO_FS_500DPS,
        .mpu_int_gpio = -1,

        // Button (MVP default: none)
        .button_source = KONKI_BUTTON_SOURCE_NONE,
        .button_gpio = -1,
        .button_active_level = KONKI_BUTTON_ACTIVE_LOW,
    };

    const konki_platform_status_t st = konki_platform_init(&cfg);
    if (st != KONKI_PLATFORM_OK) {
        ESP_LOGE(TAG, "platform_init failed: %d", (int)st);
        return;
    }

    const konki_platform_caps_t caps = konki_platform_get_caps();
    ESP_LOGI(TAG, "caps: led_count_physical=%" PRIu32 ", imu=%d, button=%d",
             caps.led_count_physical, (int)caps.has_imu, (int)caps.has_button);

    konki::Core core;
    core.init(caps);

    uint32_t last_ms = konki_platform_now_ms();
    while (true) {
        const uint32_t now_ms = konki_platform_now_ms();
        const uint32_t dt_ms = now_ms - last_ms;
        last_ms = now_ms;

        core.tick(now_ms, dt_ms);

        vTaskDelay(pdMS_TO_TICKS(16)); // ~60 Hz
    }
}

