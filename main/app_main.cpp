/*
 * KonkiLED app (composition root) - Этап 3 (скелет core).
 *
 * Пайплайн: режим -> кадр -> лимитер max_brightness_pct -> platform_led_write_frame()
 */

#include <inttypes.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"

#include "konki_core.hpp"
#include "konki_platform.h"

static const char* TAG = "KonkiLED";

static QueueHandle_t s_imu_queue = NULL;

// Временная опция для отладки UX: короткая "вспышка" при переключении режима.
// Выключить можно, поставив false.
static constexpr bool kModeSwitchFlashEnabled = true;
static constexpr uint32_t kModeSwitchFlashMs = 100;
static constexpr konki_rgb8_t kModeSwitchFlashBaseColor = {255, 0, 0}; // красный

static konki_rgb8_t* s_flash_frame = NULL;
static uint32_t s_flash_frame_capacity = 0;
static uint32_t s_flash_until_ms = 0;
static uint32_t s_flash_led_count = 0;
static konki_rgb8_t s_flash_color = {255, 0, 0};

static uint8_t clamp_u8(uint32_t v, uint32_t lo, uint32_t hi)
{
    if (v < lo) return (uint8_t)lo;
    if (v > hi) return (uint8_t)hi;
    return (uint8_t)v;
}

static konki_rgb8_t scale_rgb_pct(konki_rgb8_t c, uint8_t brightness_pct)
{
    const uint8_t br = clamp_u8(brightness_pct, 0, 100);
    c.r = (uint8_t)(((uint32_t)c.r * br + 50) / 100);
    c.g = (uint8_t)(((uint32_t)c.g * br + 50) / 100);
    c.b = (uint8_t)(((uint32_t)c.b * br + 50) / 100);
    return c;
}

static void fill_frame(konki_rgb8_t* frame, uint32_t n, konki_rgb8_t c)
{
    if (frame == NULL) return;
    for (uint32_t i = 0; i < n; i++) {
        frame[i] = c;
    }
}

static void render_flash_if_active(uint32_t now_ms)
{
    if (!kModeSwitchFlashEnabled) return;
    if (s_flash_frame == NULL) return;
    if (s_flash_until_ms == 0) return;
    if (now_ms >= s_flash_until_ms) {
        s_flash_until_ms = 0;
        s_flash_led_count = 0;
        return;
    }

    uint32_t n = s_flash_led_count;
    if (n == 0) {
        n = s_flash_frame_capacity;
    }
    if (n > s_flash_frame_capacity) {
        n = s_flash_frame_capacity;
    }
    if (n == 0) return;

    fill_frame(s_flash_frame, n, s_flash_color);
    (void)konki_platform_led_write_frame(s_flash_frame, n);
}

static konki::ModeId next_mode(konki::ModeId m)
{
    using M = konki::ModeId;
    switch (m) {
        case M::Static: return M::ColorCycle;
        case M::ColorCycle: return M::Rainbow;
        case M::Rainbow: return M::DynamicDirection;
        case M::DynamicDirection: return M::DynamicSpeed;
        case M::DynamicSpeed: return M::DynamicBrightnessUp;
        case M::DynamicBrightnessUp: return M::DynamicBrightnessDown;
        case M::DynamicBrightnessDown: return M::Static;
        default: return M::Rainbow;
    }
}

static void imu_task(void* arg)
{
    (void)arg;

    // 100–200 Гц достаточно для motion-метрик в MVP.
    while (true) {
        konki_imu_sample_t s = {};
        if (konki_platform_imu_read_sample(&s)) {
            if (s_imu_queue != NULL) {
                (void)xQueueOverwrite(s_imu_queue, &s);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5)); // 200 Гц
    }
}

extern "C" void app_main(void)
{
    const konki_board_config_t cfg = {
        // LED (WS2812B)
        .led_data_gpio = 10,
        .led_count_physical = 60,
        .led_color_order = KONKI_LED_COLOR_ORDER_GRB,

        // I2C / MPU6050 (рекомендуемые пины для ESP32-C3 SuperMini)
        .i2c_port = 0,
        .i2c_sda_gpio = 6,
        .i2c_scl_gpio = 7,
        .i2c_freq_hz = 400000,
        // Адрес I2C (7-бит): AD0=GND -> 0x68, AD0=VCC -> 0x69
        .mpu_i2c_addr = 0x68,
        .mpu_acce_fs = KONKI_MPU_ACCE_FS_4G,
        .mpu_gyro_fs = KONKI_MPU_GYRO_FS_500DPS,
        .mpu_int_gpio = -1,

        // Кнопка (MVP: используем BOOT для тестов переключения режимов)
        .button_source = KONKI_BUTTON_SOURCE_BOOT,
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

    if (kModeSwitchFlashEnabled && caps.led_count_physical != 0) {
        s_flash_frame_capacity = caps.led_count_physical;
        s_flash_frame = (konki_rgb8_t*)calloc(s_flash_frame_capacity, sizeof(konki_rgb8_t));
        if (s_flash_frame == NULL) {
            ESP_LOGE(TAG, "OOM: can't allocate flash frame");
            s_flash_frame_capacity = 0;
        }
    }

    // Дефолты MVP для Stage 3: режим + глобальный ограничитель максимальной яркости.
    konki::settings_command_t cmd = {};
    cmd.type = konki::SettingsCommandType::SetMode;
    cmd.mode = konki::ModeId::DynamicSpeed;
    (void)core.apply_command(cmd);

    cmd = {};
    cmd.type = konki::SettingsCommandType::SetMaxBrightnessPct;
    cmd.max_brightness_pct = 80;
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
        // Кнопка -> переключение режима (single-writer: изменения применяет app через команды).
        if (caps.has_button) {
            konki_button_event_t ev = {};
            if (konki_platform_input_poll(&ev)) {
                if (ev.type == KONKI_BUTTON_EVENT_PRESS) {
                    const konki::user_settings_t s = core.settings_snapshot();
                    konki::settings_command_t c = {};
                    c.type = konki::SettingsCommandType::SetMode;
                    c.mode = next_mode(s.mode);
                    (void)core.apply_command(c);
                    ESP_LOGI(TAG, "mode -> %d", (int)c.mode);

                    // Вспышка (100 мс) после нажатия: показываем красный, с учётом max_brightness_pct.
                    if (kModeSwitchFlashEnabled && s_flash_frame != NULL) {
                        const uint8_t br = clamp_u8(s.max_brightness_pct, 0, 100);
                        s_flash_color = scale_rgb_pct(kModeSwitchFlashBaseColor, br);
                        s_flash_led_count = s.led_count;
                        s_flash_until_ms = ev.timestamp_ms + kModeSwitchFlashMs;
                        render_flash_if_active(ev.timestamp_ms); // показать сразу
                    }
                } else if (ev.type == KONKI_BUTTON_EVENT_LONG_PRESS) {
                    // Зарезервировано под будущие действия (например, переключение яркости/спецрежим).
                    ESP_LOGI(TAG, "button long press");
                }
            }
        }

        // Кормим motion-сервис последней IMU-пробой (не блокирует LED-цикл).
        if (s_imu_queue != NULL) {
            konki_imu_sample_t s = {};
            if (xQueueReceive(s_imu_queue, &s, 0) == pdTRUE) {
                core.on_imu_sample(s);
            }
        }

        // Цикл эффекта (30–60 FPS): рендер + вывод на ленту.
        const uint32_t now_ms = konki_platform_now_ms();
        if ((now_ms - last_effect_ms) >= 30) {
            const uint32_t dt_ms = now_ms - last_effect_ms;
            last_effect_ms = now_ms;

            // Если активна вспышка — временно переопределяем вывод на ленту.
            if (kModeSwitchFlashEnabled && s_flash_until_ms != 0 && now_ms < s_flash_until_ms && s_flash_frame != NULL) {
                render_flash_if_active(now_ms);
            } else {
                core.tick(now_ms, dt_ms);
            }
        }

        // Отладка motion-метрик (Gate 4): не слишком часто.
        if (caps.has_imu && (now_ms - last_motion_log_ms) >= 250) {
            const konki::motion_metrics_t m = core.motion_snapshot();
            ESP_LOGI(TAG, "motion: activity=%.2f stationary=%d a_forward=%.3fg",
                     m.activity, (int)m.is_stationary, m.a_forward_g);
            last_motion_log_ms = now_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(5)); // небольшой yield
    }
}

