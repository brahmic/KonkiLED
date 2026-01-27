/*
 * SPDX-FileCopyrightText: 2010-2022 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdio.h>
#include <inttypes.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_system.h"

#include "ws2812.h"

void app_main(void)
{
    printf("Hello world!\n");
    printf("ЕБАЛАЙХТУНГ!!\n");
    printf("EBALAIHTUNG!!\n");

    /* Print chip information */
    esp_chip_info_t chip_info;
    uint32_t flash_size;
    esp_chip_info(&chip_info);
    printf("This is %s chip with %d CPU core(s), %s%s%s%s, ",
           CONFIG_IDF_TARGET,
           chip_info.cores,
           (chip_info.features & CHIP_FEATURE_WIFI_BGN) ? "WiFi/" : "",
           (chip_info.features & CHIP_FEATURE_BT) ? "BT" : "",
           (chip_info.features & CHIP_FEATURE_BLE) ? "BLE" : "",
           (chip_info.features & CHIP_FEATURE_IEEE802154) ? ", 802.15.4 (Zigbee/Thread)" : "");

    unsigned major_rev = chip_info.revision / 100;
    unsigned minor_rev = chip_info.revision % 100;
    printf("silicon revision v%d.%d, ", major_rev, minor_rev);
    if(esp_flash_get_size(NULL, &flash_size) != ESP_OK) {
        printf("Get flash size failed");
        return;
    }

    printf("%" PRIu32 "MB %s flash\n", flash_size / (uint32_t)(1024 * 1024),
           (chip_info.features & CHIP_FEATURE_EMB_FLASH) ? "embedded" : "external");

    printf("Minimum free heap size: %" PRIu32 " bytes\n", esp_get_minimum_free_heap_size());

    // Настраивается здесь (до первого вызова ws2812_*), либо можно править значения по умолчанию в ws2812.c
    // ws2812_config.gpio_num = 9;
    // ws2812_config.led_count = 60;
    // ws2812_config.active_leds = 10;
    // ws2812_config.brightness_pct = 30;
    // ws2812_config.run_time_ms = 15000;

    printf("WS2812: rainbow wave on first %" PRIu32 " LEDs for %" PRIu32 "ms (GPIO%d), then OFF\n",
           ws2812_config.active_leds, ws2812_config.run_time_ms, ws2812_config.gpio_num);
    ws2812_rainbow_wave_10_for_15s_then_off();

    while (1) {
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }
}
