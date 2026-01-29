/*
 * KonkiLED app (composition root) - Stage 3 (core skeleton).
 *
 * Pipeline: mode -> frame -> max_brightness limiter -> platform_led_write_frame()
 */

#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"

#include "konki_core.hpp"
#include "konki_platform.h"

static const char* TAG = "KonkiLED";

static QueueHandle_t s_imu_queue = NULL;

static void imu_task(void* arg)
{
    (void)arg;

    // 100–200 Hz is enough for MVP motion metrics.
    while (true) {
        konki_imu_sample_t s = {};
        if (konki_platform_imu_read_sample(&s)) {
            if (s_imu_queue != NULL) {
                (void)xQueueOverwrite(s_imu_queue, &s);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5)); // 200 Hz
    }
}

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
        // I2C address (7-bit): AD0=GND -> 0x68, AD0=VCC -> 0x69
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

    // MVP defaults for Stage 3: rainbow + global max brightness limiter.
    konki::settings_command_t cmd = {};
    cmd.type = konki::SettingsCommandType::SetMode;
    cmd.mode = konki::ModeId::DynamicSpeed ;
    (void)core.apply_command(cmd);

    cmd = {};
    cmd.type = konki::SettingsCommandType::SetMaxBrightnessPct;
    cmd.max_brightness_pct = 10;
    (void)core.apply_command(cmd);

    if (caps.has_imu) {
        s_imu_queue = xQueueCreate(1, sizeof(konki_imu_sample_t));
        if (s_imu_queue == NULL) {
            ESP_LOGE(TAG, "OOM: can't create IMU queue");
        } else {
            (void)xTaskCreate(imu_task, "imu", 4096, NULL, 5, NULL);
        }
    }

    uint32_t last_effect_ms = konki_platform_now_ms();
    uint32_t last_motion_log_ms = last_effect_ms;
    while (true) {
        // Feed motion service with the latest IMU sample (doesn't block the LED loop).
        if (s_imu_queue != NULL) {
            konki_imu_sample_t s = {};
            if (xQueueReceive(s_imu_queue, &s, 0) == pdTRUE) {
                core.on_imu_sample(s);
            }
        }

        // Effect loop (30–60 FPS): render + push LEDs.
        const uint32_t now_ms = konki_platform_now_ms();
        if ((now_ms - last_effect_ms) >= 30) {
            const uint32_t dt_ms = now_ms - last_effect_ms;
            last_effect_ms = now_ms;
            core.tick(now_ms, dt_ms);
        }

        // Debug motion metrics (Gate 4): not too spammy.
        if (caps.has_imu && (now_ms - last_motion_log_ms) >= 250) {
            const konki::motion_metrics_t m = core.motion_snapshot();
            ESP_LOGI(TAG, "motion: activity=%.2f stationary=%d a_forward=%.3fg",
                     m.activity, (int)m.is_stationary, m.a_forward_g);
            last_motion_log_ms = now_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(5)); // small yield
    }
}

