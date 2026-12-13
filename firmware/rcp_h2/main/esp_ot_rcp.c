/*
 * SPDX-FileCopyrightText: 2021-2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: CC0-1.0
 *
 * Rebased from ESP-IDF v5.5.5 examples/openthread/ot_rcp/main/esp_ot_rcp.c for
 * EXO-ELEC ESP32_Router (dev/S3H2, Hardware V1.2):
 *   - Runs unified 802.15.4 Spinel RCP (serves both Zigbee 3.0 Gateway & Thread BR)
 *   - Drives the two on-board status LEDs wired to ESP32-H2 (D10 Green GPIO22, D11 Blue GPIO25,
 *     active-low) by mirroring ESP32-S3 control pins across populated 0R bridges R18/R19:
 *       S3_GPIO6 -> R18 -> H2_GPIO12 -> D10 Green LED (Zigbee / EFR32 status)
 *       S3_GPIO5 -> R19 -> H2_GPIO4  -> D11 Blue LED  (LAN W5500 / Wi-Fi / DTC status)
 */
#include <stdio.h>
#include <unistd.h>

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_openthread.h"
#include "esp_ot_config.h"
#include "esp_vfs_eventfd.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "00_common/board_pins.h"

#if !SOC_IEEE802154_SUPPORTED
#error "RCP is only supported for the SoCs which have IEEE 802.15.4 module"
#endif

static void exo_h2_led_set(gpio_num_t pin, int on)
{
    /* Schematic Rev 1.2: D10 (Green) & D11 (Blue) are active-low to VCC_3V3 via 1k R10/R12. */
    gpio_set_level(pin, on ? 0 : 1);
}

static void exo_h2_led_mirror_task(void *arg)
{
    (void)arg;
    const gpio_num_t led_g = (gpio_num_t)BOARD_PIN_H2_LED_GREEN;
    const gpio_num_t led_b = (gpio_num_t)BOARD_PIN_H2_LED_BLUE;
    const gpio_num_t in_g  = (gpio_num_t)BOARD_PIN_H2_LED_GREEN_IN;
    const gpio_num_t in_b  = (gpio_num_t)BOARD_PIN_H2_LED_BLUE_IN;

    gpio_config_t out_cfg = {
        .pin_bit_mask = (1ULL << led_g) | (1ULL << led_b),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&out_cfg);

    gpio_config_t in_cfg = {
        .pin_bit_mask = (1ULL << in_g) | (1ULL << in_b),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&in_cfg);

    /* Power-on self-test: 2 crisp blinks on both D10 Green & D11 Blue so H2 boot is visible */
    for (int i = 0; i < 2; i++) {
        exo_h2_led_set(led_g, 1);
        exo_h2_led_set(led_b, 1);
        vTaskDelay(pdMS_TO_TICKS(100));
        exo_h2_led_set(led_g, 0);
        exo_h2_led_set(led_b, 0);
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    /* Continuously mirror S3_GPIO6 -> D10 Green & S3_GPIO5 -> D11 Blue (zero Spinel overhead). */
    while (1) {
        exo_h2_led_set(led_g, gpio_get_level(in_g));
        exo_h2_led_set(led_b, gpio_get_level(in_b));
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

void app_main(void)
{
    esp_vfs_eventfd_config_t eventfd_config = {
        .max_fds = 2,
    };

    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_vfs_eventfd_register(&eventfd_config));

    /* Priority 2 stays strictly below the OpenThread 802.15.4 radio task (zero RF latency impact). */
    xTaskCreate(exo_h2_led_mirror_task, "exo_h2_led", 2048, NULL, 2, NULL);

    static esp_openthread_config_t config = {
        .netif_config = {0},
        .platform_config = {
            .radio_config = ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG(),
            .host_config = ESP_OPENTHREAD_DEFAULT_HOST_CONFIG(),
            .port_config = ESP_OPENTHREAD_DEFAULT_PORT_CONFIG(),
        },
    };

    ESP_ERROR_CHECK(esp_openthread_start(&config));
}
