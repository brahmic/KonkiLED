/*
 * KonkiLED app (composition root) - Этап 3 (скелет core).
 *
 * Пайплайн: режим -> кадр -> лимитер max_brightness_pct -> platform_led_write_frame()
 */

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_system.h"

#include "driver/temperature_sensor.h"

#include "konki_core.hpp"
#include "konki_platform.h"
#include "konki_web.hpp"

static const char* TAG = "KonkiLED";

static QueueHandle_t s_imu_queue = NULL;
static QueueHandle_t s_web_req_queue = NULL;

// Временная опция для отладки UX: короткая "вспышка" при переключении режима.
// Выключить можно, поставив false.
static constexpr bool kModeSwitchFlashEnabled = true;
static constexpr uint32_t kModeSwitchFlashMs = 100;
static constexpr konki_rgb8_t kModeSwitchFlashBaseColor = {255, 0, 0}; // красный

// Вспышка при подключении к STA (три раза зелёным).
static constexpr uint32_t kStaConnectFlashOnMs = 120;
static constexpr uint32_t kStaConnectFlashOffMs = 120;
static constexpr uint32_t kStaConnectFlashCount = 3;
static constexpr konki_rgb8_t kStaConnectFlashBaseColor = {0, 255, 0}; // зелёный

static konki_rgb8_t* s_flash_frame = NULL;
static uint32_t s_flash_frame_capacity = 0;
static uint32_t s_flash_until_ms = 0;
static uint32_t s_flash_led_count = 0;
static konki_rgb8_t s_flash_color = {255, 0, 0};

static uint32_t s_sta_flash_led_count = 0;
static uint32_t s_sta_flash_next_ms = 0;
static uint32_t s_sta_flash_remaining = 0;
static bool s_sta_flash_on = false;
static konki_rgb8_t s_sta_flash_color = {0, 255, 0};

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

static void start_sta_connect_flash(uint32_t now_ms, uint32_t led_count, uint8_t max_brightness_pct)
{
    if (s_flash_frame == NULL || s_flash_frame_capacity == 0) return;
    s_sta_flash_led_count = (led_count != 0) ? led_count : s_flash_frame_capacity;
    s_sta_flash_color = scale_rgb_pct(kStaConnectFlashBaseColor, max_brightness_pct);
    s_sta_flash_remaining = kStaConnectFlashCount * 2; // on+off = 1
    s_sta_flash_on = false;
    s_sta_flash_next_ms = now_ms; // стартуем сразу
}

static bool render_sta_flash_if_active(uint32_t now_ms)
{
    if (s_flash_frame == NULL || s_flash_frame_capacity == 0) return false;
    if (s_sta_flash_remaining == 0) return false;

    if (now_ms >= s_sta_flash_next_ms) {
        s_sta_flash_on = !s_sta_flash_on;
        s_sta_flash_remaining--;
        const uint32_t dur = s_sta_flash_on ? kStaConnectFlashOnMs : kStaConnectFlashOffMs;
        s_sta_flash_next_ms = now_ms + dur;
    }

    if (s_sta_flash_on) {
        uint32_t n = s_sta_flash_led_count;
        if (n == 0) n = s_flash_frame_capacity;
        if (n > s_flash_frame_capacity) n = s_flash_frame_capacity;
        if (n == 0) return false;
        fill_frame(s_flash_frame, n, s_sta_flash_color);
        (void)konki_platform_led_write_frame(s_flash_frame, n);
        return true;
    }
    return false;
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
        .led_count_physical =8,
        .led_color_order = KONKI_LED_COLOR_ORDER_GRB,

        // I2C / MPU6050 (рекомендуемые пины для ESP32-C3 SuperMini)
        .i2c_port = 0,
        .i2c_sda_gpio = 6,
        .i2c_scl_gpio = 7,
        .i2c_freq_hz = 200000,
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

    // --- Web (Wi-Fi + HTTP + LittleFS + API) ---
    s_web_req_queue = xQueueCreate(8, sizeof(konki::web::request_t*));
    if (s_web_req_queue == NULL) {
        ESP_LOGE(TAG, "OOM: can't create web request queue");
    }

    // Load persisted settings (best-effort).
    (void)konki::web::nvs_init_once();
    konki::web::system_settings_t system_applied = {};
    (void)konki::web::nvs_load_system_settings(&system_applied);
    konki::web::system_settings_t system_staged = system_applied;

    konki::user_settings_t saved_user = {};
    const bool has_saved_user = konki::web::nvs_load_user_settings(&saved_user);
    if (has_saved_user) {
        (void)core.set_settings_snapshot(saved_user);
        ESP_LOGI(TAG, "loaded user settings from NVS");
    } else {
        // Дефолты MVP: режим + глобальный ограничитель максимальной яркости.
        konki::settings_command_t cmd = {};
        cmd.type = konki::SettingsCommandType::SetMode;
        cmd.mode = konki::ModeId::DynamicSpeed;
        (void)core.apply_command(cmd);

        cmd = {};
        cmd.type = konki::SettingsCommandType::SetMaxBrightnessPct;
        cmd.max_brightness_pct = 80;
        (void)core.apply_command(cmd);
    }

    const bool web_ok = (s_web_req_queue != NULL) &&
                        konki::web::start({
                            .request_queue = s_web_req_queue,
                            .fs_partition_label = "storage",
                            .fs_base_path = "/www",
                            .ap_ssid_default = "KonkiLED",
                            .system_initial = system_applied,
                        });
    ESP_LOGI(TAG, "web=%d", (int)web_ok);

    if (caps.has_imu) {
        s_imu_queue = xQueueCreate(1, sizeof(konki_imu_sample_t));
        if (s_imu_queue == NULL) {
            ESP_LOGE(TAG, "OOM: can't create IMU queue");
        } else {
            (void)xTaskCreate(imu_task, "imu", 4096, NULL, 5, NULL);
        }
    }

    // CPU temperature sensor (optional telemetry for Web UI)
    temperature_sensor_handle_t tsens = NULL;
    float cpu_temp_c = 0.0f;
    bool cpu_temp_available = false;
    bool cpu_temp_valid = false;
    uint32_t last_cpu_temp_ms = 0;
    {
        const temperature_sensor_config_t tsens_cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(0, 80);
        if (temperature_sensor_install(&tsens_cfg, &tsens) == ESP_OK) {
            (void)temperature_sensor_enable(tsens);
            cpu_temp_available = true;
            ESP_LOGI(TAG, "tsens: enabled");
        } else {
            cpu_temp_available = false;
            ESP_LOGW(TAG, "tsens: not available");
        }
    }

    uint32_t last_effect_ms = konki_platform_now_ms();
    uint32_t last_motion_log_ms = last_effect_ms;
    uint32_t last_web_snapshot_ms = last_effect_ms;

    // Persist (NVS): user = debounced, system = manual (commit)
    bool user_dirty = false;
    bool user_saving = false;
    bool system_dirty = false;
    uint32_t user_save_deadline_ms = 0;
    const uint32_t user_debounce_ms = 2500;

    konki_imu_sample_t last_imu = {};
    bool has_last_imu = false;

    uint32_t reboot_at_ms = 0;

    // Первичный снапшот для Web API (чтобы GET сразу отдавал корректные данные).
    if (web_ok) {
        konki::web::snapshot_t snap = {};
        snap.caps = caps;
        snap.settings_revision = core.settings_revision();
        snap.user = core.settings_snapshot();
        snap.system = system_staged;
        snap.persist.user_dirty = user_dirty;
        snap.persist.user_saving = user_saving;
        snap.persist.system_dirty = system_dirty;
        snap.motion = core.motion_snapshot();
        snap.last_imu = last_imu;
        snap.has_last_imu = has_last_imu;
        snap.cpu_temp_c = cpu_temp_c;
        snap.cpu_temp_available = cpu_temp_available;
        snap.cpu_temp_valid = cpu_temp_valid;
        konki::web::update_snapshot(snap);
        last_web_snapshot_ms = last_effect_ms;
    }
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

                    // Persist user settings with debounce
                    user_dirty = true;
                    user_saving = true;
                    user_save_deadline_ms = ev.timestamp_ms + user_debounce_ms;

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
                last_imu = s;
                has_last_imu = true;
            }
        }

        // Цикл эффекта (30–60 FPS): рендер + вывод на ленту.
        const uint32_t now_ms = konki_platform_now_ms();

        // Событие: STA подключилась (получен IP) — три раза моргнуть зелёным.
        if (konki::web::take_sta_connected_event()) {
            const konki::user_settings_t s = core.settings_snapshot();
            start_sta_connect_flash(now_ms, s.led_count, s.max_brightness_pct);
        }

        // CPU temp sampling (slow)
        if (tsens != NULL && (now_ms - last_cpu_temp_ms) >= 1000) {
            float t = 0.0f;
            if (temperature_sensor_get_celsius(tsens, &t) == ESP_OK) {
                cpu_temp_c = t;
                cpu_temp_valid = true;
            } else {
                cpu_temp_valid = false;
            }
            last_cpu_temp_ms = now_ms;
        }

        // Process web requests (POST /api/*) produced by konki_web.
        if (s_web_req_queue != NULL) {
            konki::web::request_t* r = nullptr;
            while (xQueueReceive(s_web_req_queue, &r, 0) == pdTRUE) {
                bool ok = true;

                // Apply core commands (user scope => debounced persist).
                for (uint32_t i = 0; i < r->cmd_count; i++) {
                    const konki::ApplyStatus st2 = core.apply_command(r->cmds[i]);
                    if (st2 == konki::ApplyStatus::Invalid) {
                        ok = false;
                        break;
                    }
                }
                if (ok && r->cmd_count > 0) {
                    user_dirty = true;
                    user_saving = true;
                    user_save_deadline_ms = now_ms + user_debounce_ms;
                }

                // Stage system settings (manual persist).
                if (r->system_patch_mask != 0) {
                    if (r->system_patch_mask & konki::web::kSysPatchWifiMode) {
                        system_staged.wifi_mode = r->system_patch.wifi_mode;
                    }
                    if (r->system_patch_mask & konki::web::kSysPatchApSsid) {
                        strncpy(system_staged.ap_ssid, r->system_patch.ap_ssid, sizeof(system_staged.ap_ssid));
                        system_staged.ap_ssid[sizeof(system_staged.ap_ssid) - 1] = '\0';
                    }
                    if (r->system_patch_mask & konki::web::kSysPatchApPassword) {
                        strncpy(system_staged.ap_password, r->system_patch.ap_password, sizeof(system_staged.ap_password));
                        system_staged.ap_password[sizeof(system_staged.ap_password) - 1] = '\0';
                    }
                    if (r->system_patch_mask & konki::web::kSysPatchStaSsid) {
                        strncpy(system_staged.sta_ssid, r->system_patch.sta_ssid, sizeof(system_staged.sta_ssid));
                        system_staged.sta_ssid[sizeof(system_staged.sta_ssid) - 1] = '\0';
                    }
                    if (r->system_patch_mask & konki::web::kSysPatchStaPassword) {
                        strncpy(system_staged.sta_password, r->system_patch.sta_password, sizeof(system_staged.sta_password));
                        system_staged.sta_password[sizeof(system_staged.sta_password) - 1] = '\0';
                    }
                    system_dirty = true;
                }

                // Actions
                if (r->action_settings_commit_system) {
                    if (konki::web::nvs_save_system_settings(system_staged)) {
                        system_applied = system_staged;
                        system_dirty = false;
                        konki::web::apply_system_settings(system_applied);
                    } else {
                        ok = false;
                    }
                }
                if (r->action_reboot) {
                    reboot_at_ms = now_ms + 250;
                }

                const uint32_t rev = core.settings_revision();
                if (!ok) {
                    konki::web::reply_error(r, "INTERNAL", "apply failed", rev);
                } else {
                    konki::web::reply_ok(r, rev, r->persist);
                }
            }
        }

        // Debounced NVS save for user settings.
        if (user_dirty && user_save_deadline_ms != 0 && now_ms >= user_save_deadline_ms) {
            const konki::user_settings_t s = core.settings_snapshot();
            if (konki::web::nvs_save_user_settings(s)) {
                user_dirty = false;
                user_saving = false;
            } else {
                user_saving = false;
            }
            user_save_deadline_ms = 0;
        }

        // Scheduled reboot (after sending HTTP response)
        if (reboot_at_ms != 0 && now_ms >= reboot_at_ms) {
            ESP_LOGW(TAG, "reboot...");
            esp_restart();
        }

        if ((now_ms - last_effect_ms) >= 30) {
            const uint32_t dt_ms = now_ms - last_effect_ms;
            last_effect_ms = now_ms;

            // Если активна вспышка — временно переопределяем вывод на ленту.
            if (render_sta_flash_if_active(now_ms)) {
                // приоритет: STA flash
            } else if (kModeSwitchFlashEnabled && s_flash_until_ms != 0 && now_ms < s_flash_until_ms && s_flash_frame != NULL) {
                render_flash_if_active(now_ms);
            } else {
                core.tick(now_ms, dt_ms);
            }
        }

        // Update web snapshot (cheap, throttled).
        if (web_ok && (now_ms - last_web_snapshot_ms) >= 100) {
            konki::web::snapshot_t snap = {};
            snap.caps = caps;
            snap.settings_revision = core.settings_revision();
            snap.user = core.settings_snapshot();
            snap.system = system_staged;
            snap.persist.user_dirty = user_dirty;
            snap.persist.user_saving = user_saving;
            snap.persist.system_dirty = system_dirty;
            snap.motion = core.motion_snapshot();
            snap.last_imu = last_imu;
            snap.has_last_imu = has_last_imu;
            snap.cpu_temp_c = cpu_temp_c;
            snap.cpu_temp_available = cpu_temp_available;
            snap.cpu_temp_valid = cpu_temp_valid;
            konki::web::update_snapshot(snap);
            last_web_snapshot_ms = now_ms;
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

