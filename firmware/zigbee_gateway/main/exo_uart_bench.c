/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * J4 UART0 (GPIO43 TX / GPIO44 RX @ 460800 8N1) EFR32 HIL bridge + USB2 esp_console CLI.
 */
#include "exo_uart_bench.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_console.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "10_phy/bsp_s3h2_v12.h"
#include "zigbee_gateway.h"

static const char *TAG = "EXO_BENCH";

#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
static void efr32_uart_rx_task(void *arg)
{
    (void)arg;
    uint8_t rx_chunk[128];
    efr32_uart_mux_rx_t rx_out;

    while (1) {
        int n = uart_read_bytes(BSP_EFR32_UART_PORT, rx_chunk, sizeof(rx_chunk), pdMS_TO_TICKS(50));
        uint32_t now_ms = exo_gw_now_ms();
        exo_gw_runtime_t *rt = exo_gw_get_runtime();
        bool vitals_updated = false;

        if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (n > 0) {
                for (int i = 0; i < n; i++) {
                    uint8_t evt = efr32_uart_mux_feed_byte(&rt->uart_mux, rx_chunk[i], now_ms, &rx_out);
                    if ((evt & EFR32_MUX_EVT_SYNC_FRAME) != 0u) {
                        if (rx_out.sync_frame.msg_type == EFR32_SYNC_MSG_VITALS) {
                            efr32_vitals_payload_t v;
                            if (efr32_sync_unpack_vitals(&rx_out.sync_frame, &v) == 0) {
                                (void)zcl_efr32_on_sync_vitals(&rt->zcl, &v, now_ms);
                                vitals_updated = true;
                            }
                        }
                    }
                }
            }
            (void)efr32_uart_mux_tick(&rt->uart_mux, now_ms);
            xSemaphoreGive(rt->lock);
        }

        if (vitals_updated) {
            exo_gw_publish_current_vitals();
        }
    }
}
#endif

esp_err_t exo_uart_bench_send_ping(void)
{
#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
    static const uint8_t k_echo[4] = {'E', 'X', 'O', '1'};
    uint8_t wire[64];
    size_t wire_len = 0;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    int rc = -1;

    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        rc = efr32_uart_mux_build_ping(&rt->uart_mux, k_echo, sizeof(k_echo), wire, sizeof(wire), &wire_len);
        xSemaphoreGive(rt->lock);
    }
    if ((rc != 0) || (wire_len == 0)) {
        return ESP_FAIL;
    }
    uart_write_bytes(BSP_EFR32_UART_PORT, (const char *)wire, wire_len);
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t exo_uart_bench_send_get_version(void)
{
#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
    uint8_t wire[64];
    size_t wire_len = 0;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    int rc = -1;

    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        rc = efr32_uart_mux_build_get_version(&rt->uart_mux, wire, sizeof(wire), &wire_len);
        xSemaphoreGive(rt->lock);
    }
    if ((rc != 0) || (wire_len == 0)) {
        return ESP_FAIL;
    }
    uart_write_bytes(BSP_EFR32_UART_PORT, (const char *)wire, wire_len);
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static int cmd_status(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        printf("fw=%s hw=%s zb_formed=%d pan=0x%04x ch=%u zcl_ok=%lu ep_mask=0x%02x uart_hf=%lu uart_sync=%lu\n",
               ESP32_ROUTER_FW_VER_STR, ESP32_ROUTER_HW_REV_STR,
               rt->network_formed ? 1 : 0, (unsigned)rt->pan_id, (unsigned)rt->channel,
               (unsigned long)rt->zcl.reports_ok, (unsigned)rt->zcl.ep_seen_mask,
               (unsigned long)rt->uart_mux.hf_frames_ok, (unsigned long)rt->uart_mux.sync_frames_ok);
        xSemaphoreGive(rt->lock);
    }
    return 0;
}

static int cmd_permit_join(int argc, char **argv)
{
    uint8_t sec = 180;
    if (argc >= 2) {
        int parsed = atoi(argv[1]);
        if ((parsed > 0) && (parsed <= 254)) {
            sec = (uint8_t)parsed;
        }
    }
    esp_err_t err = exo_gw_open_permit_join(sec);
    printf("permit-join %us -> %s\n", (unsigned)sec, esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_test_start(int argc, char **argv)
{
    uint8_t mode = EFR32_TEST_MODE_RF_ONLY;
    if ((argc >= 2) && (strcmp(argv[1], "hil") == 0)) {
        mode = EFR32_TEST_MODE_FULL_HIL;
    }
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        zcl_efr32_init(&rt->zcl);
        efr32_uart_mux_init(&rt->uart_mux);
        ws_codec_init(&rt->ws_codec);
        efr32_test_harness_start(&rt->test_harness, mode, 0u, exo_gw_now_ms());
        xSemaphoreGive(rt->lock);
    }
    printf("test-start mode=%s OK\n", mode == EFR32_TEST_MODE_FULL_HIL ? "hil" : "rf");
    return 0;
}

static int cmd_test_report(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[768];
    size_t len = 0;
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        len = efr32_test_harness_format_json(&rt->test_harness, &rt->zcl, &rt->uart_mux, &rt->ws_codec,
                                             buf, sizeof(buf));
        xSemaphoreGive(rt->lock);
    }
    if (len > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_efr_ping(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_uart_bench_send_ping();
    printf("efr-ping -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_efr_version(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_uart_bench_send_get_version();
    printf("efr-version -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_wifi(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: wifi <ssid> [password]\n");
        return 1;
    }
    const char *pass = (argc >= 3) ? argv[2] : "";
    esp_err_t err = exo_gw_wifi_connect(argv[1], pass);
    printf("wifi connect '%s' -> %s\n", argv[1], esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_net_status(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_netif_t *netif = NULL;
    while ((netif = esp_netif_next_unsafe(netif)) != NULL) {
        esp_netif_ip_info_t ip;
        const char *desc = esp_netif_get_desc(netif);
        if (esp_netif_get_ip_info(netif, &ip) == ESP_OK) {
            printf("netif=%s ip=" IPSTR " mask=" IPSTR " gw=" IPSTR "\n",
                   desc ? desc : "?", IP2STR(&ip.ip), IP2STR(&ip.netmask), IP2STR(&ip.gw));
        }
    }
    return 0;
}

static int cmd_version_info(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[768];
    if (exo_gw_format_info_json(buf, sizeof(buf)) > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_diag(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[1536];
    if (exo_gw_format_diag_json(buf, sizeof(buf)) > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_dtc_clear(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_gw_clear_all_dtcs();
    printf("dtc-clear -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_dbg(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    char buf[1024];
    if (exo_gw_format_debug_json(buf, sizeof(buf)) > 0) {
        printf("%s\n", buf);
        return 0;
    }
    return 1;
}

static int cmd_prof(int argc, char **argv)
{
    if ((argc >= 2) && (strcmp(argv[1], "reset") == 0)) {
        gw_prof_reset();
        printf("prof reset -> ESP_OK\n");
        return 0;
    }
    printf("PROF,L");
    for (uint16_t i = 0; i < GW_PROF_SLOTS; i++) {
        printf(",%s=%lu", gw_prof_slot_name(i), (unsigned long)g_gw_prof_last_us[i]);
    }
    printf("\nPROF,M");
    for (uint16_t i = 0; i < GW_PROF_SLOTS; i++) {
        printf(",%s=%lu", gw_prof_slot_name(i), (unsigned long)g_gw_prof_max_us[i]);
    }
    printf("\n");
    return 0;
}

static int cmd_ftime(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage: ftime <unix_utc_seconds>\n");
        return 1;
    }
    uint32_t utc_s = (uint32_t)strtoul(argv[1], NULL, 10);
    esp_err_t err = exo_gw_sync_utc(utc_s);
    printf("ftime %lu -> %s\n", (unsigned long)utc_s, esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_persist_save(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    esp_err_t err = exo_gw_save_persist();
    printf("persist-save -> %s\n", esp_err_to_name(err));
    return (err == ESP_OK) ? 0 : 1;
}

static int cmd_reboot(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("reboot -> clean shutdown\n");
    fflush(stdout);
    exo_gw_clean_reboot();
    return 0;
}

static void register_console_commands(void)
{
    const esp_console_cmd_t cmds[] = {
        { .command = "status",       .help = "Show gateway & EFR32 status",           .func = &cmd_status },
        { .command = "version",      .help = "Print version, build, HW & lifecycle JSON", .func = &cmd_version_info },
        { .command = "info",         .help = "Alias for version",                     .func = &cmd_version_info },
        { .command = "diag",         .help = "Print persistent DTC fault table JSON", .func = &cmd_diag },
        { .command = "dtc",          .help = "Alias for diag",                        .func = &cmd_diag },
        { .command = "dtc-clear",    .help = "Clear all latched DTCs and persist",    .func = &cmd_dtc_clear },
        { .command = "dbg",          .help = "Print coherent debug monitor JSON",     .func = &cmd_dbg },
        { .command = "prof",         .help = "Print stage profiler (prof reset)",     .func = &cmd_prof },
        { .command = "ftime",        .help = "Sync UTC clock: ftime <unix_utc_s>",    .func = &cmd_ftime },
        { .command = "persist-save", .help = "Checkpoint all A/B NVS records",        .func = &cmd_persist_save },
        { .command = "reboot",       .help = "Mark clean shutdown & reboot ESP32-S3", .func = &cmd_reboot },
        { .command = "net-status",   .help = "Show Ethernet/Wi-Fi IPv4 addresses",    .func = &cmd_net_status },
        { .command = "wifi",         .help = "Connect Wi-Fi STA: wifi <ssid> [pass]", .func = &cmd_wifi },
        { .command = "permit-join",  .help = "Open Zigbee join window [seconds]",     .func = &cmd_permit_join },
        { .command = "test-start",   .help = "Start EFR32 bench test [rf|hil]",       .func = &cmd_test_start },
        { .command = "test-report",  .help = "Print 7-gate EFR32 test JSON verdict",  .func = &cmd_test_report },
        { .command = "efr-ping",     .help = "Send host_frame PING over J4 UART0",    .func = &cmd_efr_ping },
        { .command = "efr-version",  .help = "Send host_frame GET_VERSION on UART0",  .func = &cmd_efr_version },
    };
    for (size_t i = 0; i < (sizeof(cmds) / sizeof(cmds[0])); i++) {
        ESP_ERROR_CHECK(esp_console_cmd_register(&cmds[i]));
    }
}

esp_err_t exo_uart_bench_start(void)
{
#if CONFIG_EXO_EFR32_BENCH_UART_ENABLE
    const uart_config_t ucfg = {
        .baud_rate = BSP_EFR32_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(BSP_EFR32_UART_PORT, 2048, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(BSP_EFR32_UART_PORT, &ucfg));
    ESP_ERROR_CHECK(uart_set_pin(BSP_EFR32_UART_PORT,
                                 BOARD_PIN_S3_EFR32_UART_TX,
                                 BOARD_PIN_S3_EFR32_UART_RX,
                                 UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    xTaskCreate(efr32_uart_rx_task, "efr32_uart_rx", 4096, NULL, 4, NULL);
    ESP_LOGI(TAG, "J4 EFR32 HIL UART0 active (TX=GPIO%u RX=GPIO%u @ %lu)",
             (unsigned)BOARD_PIN_S3_EFR32_UART_TX,
             (unsigned)BOARD_PIN_S3_EFR32_UART_RX,
             (unsigned long)BSP_EFR32_UART_BAUD);
#endif

    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.prompt = "exo-gw> ";
    repl_cfg.task_stack_size = 6144;
    esp_console_dev_usb_serial_jtag_config_t usb_cfg = ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    if (esp_console_new_repl_usb_serial_jtag(&usb_cfg, &repl_cfg, &repl) == ESP_OK) {
        register_console_commands();
        ESP_ERROR_CHECK(esp_console_start_repl(repl));
    }
    return ESP_OK;
}
