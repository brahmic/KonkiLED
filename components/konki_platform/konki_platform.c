/*
 * KonkiLED platform skeleton implementation.
 *
 * Platform smoke-tests (Stage 2): LED + IMU + time.
 */

#include "konki_platform.h"

#include <inttypes.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "driver/i2c.h"
#include "driver/gpio.h"

#include "led_strip.h"
#include "led_strip_rmt.h"

#include "mpu6050.h"

static const char* TAG = "konki_platform";

static bool s_inited = false;
static konki_board_config_t s_cfg;
static konki_platform_caps_t s_caps;

static led_strip_handle_t s_strip = NULL;
static mpu6050_handle_t s_mpu = NULL;
static bool s_i2c_inited = false;
static uint32_t s_last_led_err_log_ms = 0;
static uint32_t s_last_imu_err_log_ms = 0;
static uint32_t s_last_imu_init_attempt_ms = 0;

// Button (polled, MVP)
static bool s_btn_inited = false;
static int s_btn_gpio = -1;
static int s_btn_active_level = 0; // 0/1
static bool s_btn_raw_pressed = false;
static bool s_btn_stable_pressed = false;
static uint32_t s_btn_last_raw_change_ms = 0;
static uint32_t s_btn_press_start_ms = 0;
static bool s_btn_long_sent = false;

#define KONKI_BOOT_BUTTON_GPIO 9

static bool is_gpio_valid(int gpio_num)
{
    return gpio_num >= 0;
}

static uint32_t u32_min(uint32_t a, uint32_t b)
{
    return (a < b) ? a : b;
}

static led_color_component_format_t map_color_order(konki_led_color_order_t order)
{
    switch (order) {
        case KONKI_LED_COLOR_ORDER_RGB:
            return LED_STRIP_COLOR_COMPONENT_FMT_RGB;
        case KONKI_LED_COLOR_ORDER_GRB:
        default:
            return LED_STRIP_COLOR_COMPONENT_FMT_GRB;
    }
}

static mpu6050_acce_fs_t map_acce_fs(konki_mpu_acce_fs_t fs)
{
    switch (fs) {
        case KONKI_MPU_ACCE_FS_2G:
            return ACCE_FS_2G;
        case KONKI_MPU_ACCE_FS_4G:
            return ACCE_FS_4G;
        case KONKI_MPU_ACCE_FS_8G:
            return ACCE_FS_8G;
        case KONKI_MPU_ACCE_FS_16G:
        default:
            return ACCE_FS_16G;
    }
}

static mpu6050_gyro_fs_t map_gyro_fs(konki_mpu_gyro_fs_t fs)
{
    switch (fs) {
        case KONKI_MPU_GYRO_FS_250DPS:
            return GYRO_FS_250DPS;
        case KONKI_MPU_GYRO_FS_500DPS:
            return GYRO_FS_500DPS;
        case KONKI_MPU_GYRO_FS_1000DPS:
            return GYRO_FS_1000DPS;
        case KONKI_MPU_GYRO_FS_2000DPS:
        default:
            return GYRO_FS_2000DPS;
    }
}

static void caps_recompute_(void)
{
    // Capabilities describe "what is expected/present", not "what is currently working".
    // Runtime errors (e.g. I2C glitches) should not flip capabilities on/off.
    s_caps.led_count_physical = s_cfg.led_count_physical;
    s_caps.has_imu = is_gpio_valid(s_cfg.i2c_sda_gpio) && is_gpio_valid(s_cfg.i2c_scl_gpio);
    switch (s_cfg.button_source) {
        case KONKI_BUTTON_SOURCE_BOOT:
            s_caps.has_button = true;
            break;
        case KONKI_BUTTON_SOURCE_EXTERNAL:
            s_caps.has_button = is_gpio_valid(s_cfg.button_gpio);
            break;
        case KONKI_BUTTON_SOURCE_NONE:
        default:
            s_caps.has_button = false;
            break;
    }
}

static void led_deinit_(void)
{
    if (s_strip != NULL) {
        (void)led_strip_clear(s_strip);
        (void)led_strip_refresh(s_strip);
        (void)led_strip_del(s_strip);
        s_strip = NULL;
    }
}

static void imu_deinit_(void)
{
    if (s_mpu != NULL) {
        mpu6050_delete(s_mpu);
        s_mpu = NULL;
    }
}

static void input_deinit_(void)
{
    s_btn_inited = false;
    s_btn_gpio = -1;
    s_btn_active_level = 0;
    s_btn_raw_pressed = false;
    s_btn_stable_pressed = false;
    s_btn_last_raw_change_ms = 0;
    s_btn_press_start_ms = 0;
    s_btn_long_sent = false;
}

static void input_init_(void)
{
    input_deinit_();

    if (s_cfg.button_source == KONKI_BUTTON_SOURCE_NONE) {
        return;
    }

    int gpio_num = -1;
    if (s_cfg.button_source == KONKI_BUTTON_SOURCE_BOOT) {
        gpio_num = KONKI_BOOT_BUTTON_GPIO;
    } else if (s_cfg.button_source == KONKI_BUTTON_SOURCE_EXTERNAL) {
        gpio_num = s_cfg.button_gpio;
    }

    if (!is_gpio_valid(gpio_num)) {
        ESP_LOGW(TAG, "button init skipped: invalid gpio (%d)", gpio_num);
        return;
    }

    const bool active_low = (s_cfg.button_active_level == KONKI_BUTTON_ACTIVE_LOW);
    const gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << gpio_num),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = active_low ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = active_low ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const esp_err_t err = gpio_config(&io_conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config(button=%d) failed: %s", gpio_num, esp_err_to_name(err));
        return;
    }

    s_btn_gpio = gpio_num;
    s_btn_active_level = active_low ? 0 : 1;
    const uint32_t now_ms = konki_platform_now_ms();
    const int level = gpio_get_level((gpio_num_t)s_btn_gpio);
    const bool pressed = (level == s_btn_active_level);
    s_btn_raw_pressed = pressed;
    s_btn_stable_pressed = pressed;
    s_btn_last_raw_change_ms = now_ms;
    s_btn_press_start_ms = pressed ? now_ms : 0;
    s_btn_long_sent = false;
    s_btn_inited = true;

    ESP_LOGI(TAG, "button ok: source=%d gpio=%d active=%s",
             (int)s_cfg.button_source,
             s_btn_gpio,
             active_low ? "LOW" : "HIGH");
}

static void i2c_deinit_(void)
{
    if (!s_i2c_inited) {
        return;
    }
    // Keep it simple for MVP: we don't uninstall the driver to avoid
    // potential conflicts if other components start using I2C later.
    s_i2c_inited = false;
}

static bool i2c_init_(void)
{
    if (s_i2c_inited) {
        return true;
    }

    if (!is_gpio_valid(s_cfg.i2c_sda_gpio) || !is_gpio_valid(s_cfg.i2c_scl_gpio)) {
        return false;
    }

    i2c_config_t conf = {0};
    conf.mode = I2C_MODE_MASTER;
    conf.sda_io_num = s_cfg.i2c_sda_gpio;
    conf.scl_io_num = s_cfg.i2c_scl_gpio;
    conf.sda_pullup_en = GPIO_PULLUP_ENABLE;
    conf.scl_pullup_en = GPIO_PULLUP_ENABLE;
    conf.master.clk_speed = (s_cfg.i2c_freq_hz != 0) ? s_cfg.i2c_freq_hz : 400000;
    conf.clk_flags = 0;

    esp_err_t err = i2c_param_config((i2c_port_t)s_cfg.i2c_port, &conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_param_config failed: %s", esp_err_to_name(err));
        return false;
    }

    err = i2c_driver_install((i2c_port_t)s_cfg.i2c_port, conf.mode, 0, 0, 0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "i2c_driver_install failed: %s", esp_err_to_name(err));
        return false;
    }

    s_i2c_inited = true;
    return true;
}

static void led_init_(void)
{
    led_deinit_();

    if (!is_gpio_valid(s_cfg.led_data_gpio) || s_cfg.led_count_physical == 0) {
        return;
    }

    led_strip_config_t strip_config = {
        .strip_gpio_num = s_cfg.led_data_gpio,
        .max_leds = s_cfg.led_count_physical,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = map_color_order(s_cfg.led_color_order),
        .flags.invert_out = false,
    };

    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 0,       // default 10MHz
        .mem_block_symbols = 0,   // default
        .flags.with_dma = 0,
    };

    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "led_strip_new_rmt_device failed: %s", esp_err_to_name(err));
        s_strip = NULL;
        return;
    }

    (void)led_strip_clear(s_strip);
    (void)led_strip_refresh(s_strip);
}

static void imu_init_(void)
{
    imu_deinit_();

    if (!i2c_init_()) {
        return;
    }

    // `mpu_i2c_addr` is the I2C address (7-bit): typically 0x68 or 0x69.
    // If user misconfigures it, we still try auto-detect 0x68/0x69 for robustness.
    uint8_t addrs[2] = {0};
    uint32_t addr_count = 0;
    if (s_cfg.mpu_i2c_addr == 0) {
        addrs[0] = 0x68;
        addrs[1] = 0x69;
        addr_count = 2;
    } else if (s_cfg.mpu_i2c_addr == 0x68 || s_cfg.mpu_i2c_addr == 0x69) {
        addrs[0] = s_cfg.mpu_i2c_addr;
        addr_count = 1;
    } else {
        ESP_LOGW(TAG, "mpu_i2c_addr=0x%02X looks wrong (expected 0x68/0x69); trying 0x68 and 0x69",
                 (unsigned)s_cfg.mpu_i2c_addr);
        addrs[0] = 0x68;
        addrs[1] = 0x69;
        addr_count = 2;
    }

    for (uint32_t idx = 0; idx < addr_count; idx++) {
        const uint8_t addr = addrs[idx];
        mpu6050_handle_t cand = mpu6050_create((i2c_port_t)s_cfg.i2c_port, addr);
        if (cand == NULL) {
            continue;
        }

        // Some modules need a short time after power-up/reset before responding.
        vTaskDelay(pdMS_TO_TICKS(10));

        esp_err_t err = ESP_FAIL;
        for (int attempt = 0; attempt < 5; attempt++) {
            err = mpu6050_wake_up(cand);
            if (err == ESP_OK) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "mpu wake_up failed at addr=0x%02X: %s", (unsigned)addr, esp_err_to_name(err));
            mpu6050_delete(cand);
            continue;
        }

        err = mpu6050_config(cand, map_acce_fs(s_cfg.mpu_acce_fs), map_gyro_fs(s_cfg.mpu_gyro_fs));
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "mpu config failed at addr=0x%02X: %s", (unsigned)addr, esp_err_to_name(err));
            mpu6050_delete(cand);
            continue;
        }

        uint8_t who = 0;
        err = mpu6050_get_deviceid(cand, &who);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "mpu get_deviceid failed at addr=0x%02X: %s", (unsigned)addr, esp_err_to_name(err));
            mpu6050_delete(cand);
            continue;
        }

        // Note:
        // - MPU6050 обычно возвращает WHO_AM_I = 0x68
        // - MPU6500/MPU9250 и некоторые "MPU6050" клоны возвращают WHO_AM_I = 0x70
        // Для MVP принимаем оба значения, т.к. базовые регистры accel/gyro/temp совместимы для наших нужд.
        if (who != 0x68 && who != 0x70) {
            ESP_LOGE(TAG, "mpu WHO_AM_I mismatch at addr=0x%02X: 0x%02X (expected 0x68 or 0x70)",
                     (unsigned)addr, (unsigned)who);
            mpu6050_delete(cand);
            continue;
        }

        s_mpu = cand;
        ESP_LOGI(TAG, "imu ok: addr=0x%02X WHO_AM_I=0x%02X", (unsigned)addr, (unsigned)who);
        return;
    }

    ESP_LOGE(TAG, "imu init failed: no device at addr candidates");
}

konki_platform_status_t konki_platform_init(const konki_board_config_t* cfg)
{
    if (cfg == NULL) {
        return KONKI_PLATFORM_ERR_INVALID_ARG;
    }

    // Re-init (safe for development / smoke-tests).
    if (s_inited) {
        led_deinit_();
        imu_deinit_();
        input_deinit_();
        i2c_deinit_();
        s_inited = false;
    }

    memset(&s_cfg, 0, sizeof(s_cfg));
    memcpy(&s_cfg, cfg, sizeof(s_cfg));

    led_init_();
    imu_init_();
    input_init_();
    caps_recompute_();

    ESP_LOGI(TAG,
             "init: LED gpio=%d count=%" PRIu32 " order=%d | I2C port=%d sda=%d scl=%d freq=%" PRIu32 " addr=0x%02X",
             s_cfg.led_data_gpio,
             s_cfg.led_count_physical,
             (int)s_cfg.led_color_order,
             s_cfg.i2c_port,
             s_cfg.i2c_sda_gpio,
             s_cfg.i2c_scl_gpio,
             s_cfg.i2c_freq_hz,
             (unsigned)s_cfg.mpu_i2c_addr);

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
    if (!s_inited) {
        return KONKI_PLATFORM_ERR_NOT_INITIALIZED;
    }
    if (s_strip == NULL) {
        return KONKI_PLATFORM_ERR_NOT_SUPPORTED;
    }
    if (frame_rgb == NULL) {
        return KONKI_PLATFORM_ERR_INVALID_ARG;
    }

    const uint32_t physical = s_cfg.led_count_physical;
    const uint32_t n = u32_min(led_count, physical);

    // Render provided frame (RGB in memory) and clear the rest.
    for (uint32_t i = 0; i < n; i++) {
        const konki_rgb8_t c = frame_rgb[i];
        const esp_err_t err = led_strip_set_pixel(s_strip, i, c.r, c.g, c.b);
        if (err != ESP_OK) {
            const uint32_t now_ms = konki_platform_now_ms();
            if (now_ms - s_last_led_err_log_ms >= 1000) {
                ESP_LOGE(TAG, "led_strip_set_pixel failed: %s", esp_err_to_name(err));
                s_last_led_err_log_ms = now_ms;
            }
            return KONKI_PLATFORM_ERR_INTERNAL;
        }
    }
    for (uint32_t i = n; i < physical; i++) {
        (void)led_strip_set_pixel(s_strip, i, 0, 0, 0);
    }

    const esp_err_t err = led_strip_refresh(s_strip);
    if (err != ESP_OK) {
        const uint32_t now_ms = konki_platform_now_ms();
        if (now_ms - s_last_led_err_log_ms >= 1000) {
            ESP_LOGE(TAG, "led_strip_refresh failed: %s", esp_err_to_name(err));
            s_last_led_err_log_ms = now_ms;
        }
        return KONKI_PLATFORM_ERR_INTERNAL;
    }

    return KONKI_PLATFORM_OK;
}

bool konki_platform_imu_read_sample(konki_imu_sample_t* out_sample)
{
    if (!s_inited) {
        return false;
    }
    if (out_sample == NULL) {
        return false;
    }

    if (s_mpu == NULL) {
        // If IMU didn't come up at boot (power-up timing, wrong addr, etc.),
        // retry init with a low frequency to avoid stalling the whole app.
        const uint32_t now_ms = konki_platform_now_ms();
        if (now_ms - s_last_imu_init_attempt_ms >= 1000) {
            s_last_imu_init_attempt_ms = now_ms;
            ESP_LOGW(TAG, "imu not ready, retry init...");
            imu_init_();
        }
        if (s_mpu == NULL) {
            return false;
        }
    }

    mpu6050_acce_value_t acce = {0};
    mpu6050_gyro_value_t gyro = {0};
    mpu6050_temp_value_t temp = {0};

    esp_err_t err = mpu6050_get_acce(s_mpu, &acce);
    if (err != ESP_OK) {
        const uint32_t now_ms = konki_platform_now_ms();
        if (now_ms - s_last_imu_err_log_ms >= 1000) {
            ESP_LOGW(TAG, "mpu6050_get_acce failed: %s", esp_err_to_name(err));
            s_last_imu_err_log_ms = now_ms;
        }
        return false;
    }
    err = mpu6050_get_gyro(s_mpu, &gyro);
    if (err != ESP_OK) {
        const uint32_t now_ms = konki_platform_now_ms();
        if (now_ms - s_last_imu_err_log_ms >= 1000) {
            ESP_LOGW(TAG, "mpu6050_get_gyro failed: %s", esp_err_to_name(err));
            s_last_imu_err_log_ms = now_ms;
        }
        return false;
    }
    err = mpu6050_get_temp(s_mpu, &temp);
    if (err != ESP_OK) {
        const uint32_t now_ms = konki_platform_now_ms();
        if (now_ms - s_last_imu_err_log_ms >= 1000) {
            ESP_LOGW(TAG, "mpu6050_get_temp failed: %s", esp_err_to_name(err));
            s_last_imu_err_log_ms = now_ms;
        }
        return false;
    }

    out_sample->timestamp_ms = konki_platform_now_ms();
    out_sample->ax_g = acce.acce_x;
    out_sample->ay_g = acce.acce_y;
    out_sample->az_g = acce.acce_z;
    out_sample->gx_dps = gyro.gyro_x;
    out_sample->gy_dps = gyro.gyro_y;
    out_sample->gz_dps = gyro.gyro_z;
    out_sample->temp_c = temp.temp;

    return true;
}

bool konki_platform_input_poll(konki_button_event_t* out_event)
{
    if (!s_inited) {
        return false;
    }
    if (out_event == NULL) {
        return false;
    }
    if (!s_btn_inited) {
        return false;
    }

    const uint32_t now_ms = konki_platform_now_ms();
    const int level = gpio_get_level((gpio_num_t)s_btn_gpio);
    const bool raw_pressed = (level == s_btn_active_level);

    if (raw_pressed != s_btn_raw_pressed) {
        s_btn_raw_pressed = raw_pressed;
        s_btn_last_raw_change_ms = now_ms;
    }

    // Debounce to prevent flicker (BOOT strap pin can be noisy).
    const uint32_t debounce_ms = 25;
    if (s_btn_stable_pressed != s_btn_raw_pressed) {
        if ((now_ms - s_btn_last_raw_change_ms) >= debounce_ms) {
            s_btn_stable_pressed = s_btn_raw_pressed;
            if (s_btn_stable_pressed) {
                s_btn_press_start_ms = now_ms;
                s_btn_long_sent = false;
                out_event->type = KONKI_BUTTON_EVENT_PRESS;
            } else {
                out_event->type = KONKI_BUTTON_EVENT_RELEASE;
            }
            out_event->timestamp_ms = now_ms;
            return true;
        }
    }

    // Long press (one-shot while held).
    const uint32_t long_press_ms = 800;
    if (s_btn_stable_pressed && !s_btn_long_sent) {
        if (s_btn_press_start_ms != 0 && (now_ms - s_btn_press_start_ms) >= long_press_ms) {
            s_btn_long_sent = true;
            out_event->type = KONKI_BUTTON_EVENT_LONG_PRESS;
            out_event->timestamp_ms = now_ms;
            return true;
        }
    }

    return false;
}

