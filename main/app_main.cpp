/*
 * KonkiLED app (composition root).
 *
 * Stage 2 (platform smoke-tests): drive LED via platform and read IMU samples.
 */

#include <inttypes.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"

#include "konki_platform.h"

static const char* TAG = "KonkiLED";

static konki_rgb8_t hsv_to_rgb(uint16_t hue_deg, uint8_t sat, uint8_t val)
{
    hue_deg = (uint16_t)(hue_deg % 360);
    const uint32_t region = hue_deg / 60;    // 0..5
    const uint32_t rem = hue_deg % 60;       // 0..59

    const uint32_t p = ((uint32_t)val * (255 - sat)) / 255;
    const uint32_t q = ((uint32_t)val * (255 - ((uint32_t)sat * rem) / 60)) / 255;
    const uint32_t t = ((uint32_t)val * (255 - ((uint32_t)sat * (60 - rem)) / 60)) / 255;

    uint32_t r = 0;
    uint32_t g = 0;
    uint32_t b = 0;
    switch (region) {
        case 0: r = val; g = t;   b = p;   break;
        case 1: r = q;   g = val; b = p;   break;
        case 2: r = p;   g = val; b = t;   break;
        case 3: r = p;   g = q;   b = val; break;
        case 4: r = t;   g = p;   b = val; break;
        case 5: r = val; g = p;   b = q;   break;
        default: r = val; g = p; b = q; break;
    }

    const konki_rgb8_t out = {
        .r = (uint8_t)r,
        .g = (uint8_t)g,
        .b = (uint8_t)b,
    };
    return out;
}

static void run_platform_smoke_tests(const konki_platform_caps_t& caps)
{
    const uint32_t physical = caps.led_count_physical;
    konki_rgb8_t* frame = NULL;
    if (physical != 0) {
        frame = (konki_rgb8_t*)calloc(physical, sizeof(konki_rgb8_t));
        if (frame == NULL) {
            ESP_LOGE(TAG, "OOM: can't alloc frame for %" PRIu32 " LEDs", physical);
        }
    }

    uint32_t base_hue = 0;
    uint32_t last_imu_log_ms = 0;

    while (true) {
        if (frame != NULL) {
            for (uint32_t i = 0; i < physical; i++) {
                const uint16_t hue = (uint16_t)((base_hue + (i * 360U) / physical) % 360U);
                frame[i] = hsv_to_rgb(hue, 255, 64); // safe brightness for smoke-tests
            }

            const konki_platform_status_t st = konki_platform_led_write_frame(frame, physical);
            if (st != KONKI_PLATFORM_OK) {
                ESP_LOGW(TAG, "led_write_frame status=%d", (int)st);
            }

            base_hue = (base_hue + 3) % 360;
        }

        const uint32_t now_ms = konki_platform_now_ms();
        if (caps.has_imu && (now_ms - last_imu_log_ms) >= 200) {
            konki_imu_sample_t s = {};
            if (konki_platform_imu_read_sample(&s)) {
                ESP_LOGI(TAG,
                         "imu: a[g]=%.2f %.2f %.2f | g[dps]=%.1f %.1f %.1f | t=%.2fC",
                         s.ax_g, s.ay_g, s.az_g,
                         s.gx_dps, s.gy_dps, s.gz_dps,
                         s.temp_c);
            } else {
                ESP_LOGW(TAG, "imu: no data");
            }
            last_imu_log_ms = now_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(30)); // ~33 FPS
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
        .i2c_freq_hz = 400000 ,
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

    // Stage 2: run smoke-tests before building business logic on top.
    run_platform_smoke_tests(caps);
}

