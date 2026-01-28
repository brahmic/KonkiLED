idf_component_register(
    SRCS
        "konki_platform.c"
    INCLUDE_DIRS
        "include"
    PRIV_REQUIRES
        driver
        freertos
        esp_timer
        log
        espressif__led_strip
        espressif__mpu6050
)

