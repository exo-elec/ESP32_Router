/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * Drives the two on-board status LEDs (D10 Green, D11 Blue on ESP32-H2) across populated
 * inter-chip 0R bridges R18 (S3_GPIO6 -> H2_GPIO12) and R19 (S3_GPIO5 -> H2_GPIO4), and polls
 * SW4 BOOT2 (S3_GPIO0) for field commissioning without a laptop.
 */
#include "exo_board_io.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "00_common/board_pins.h"
#include "zigbee_gateway.h"

static const char *TAG = "EXO_IO";

static volatile exo_led_mode_t s_led_mode = EXO_LED_MODE_AUTO;
static volatile uint32_t       s_permit_join_until_ms = 0;
static volatile uint32_t       s_activity_until_ms = 0;
static volatile uint32_t       s_confirm_flash_until_ms = 0;

void exo_board_io_set_mode(exo_led_mode_t mode)
{
    s_led_mode = mode;
}

exo_led_mode_t exo_board_io_get_mode(void)
{
    return s_led_mode;
}

const char *exo_board_io_mode_name(exo_led_mode_t mode)
{
    switch (mode) {
    case EXO_LED_MODE_ON:    return "on";
    case EXO_LED_MODE_OFF:   return "off";
    case EXO_LED_MODE_BLINK: return "blink";
    default:                 return "auto";
    }
}

void exo_board_io_notify_permit_join(uint8_t seconds)
{
    uint32_t now_ms = exo_gw_now_ms();
    s_permit_join_until_ms = (seconds > 0u) ? (now_ms + ((uint32_t)seconds * 1000UL)) : 0UL;
}

void exo_board_io_pulse_activity(void)
{
    s_activity_until_ms = exo_gw_now_ms() + 90UL;
}

static void board_io_task(void *arg)
{
    (void)arg;
    const gpio_num_t pin_g   = (gpio_num_t)BOARD_PIN_S3_LED_GREEN_CTRL;
    const gpio_num_t pin_b   = (gpio_num_t)BOARD_PIN_S3_LED_BLUE_CTRL;
    const gpio_num_t pin_btn = (gpio_num_t)BOARD_PIN_S3_BOOT_BTN;

    gpio_config_t out_cfg = {
        .pin_bit_mask = (1ULL << pin_g) | (1ULL << pin_b),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&out_cfg);

    gpio_config_t btn_cfg = {
        .pin_bit_mask = (1ULL << pin_btn),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&btn_cfg);

    bool btn_was_down = false;
    uint32_t btn_down_ms = 0;

    while (1) {
        uint32_t now_ms = exo_gw_now_ms();
        int g_on = 0;
        int b_on = 0;

        /* Poll SW4 BOOT2 button (active-low) */
        bool btn_down = (gpio_get_level(pin_btn) == 0);
        if (btn_down && !btn_was_down) {
            btn_was_down = true;
            btn_down_ms = now_ms;
        } else if (!btn_down && btn_was_down) {
            uint32_t held_ms = now_ms - btn_down_ms;
            btn_was_down = false;
            if (held_ms >= 2500UL) {
                ESP_LOGI(TAG, "BOOT2 long press (%lu ms) -> clearing latched DTCs", (unsigned long)held_ms);
                (void)exo_gw_clear_all_dtcs();
                s_confirm_flash_until_ms = now_ms + 900UL;
            } else if (held_ms >= 60UL) {
                ESP_LOGI(TAG, "BOOT2 short press -> opening Zigbee permit-join (180 s)");
                (void)exo_gw_open_permit_join(180u);
            }
        }

        exo_led_mode_t mode = s_led_mode;
        if (mode == EXO_LED_MODE_ON) {
            g_on = 1;
            b_on = 1;
        } else if (mode == EXO_LED_MODE_OFF) {
            g_on = 0;
            b_on = 0;
        } else if (mode == EXO_LED_MODE_BLINK) {
            uint32_t phase = (now_ms / 250UL) & 1UL;
            g_on = (int)(phase == 0UL);
            b_on = (int)(phase == 1UL);
        } else if (now_ms < s_confirm_flash_until_ms) {
            int f = (int)(((now_ms / 120UL) & 1UL) == 0UL);
            g_on = f;
            b_on = f;
        } else {
            exo_gw_runtime_t *rt = exo_gw_get_runtime();
            bool rcp_ok = rt->rcp_ready;
            bool zb_ok = rt->network_formed;
            bool eth_phy = rt->eth_phy_link_up;
            bool ip_up = (rt->eth_link_up || rt->wifi_link_up);
            bool fall = false;
            bool occ = false;
            bool mil = false;

            if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(10)) == pdTRUE) {
                zcl_efr32_snapshot_t snap;
                gw_dtc_status_t dstat;
                zcl_efr32_snapshot(&rt->zcl, &snap);
                gw_dtc_get_status(rt->persist.diag.dtc_words, &dstat);
                fall = (snap.fall_alert != 0u);
                occ = (snap.occupied != 0u);
                mil = (dstat.critical_count > 0u);
                xSemaphoreGive(rt->lock);
            }

            /* D10 Green LED: Zigbee 3.0 Coordinator & EFR32 status */
            if (fall) {
                g_on = (int)(((now_ms / 100UL) & 1UL) == 0UL);
            } else if (s_permit_join_until_ms > now_ms) {
                g_on = (int)(((now_ms / 125UL) & 1UL) == 0UL);
            } else if (!rcp_ok || !zb_ok) {
                g_on = (int)(((now_ms / 250UL) & 1UL) == 0UL);
            } else if (occ) {
                /* Occupied live EFR32: crisp double-pulse every 1200 ms */
                uint32_t m = now_ms % 1200UL;
                g_on = (int)((m < 120UL) || (m >= 240UL && m < 360UL));
            } else {
                /* Healthy Zigbee coordinator idle: unmistakable 1 Hz heartbeat blink */
                g_on = (int)((now_ms % 1000UL) < 200UL);
            }

            /* D11 Blue LED: W5500 LAN / Wi-Fi backbone & critical MIL status */
            if (fall || mil) {
                b_on = (int)(((now_ms / 100UL) & 1UL) == 1UL);
            } else if (ip_up) {
                /* Solid ON with crisp 90 ms wink-off on live WebSocket/ZCL traffic */
                b_on = (int)(now_ms >= s_activity_until_ms);
            } else if (eth_phy) {
                /* RJ45 physical link UP, awaiting DHCP IPv4: 2 Hz blink */
                b_on = (int)(((now_ms / 250UL) & 1UL) == 0UL);
            } else {
                /* Waiting for RJ45 cable or Wi-Fi: calm 0.5 Hz pulse */
                b_on = (int)((now_ms % 2000UL) < 150UL);
            }
        }

        gpio_set_level(pin_g, g_on);
        gpio_set_level(pin_b, b_on);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

esp_err_t exo_board_io_start(void)
{
    BaseType_t ok = xTaskCreate(board_io_task, "exo_board_io", 3072, NULL, 3, NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "Board IO active: S3_GPIO%u->H2 D10 Green, S3_GPIO%u->H2 D11 Blue, SW4 BOOT2=GPIO%u",
             (unsigned)BOARD_PIN_S3_LED_GREEN_CTRL,
             (unsigned)BOARD_PIN_S3_LED_BLUE_CTRL,
             (unsigned)BOARD_PIN_S3_BOOT_BTN);
    return ESP_OK;
}
