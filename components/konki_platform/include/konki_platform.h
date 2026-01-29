/*
 * KonkiLED platform contract (C-ABI).
 *
 * `core` (C++) depends on this header, but must not depend on ESP-IDF.
 * `platform` (C) implements these functions using ESP-IDF/drivers.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    KONKI_LED_COLOR_ORDER_RGB = 0,
    KONKI_LED_COLOR_ORDER_GRB = 1,
} konki_led_color_order_t;

typedef enum {
    KONKI_BUTTON_SOURCE_NONE = 0,
    KONKI_BUTTON_SOURCE_BOOT = 1,
    KONKI_BUTTON_SOURCE_EXTERNAL = 2,
} konki_button_source_t;

typedef enum {
    KONKI_BUTTON_ACTIVE_LOW = 0,
    KONKI_BUTTON_ACTIVE_HIGH = 1,
} konki_button_active_level_t;

typedef enum {
    KONKI_MPU_ACCE_FS_2G = 0,
    KONKI_MPU_ACCE_FS_4G = 1,
    KONKI_MPU_ACCE_FS_8G = 2,
    KONKI_MPU_ACCE_FS_16G = 3,
} konki_mpu_acce_fs_t;

typedef enum {
    KONKI_MPU_GYRO_FS_250DPS = 0,
    KONKI_MPU_GYRO_FS_500DPS = 1,
    KONKI_MPU_GYRO_FS_1000DPS = 2,
    KONKI_MPU_GYRO_FS_2000DPS = 3,
} konki_mpu_gyro_fs_t;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} konki_rgb8_t;

typedef struct {
    uint32_t timestamp_ms;
    float ax_g;
    float ay_g;
    float az_g;
    float gx_dps;
    float gy_dps;
    float gz_dps;
    float temp_c;
} konki_imu_sample_t;

typedef enum {
    KONKI_BUTTON_EVENT_PRESS = 0,
    KONKI_BUTTON_EVENT_RELEASE = 1,
    KONKI_BUTTON_EVENT_LONG_PRESS = 2,
} konki_button_event_type_t;

typedef struct {
    konki_button_event_type_t type;
    uint32_t timestamp_ms;
} konki_button_event_t;

typedef struct {
    // LED
    int led_data_gpio;
    uint32_t led_count_physical;
    konki_led_color_order_t led_color_order;

    // I2C / MPU6050
    int i2c_port; // usually 0
    int i2c_sda_gpio;
    int i2c_scl_gpio;
    uint32_t i2c_freq_hz; // 100000 or 400000
    uint8_t mpu_i2c_addr; // 0 (auto) or 0x68/0x69 (AD0=GND/VCC)
    konki_mpu_acce_fs_t mpu_acce_fs;
    konki_mpu_gyro_fs_t mpu_gyro_fs;
    int mpu_int_gpio; // -1 if not used

    // Input (button)
    konki_button_source_t button_source;
    int button_gpio; // for external button; -1 otherwise
    konki_button_active_level_t button_active_level;
} konki_board_config_t;

typedef struct {
    uint32_t led_count_physical;
    bool has_imu;
    bool has_button;
} konki_platform_caps_t;

typedef enum {
    KONKI_PLATFORM_OK = 0,
    KONKI_PLATFORM_ERR_INVALID_ARG = 1,
    KONKI_PLATFORM_ERR_NOT_INITIALIZED = 2,
    KONKI_PLATFORM_ERR_NOT_SUPPORTED = 3,
    KONKI_PLATFORM_ERR_INTERNAL = 4,
} konki_platform_status_t;

// Lifecycle
konki_platform_status_t konki_platform_init(const konki_board_config_t* cfg);
konki_platform_caps_t konki_platform_get_caps(void);

// Time
uint32_t konki_platform_now_ms(void);

// LED output
konki_platform_status_t konki_platform_led_write_frame(const konki_rgb8_t* frame_rgb, uint32_t led_count);

// IMU input
bool konki_platform_imu_read_sample(konki_imu_sample_t* out_sample);

// Input (button)
bool konki_platform_input_poll(konki_button_event_t* out_event);

#ifdef __cplusplus
} // extern "C"
#endif

