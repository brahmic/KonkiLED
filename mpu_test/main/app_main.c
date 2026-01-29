#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"

#include "konki_platform.h"

static const char* TAG = "mpu_test";

static void log_sample_(const konki_imu_sample_t* s)
{
    ESP_LOGI(TAG,
             "t=%" PRIu32 " ax=%.3f ay=%.3f az=%.3f gx=%.3f gy=%.3f gz=%.3f temp=%.2f",
             s->timestamp_ms,
             s->ax_g,
             s->ay_g,
             s->az_g,
             s->gx_dps,
             s->gy_dps,
             s->gz_dps,
             s->temp_c);
}

void app_main(void)
{
    const konki_board_config_t cfg = {
        // LED (disabled)
        .led_data_gpio = -1,
        .led_count_physical = 0,
        .led_color_order = KONKI_LED_COLOR_ORDER_GRB,

        // I2C / MPU6050
        .i2c_port = 0,
        .i2c_sda_gpio = 6,
        .i2c_scl_gpio = 7,
        .i2c_freq_hz = 400000,
        // I2C address (7-bit): 0 -> auto-detect 0x68/0x69
        .mpu_i2c_addr = 0,
        .mpu_acce_fs = KONKI_MPU_ACCE_FS_4G,
        .mpu_gyro_fs = KONKI_MPU_GYRO_FS_500DPS,
        .mpu_int_gpio = -1,

        // Button (not used)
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
    ESP_LOGI(TAG, "caps: imu=%d", (int)caps.has_imu);
    if (!caps.has_imu) {
        ESP_LOGE(TAG, "IMU is not available with current config");
        return;
    }

    uint32_t last_fail_log_ms = 0;
    while (true) {
        konki_imu_sample_t s = {};
        if (konki_platform_imu_read_sample(&s)) {
            log_sample_(&s);
        } else {
            const uint32_t now_ms = konki_platform_now_ms();
            if ((now_ms - last_fail_log_ms) >= 1000) {
                ESP_LOGW(TAG, "imu_read_sample failed");
                last_fail_log_ms = now_ms;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
