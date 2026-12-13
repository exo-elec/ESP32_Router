/*
 * SPDX-FileCopyrightText: 2026 EXO-ELEC contributors
 * SPDX-License-Identifier: MIT
 *
 * ESP32-S3 Cloud-Free LAN Wi-Fi Smart Plug execution & discovery worker.
 * Runs in a dedicated FreeRTOS task so dead/unreachable Wi-Fi plugs never block
 * Zigbee 3.0 Spinel, USB2 host_frame, or WebSocket vitals streaming.
 */
#include "lan_plug_client.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_rom_md5.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mdns.h"
#include "mbedtls/aes.h"
#include "mbedtls/base64.h"
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#include "nvs.h"

#include "zigbee_gateway.h"

static const char *TAG = "LAN_PLUG";
static const char *NVS_NS = "gw_plugs";
static const char *NVS_KEY = "lan_plugs";

#define LAN_TCP_TIMEOUT_MS   1500
#define LAN_SCAN_WINDOW_MS   1500
#define LAN_JOB_QUEUE_DEPTH  12

typedef enum {
    LAN_JOB_CMD  = 1,
    LAN_JOB_SCAN = 2,
} lan_job_type_t;

typedef struct {
    lan_job_type_t type;
    uint8_t        slot_id;
    uint8_t        action;
} lan_job_t;

static SemaphoreHandle_t  s_lock = NULL;
static QueueHandle_t      s_job_q = NULL;
static lan_plug_registry_t s_reg;
static uint32_t           s_tuya_seq = 1u;

/* ========================= Helpers ========================= */

static void md5_compute(const uint8_t *in, size_t len, uint8_t out16[16])
{
    md5_context_t ctx;
    esp_rom_md5_init(&ctx);
    esp_rom_md5_update(&ctx, in, (uint32_t)len);
    esp_rom_md5_final(out16, &ctx);
}

static int hmac_sha256(const uint8_t *key, size_t key_len,
                       const uint8_t *msg, size_t msg_len,
                       uint8_t out32[32])
{
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (info == NULL) {
        return -1;
    }
    return mbedtls_md_hmac(info, key, key_len, msg, msg_len, out32);
}

static int aes128_ecb_crypt(const uint8_t key16[16], int mode,
                            const uint8_t *in, uint8_t *out, size_t len)
{
    if ((len == 0u) || ((len % 16u) != 0u)) {
        return -1;
    }
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    int rc = (mode == MBEDTLS_AES_ENCRYPT)
                 ? mbedtls_aes_setkey_enc(&aes, key16, 128)
                 : mbedtls_aes_setkey_dec(&aes, key16, 128);
    if (rc == 0) {
        for (size_t off = 0u; off < len; off += 16u) {
            rc = mbedtls_aes_crypt_ecb(&aes, mode, in + off, out + off);
            if (rc != 0) {
                break;
            }
        }
    }
    mbedtls_aes_free(&aes);
    return rc;
}

static uint32_t get_unix_time_s(void)
{
    exo_gw_runtime_t *rt = exo_gw_get_runtime();
    uint32_t utc_s = 0u;
    if ((rt != NULL) && (rt->lock != NULL) && (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(20)) == pdTRUE)) {
        utc_s = rt->persist.life.last_utc_s;
        xSemaphoreGive(rt->lock);
    }
    if (utc_s < 1700000000UL) {
        utc_s = 1700000000UL + (exo_gw_now_ms() / 1000u);
    }
    return utc_s;
}

static int tcp_connect_timeout(const char *ip, uint16_t port, int timeout_ms)
{
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) {
        return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (fd < 0) {
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc != 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = {
            .tv_sec = timeout_ms / 1000,
            .tv_usec = (timeout_ms % 1000) * 1000,
        };
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        int so_err = 0;
        socklen_t slen = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) < 0 || so_err != 0) {
            close(fd);
            return -1;
        }
    }

    (void)fcntl(fd, F_SETFL, flags);
    struct timeval io_tv = {
        .tv_sec = timeout_ms / 1000,
        .tv_usec = (timeout_ms % 1000) * 1000,
    };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &io_tv, sizeof(io_tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &io_tv, sizeof(io_tv));
    return fd;
}

static int tcp_send_all(int fd, const uint8_t *buf, size_t len)
{
    size_t sent = 0u;
    while (sent < len) {
        int n = send(fd, buf + sent, len - sent, 0);
        if (n <= 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

/* ========================= NVS Persistence ========================= */

static void save_plugs_nvs_locked(void)
{
    lan_plug_persist_blob_t blob;
    lan_plug_export_persist(&s_reg, &blob);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_blob(h, NVS_KEY, &blob, sizeof(blob)) == ESP_OK) {
            (void)nvs_commit(h);
        }
        nvs_close(h);
    }
}

static void load_plugs_nvs_locked(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    lan_plug_persist_blob_t blob;
    size_t len = sizeof(blob);
    if ((nvs_get_blob(h, NVS_KEY, &blob, &len) == ESP_OK) && (len == sizeof(blob))) {
        if (lan_plug_import_persist(&s_reg, &blob) == 0) {
            ESP_LOGI(TAG, "Restored %u LAN Wi-Fi smart plug(s) from NVS", (unsigned)blob.count);
        }
    }
    nvs_close(h);
}

/* ========================= HTTP Protocols (Tasmota/OBK, Shelly, eWeLink) ========================= */

static int exec_http_exchange(const char *ip, uint16_t port,
                              const char *req, size_t req_len,
                              char *resp_buf, size_t resp_cap)
{
    int fd = tcp_connect_timeout(ip, port, LAN_TCP_TIMEOUT_MS);
    if (fd < 0) {
        return -10;
    }
    if (tcp_send_all(fd, (const uint8_t *)req, req_len) != 0) {
        close(fd);
        return -11;
    }
    size_t total = 0u;
    while ((total + 1u) < resp_cap) {
        int n = recv(fd, resp_buf + total, resp_cap - 1u - total, 0);
        if (n <= 0) {
            break;
        }
        total += (size_t)n;
        if (strstr(resp_buf, "\r\n\r\n") != NULL && total > 32u) {
            break;
        }
    }
    close(fd);
    resp_buf[total] = '\0';
    if (total < 12u || (strstr(resp_buf, " 200 ") == NULL && strstr(resp_buf, " 200\r") == NULL)) {
        return -12;
    }
    return 0;
}

static int exec_tasmota_cmd(const lan_plug_entry_t *plug, uint8_t action, uint8_t *out_pwr)
{
    char req[384];
    char resp[512];
    size_t len = lan_plug_build_tasmota_http(plug, action, req, sizeof(req));
    if (len == 0u) {
        return -2;
    }
    int rc = exec_http_exchange(plug->ip, plug->port, req, len, resp, sizeof(resp));
    if (rc != 0) {
        return rc;
    }
    if (strstr(resp, "\"ON\"") != NULL) {
        *out_pwr = LAN_PLUG_PWR_ON;
    } else if (strstr(resp, "\"OFF\"") != NULL) {
        *out_pwr = LAN_PLUG_PWR_OFF;
    } else {
        *out_pwr = (action == LAN_PLUG_ACT_ON) ? LAN_PLUG_PWR_ON :
                   (action == LAN_PLUG_ACT_OFF) ? LAN_PLUG_PWR_OFF : LAN_PLUG_PWR_UNKNOWN;
    }
    return 0;
}

static int exec_shelly_cmd(const lan_plug_entry_t *plug, uint8_t action, uint8_t *out_pwr)
{
    char req[320];
    char resp[512];
    size_t len = lan_plug_build_shelly_http(plug, action, req, sizeof(req));
    if (len == 0u) {
        return -2;
    }
    int rc = exec_http_exchange(plug->ip, plug->port, req, len, resp, sizeof(resp));
    if (rc != 0) {
        return rc;
    }
    *out_pwr = (action == LAN_PLUG_ACT_ON) ? LAN_PLUG_PWR_ON :
               (action == LAN_PLUG_ACT_OFF) ? LAN_PLUG_PWR_OFF :
               (plug->power_state == LAN_PLUG_PWR_ON ? LAN_PLUG_PWR_OFF : LAN_PLUG_PWR_ON);
    return 0;
}

static int exec_ewelink_cmd(const lan_plug_entry_t *plug, uint8_t action, uint8_t *out_pwr)
{
    char req[640];
    char resp[512];
    uint8_t want_on = (action == LAN_PLUG_ACT_ON) ? 1u :
                      (action == LAN_PLUG_ACT_OFF) ? 0u :
                      (plug->power_state == LAN_PLUG_PWR_ON ? 0u : 1u);
    size_t req_len = 0u;

    if (plug->local_key[0] == '\0') {
        /* Sonoff / eWeLink DIY Mode (cleartext JSON on :8081) */
        req_len = lan_plug_build_ewelink_http(plug, action, NULL, NULL, req, sizeof(req));
    } else {
        /* Stock eWeLink LAN v2: MD5(devicekey) + AES-128-CBC + Base64(iv, ciphertext) */
        uint8_t key16[16];
        uint8_t iv16[16];
        uint8_t iv_work[16];
        uint8_t pt_buf[64];
        uint8_t ct_buf[64];
        char plain[32];
        char iv_b64[32];
        char ct_b64[128];
        size_t iv_b64_len = 0u;
        size_t ct_b64_len = 0u;

        md5_compute((const uint8_t *)plug->local_key, strlen(plug->local_key), key16);
        esp_fill_random(iv16, sizeof(iv16));
        memcpy(iv_work, iv16, sizeof(iv_work));

        int plen = snprintf(plain, sizeof(plain), "{\"switch\":\"%s\"}", want_on ? "on" : "off");
        size_t padded = lan_plug_pkcs7_pad((const uint8_t *)plain, (size_t)plen, pt_buf, sizeof(pt_buf));
        if (padded == 0u) {
            return -3;
        }
        mbedtls_aes_context aes;
        mbedtls_aes_init(&aes);
        int rc = mbedtls_aes_setkey_enc(&aes, key16, 128);
        if (rc == 0) {
            rc = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, padded, iv_work, pt_buf, ct_buf);
        }
        mbedtls_aes_free(&aes);
        if (rc != 0) {
            return -4;
        }
        if (mbedtls_base64_encode((unsigned char *)iv_b64, sizeof(iv_b64), &iv_b64_len, iv16, 16u) != 0 ||
            mbedtls_base64_encode((unsigned char *)ct_b64, sizeof(ct_b64), &ct_b64_len, ct_buf, padded) != 0) {
            return -5;
        }
        iv_b64[iv_b64_len] = '\0';
        ct_b64[ct_b64_len] = '\0';
        req_len = lan_plug_build_ewelink_http(plug, action, iv_b64, ct_b64, req, sizeof(req));
    }

    if (req_len == 0u) {
        return -2;
    }
    int rc = exec_http_exchange(plug->ip, plug->port, req, req_len, resp, sizeof(resp));
    if (rc != 0) {
        return rc;
    }
    if (strstr(resp, "\"error\":0") == NULL && strstr(resp, "\"error\": 0") == NULL) {
        return -13;
    }
    *out_pwr = want_on ? LAN_PLUG_PWR_ON : LAN_PLUG_PWR_OFF;
    return 0;
}

/* ========================= Tuya Local LAN (v3.3 / v3.4 / v3.5 TCP :6668) ========================= */

static int tuya_send_55aa_v34(int fd, uint32_t seq, uint32_t cmd,
                              const uint8_t key16[16],
                              const uint8_t *pt, size_t pt_len)
{
    uint8_t padded[256];
    uint8_t ct[256];
    uint8_t frame[320];
    uint8_t hmac[32];

    size_t plen = lan_plug_pkcs7_pad(pt, pt_len, padded, sizeof(padded));
    if (plen == 0u) {
        return -20;
    }
    if (aes128_ecb_crypt(key16, MBEDTLS_AES_ENCRYPT, padded, ct, plen) != 0) {
        return -21;
    }
    /* Compute HMAC over header(16) + encrypted payload */
    memset(hmac, 0, sizeof(hmac));
    size_t flen = lan_plug_tuya_build_55aa_frame(seq, cmd, ct, plen, hmac, frame, sizeof(frame));
    if (flen == 0u) {
        return -22;
    }
    if (hmac_sha256(key16, 16u, frame, 16u + plen, hmac) != 0) {
        return -23;
    }
    memcpy(&frame[16u + plen], hmac, 32u);
    return tcp_send_all(fd, frame, flen);
}

static int tuya_send_6699_v35(int fd, uint32_t seq, uint32_t cmd,
                              const uint8_t key16[16],
                              const uint8_t *pt, size_t pt_len)
{
    uint8_t hdr[18];
    uint8_t iv12[12];
    uint8_t ct[256];
    uint8_t tag16[16];
    uint8_t frame[320];
    if (pt_len > sizeof(ct)) {
        return -30;
    }
    esp_fill_random(iv12, sizeof(iv12));
    (void)lan_plug_tuya_build_6699_header(seq, cmd, pt_len, hdr);

    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    int rc = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key16, 128);
    if (rc == 0) {
        rc = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, pt_len,
                                       iv12, 12u, &hdr[4], 14u, pt, ct, 16u, tag16);
    }
    mbedtls_gcm_free(&gcm);
    if (rc != 0) {
        return -31;
    }
    size_t flen = lan_plug_tuya_build_6699_frame(seq, cmd, iv12, ct, pt_len, tag16, frame, sizeof(frame));
    if (flen == 0u) {
        return -32;
    }
    return tcp_send_all(fd, frame, flen);
}

static int exec_tuya_cmd(const lan_plug_entry_t *plug, uint8_t action, uint8_t *out_pwr)
{
    if (strlen(plug->local_key) < 16u) {
        return -15; /* Missing 16-byte Tuya localKey */
    }
    uint8_t lkey[16];
    memcpy(lkey, plug->local_key, 16u);

    uint8_t want_on = (action == LAN_PLUG_ACT_ON) ? 1u :
                      (action == LAN_PLUG_ACT_OFF) ? 0u :
                      (plug->power_state == LAN_PLUG_PWR_ON ? 0u : 1u);

    char dp_json[192];
    size_t dp_len = lan_plug_tuya_build_dp_json(plug, want_on, get_unix_time_s(), dp_json, sizeof(dp_json));
    if (dp_len == 0u) {
        return -16;
    }

    int fd = tcp_connect_timeout(plug->ip, plug->port, LAN_TCP_TIMEOUT_MS);
    if (fd < 0) {
        return -10;
    }

    uint8_t rx_buf[384];
    int rc = -19;

    if (plug->proto_ver == TUYA_VER_33) {
        /* ---- Tuya v3.3: 55AA + "3.3\0..0" (15B) + AES-128-ECB(localKey) + CRC-32 ---- */
        uint8_t padded[224];
        uint8_t payload[240];
        uint8_t frame[300];
        size_t plen = lan_plug_pkcs7_pad((const uint8_t *)dp_json, dp_len, padded, sizeof(padded));
        if (plen > 0u) {
            memset(payload, 0, 15u);
            memcpy(payload, "3.3", 3u);
            if (aes128_ecb_crypt(lkey, MBEDTLS_AES_ENCRYPT, padded, payload + 15u, plen) == 0) {
                size_t flen = lan_plug_tuya_build_55aa_frame(s_tuya_seq++, TUYA_CMD_CONTROL,
                                                             payload, 15u + plen, NULL, frame, sizeof(frame));
                if ((flen > 0u) && (tcp_send_all(fd, frame, flen) == 0)) {
                    int n = recv(fd, rx_buf, sizeof(rx_buf), 0);
                    tuya_55aa_parsed_t parsed;
                    if ((n > 0) && (lan_plug_tuya_parse_55aa_frame(rx_buf, (size_t)n, 0u, &parsed) == 0) &&
                        (parsed.retcode == 0u)) {
                        rc = 0;
                    } else {
                        rc = -25;
                    }
                }
            }
        }
    } else if (plug->proto_ver == TUYA_VER_34) {
        /* ---- Tuya v3.4: 3-way session key negotiation + 55AA HMAC-SHA256 ---- */
        uint8_t local_nonce[16];
        uint8_t remote_nonce[16];
        uint8_t sess_key[16];
        uint8_t xored[16];
        uint8_t dec[128];
        uint8_t check_hmac[32];
        uint8_t r_hmac[32];

        esp_fill_random(local_nonce, 16u);
        if (tuya_send_55aa_v34(fd, s_tuya_seq++, TUYA_CMD_SESS_KEY_NEG_START, lkey, local_nonce, 16u) == 0) {
            int n = recv(fd, rx_buf, sizeof(rx_buf), 0);
            tuya_55aa_parsed_t rsp;
            if ((n > 0) && (lan_plug_tuya_parse_55aa_frame(rx_buf, (size_t)n, 1u, &rsp) == 0) &&
                (rsp.cmd == TUYA_CMD_SESS_KEY_NEG_RESP) && (rsp.payload_len >= 48u) &&
                (rsp.payload_len <= sizeof(dec)) &&
                (aes128_ecb_crypt(lkey, MBEDTLS_AES_DECRYPT, rsp.payload, dec, rsp.payload_len) == 0)) {
                size_t unp = lan_plug_pkcs7_unpad(dec, rsp.payload_len);
                if (unp >= 48u) {
                    memcpy(remote_nonce, dec, 16u);
                    if ((hmac_sha256(lkey, 16u, local_nonce, 16u, check_hmac) == 0) &&
                        (memcmp(check_hmac, dec + 16u, 32u) == 0) &&
                        (hmac_sha256(lkey, 16u, remote_nonce, 16u, r_hmac) == 0) &&
                        (tuya_send_55aa_v34(fd, s_tuya_seq++, TUYA_CMD_SESS_KEY_NEG_FINISH, lkey, r_hmac, 32u) == 0)) {
                        for (size_t i = 0u; i < 16u; i++) {
                            xored[i] = (uint8_t)(local_nonce[i] ^ remote_nonce[i]);
                        }
                        if (aes128_ecb_crypt(lkey, MBEDTLS_AES_ENCRYPT, xored, sess_key, 16u) == 0) {
                            uint8_t ctrl_pt[224];
                            memset(ctrl_pt, 0, 15u);
                            memcpy(ctrl_pt, "3.4", 3u);
                            memcpy(ctrl_pt + 15u, dp_json, dp_len);
                            if (tuya_send_55aa_v34(fd, s_tuya_seq++, TUYA_CMD_CONTROL_NEW,
                                                   sess_key, ctrl_pt, 15u + dp_len) == 0) {
                                int n2 = recv(fd, rx_buf, sizeof(rx_buf), 0);
                                tuya_55aa_parsed_t rsp2;
                                if ((n2 > 0) &&
                                    (lan_plug_tuya_parse_55aa_frame(rx_buf, (size_t)n2, 1u, &rsp2) == 0) &&
                                    (rsp2.retcode == 0u)) {
                                    rc = 0;
                                } else {
                                    rc = -27;
                                }
                            }
                        }
                    }
                }
            } else {
                rc = -26;
            }
        }
    } else {
        /* ---- Tuya v3.5: 3-way session key negotiation + 6699 AES-128-GCM ---- */
        uint8_t local_nonce[16];
        uint8_t remote_nonce[16];
        uint8_t sess_key[16];
        uint8_t xored[16];
        uint8_t dec[128];
        uint8_t check_hmac[32];
        uint8_t r_hmac[32];
        uint8_t dummy_tag[16];

        esp_fill_random(local_nonce, 16u);
        if (tuya_send_6699_v35(fd, s_tuya_seq++, TUYA_CMD_SESS_KEY_NEG_START, lkey, local_nonce, 16u) == 0) {
            int n = recv(fd, rx_buf, sizeof(rx_buf), 0);
            tuya_6699_parsed_t rsp;
            if ((n > 0) && (lan_plug_tuya_parse_6699_frame(rx_buf, (size_t)n, &rsp) == 0) &&
                (rsp.cmd == TUYA_CMD_SESS_KEY_NEG_RESP) && (rsp.ct_len >= 52u) &&
                (rsp.ct_len <= sizeof(dec))) {
                mbedtls_gcm_context gcm;
                mbedtls_gcm_init(&gcm);
                int grc = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, lkey, 128);
                if (grc == 0) {
                    grc = mbedtls_gcm_auth_decrypt(&gcm, rsp.ct_len, rsp.iv12, 12u,
                                                   rsp.aad, rsp.aad_len, rsp.tag16, 16u, rsp.ct, dec);
                }
                mbedtls_gcm_free(&gcm);
                /* v3.5 reply payload starts with 4-byte retcode before 16B remote_nonce + 32B HMAC */
                if ((grc == 0) && (dec[0] == 0u && dec[1] == 0u && dec[2] == 0u && dec[3] == 0u)) {
                    memcpy(remote_nonce, dec + 4u, 16u);
                    if ((hmac_sha256(lkey, 16u, local_nonce, 16u, check_hmac) == 0) &&
                        (memcmp(check_hmac, dec + 20u, 32u) == 0) &&
                        (hmac_sha256(lkey, 16u, remote_nonce, 16u, r_hmac) == 0) &&
                        (tuya_send_6699_v35(fd, s_tuya_seq++, TUYA_CMD_SESS_KEY_NEG_FINISH, lkey, r_hmac, 32u) == 0)) {
                        for (size_t i = 0u; i < 16u; i++) {
                            xored[i] = (uint8_t)(local_nonce[i] ^ remote_nonce[i]);
                        }
                        mbedtls_gcm_init(&gcm);
                        grc = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, lkey, 128);
                        if (grc == 0) {
                            grc = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, 16u,
                                                            local_nonce, 12u, NULL, 0u,
                                                            xored, sess_key, 16u, dummy_tag);
                        }
                        mbedtls_gcm_free(&gcm);
                        if (grc == 0) {
                            uint8_t ctrl_pt[224];
                            memset(ctrl_pt, 0, 15u);
                            memcpy(ctrl_pt, "3.5", 3u);
                            memcpy(ctrl_pt + 15u, dp_json, dp_len);
                            if (tuya_send_6699_v35(fd, s_tuya_seq++, TUYA_CMD_CONTROL_NEW,
                                                   sess_key, ctrl_pt, 15u + dp_len) == 0) {
                                int n2 = recv(fd, rx_buf, sizeof(rx_buf), 0);
                                tuya_6699_parsed_t rsp2;
                                if ((n2 > 0) && (lan_plug_tuya_parse_6699_frame(rx_buf, (size_t)n2, &rsp2) == 0)) {
                                    rc = 0;
                                } else {
                                    rc = -36;
                                }
                            }
                        }
                    }
                }
            } else {
                rc = -35;
            }
        }
    }

    close(fd);
    if (rc == 0) {
        *out_pwr = want_on ? LAN_PLUG_PWR_ON : LAN_PLUG_PWR_OFF;
    }
    return rc;
}

/* ========================= Active LAN Discovery (Tuya UDP 6666/6667 + mDNS) ========================= */

static void extract_json_str(const char *json, const char *key, char *out, size_t cap)
{
    char needle[32];
    out[0] = '\0';
    snprintf(needle, sizeof(needle), "\"%s\":\"", key);
    const char *p = strstr(json, needle);
    if (p == NULL) {
        return;
    }
    p += strlen(needle);
    size_t i = 0u;
    while (p[i] != '\0' && p[i] != '"' && (i + 1u) < cap) {
        out[i] = p[i];
        i++;
    }
    out[i] = '\0';
}

static void parse_tuya_udp_packet(const uint8_t *buf, size_t len, const char *src_ip, uint32_t now_ms)
{
    static const char *TUYA_UDP_KEY_STR = "yGAdlopoPVldABfn";
    uint8_t udp_key[16];
    char json[320];
    size_t jlen = 0u;
    tuya_55aa_parsed_t p55;
    tuya_6699_parsed_t p66;

    md5_compute((const uint8_t *)TUYA_UDP_KEY_STR, strlen(TUYA_UDP_KEY_STR), udp_key);

    if (lan_plug_tuya_parse_55aa_frame(buf, len, 0u, &p55) == 0 && p55.payload_len > 0u) {
        /* 6666 plaintext or 6667 AES-128-ECB */
        const uint8_t *raw = (p55.payload_len > 0u && p55.payload[0] == '{') ? p55.payload : NULL;
        if (raw != NULL) {
            jlen = (p55.payload_len >= sizeof(json)) ? (sizeof(json) - 1u) : p55.payload_len;
            memcpy(json, raw, jlen);
            json[jlen] = '\0';
        } else if ((p55.payload_len % 16u == 0u) && (p55.payload_len < sizeof(json))) {
            uint8_t dec[320];
            if (aes128_ecb_crypt(udp_key, MBEDTLS_AES_DECRYPT, p55.payload, dec, p55.payload_len) == 0) {
                jlen = lan_plug_pkcs7_unpad(dec, p55.payload_len);
                if (jlen > 0u && jlen < sizeof(json)) {
                    memcpy(json, dec, jlen);
                    json[jlen] = '\0';
                }
            }
        }
    } else if (lan_plug_tuya_parse_6699_frame(buf, len, &p66) == 0 && p66.ct_len > 0u && p66.ct_len < sizeof(json)) {
        uint8_t dec[320];
        mbedtls_gcm_context gcm;
        mbedtls_gcm_init(&gcm);
        int grc = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, udp_key, 128);
        if (grc == 0) {
            grc = mbedtls_gcm_auth_decrypt(&gcm, p66.ct_len, p66.iv12, 12u,
                                           p66.aad, p66.aad_len, p66.tag16, 16u, p66.ct, dec);
        }
        mbedtls_gcm_free(&gcm);
        if (grc == 0 && p66.ct_len > 4u) {
            jlen = p66.ct_len - 4u;
            memcpy(json, dec + 4u, jlen);
            json[jlen] = '\0';
        }
    }

    if (jlen == 0u || strchr(json, '{') == NULL) {
        return;
    }
    char ip_str[LAN_PLUG_IP_MAX];
    char gw_id[LAN_PLUG_DEVID_MAX];
    char ver_str[8];
    extract_json_str(json, "ip", ip_str, sizeof(ip_str));
    extract_json_str(json, "gwId", gw_id, sizeof(gw_id));
    extract_json_str(json, "version", ver_str, sizeof(ver_str));
    if (ip_str[0] == '\0' && src_ip != NULL) {
        strncpy(ip_str, src_ip, sizeof(ip_str) - 1u);
        ip_str[sizeof(ip_str) - 1u] = '\0';
    }
    uint8_t ver = (strcmp(ver_str, "3.3") == 0) ? TUYA_VER_33 :
                  (strcmp(ver_str, "3.5") == 0) ? TUYA_VER_35 : TUYA_VER_34;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        (void)lan_plug_upsert_discovered(&s_reg, LAN_PLUG_PROTO_TUYA, ip_str, 6668u, ver,
                                         gw_id, "Tuya-UDP", now_ms);
        xSemaphoreGive(s_lock);
    }
}

static void scan_mdns_service(const char *svc, uint8_t proto, uint16_t def_port, uint32_t now_ms)
{
    mdns_result_t *results = NULL;
    if (mdns_query_ptr(svc, "_tcp", 700, 8, &results) != ESP_OK || results == NULL) {
        return;
    }
    for (mdns_result_t *r = results; r != NULL; r = r->next) {
        char ip_str[LAN_PLUG_IP_MAX] = {0};
        for (mdns_ip_addr_t *a = r->addr; a != NULL; a = a->next) {
            if (a->addr.type == ESP_IPADDR_TYPE_V4) {
                snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&a->addr.u_addr.ip4));
                break;
            }
        }
        if (ip_str[0] == '\0') {
            continue;
        }
        const char *dev_id = (r->instance_name != NULL) ? r->instance_name : "";
        for (size_t t = 0u; t < r->txt_count; t++) {
            if (r->txt[t].key != NULL && strcmp(r->txt[t].key, "id") == 0 && r->txt[t].value != NULL) {
                dev_id = r->txt[t].value;
                break;
            }
        }
        uint16_t port = (r->port > 0u) ? r->port : def_port;
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            (void)lan_plug_upsert_discovered(&s_reg, proto, ip_str, port, 0u,
                                             dev_id, r->hostname ? r->hostname : svc, now_ms);
            xSemaphoreGive(s_lock);
        }
    }
    mdns_query_results_free(results);
}

static void run_lan_discovery(void)
{
    uint32_t now_ms = exo_gw_now_ms();
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        lan_plug_begin_scan(&s_reg, now_ms);
        xSemaphoreGive(s_lock);
    }

    /* 1. mDNS browse for eWeLink (_ewelink._tcp) and Shelly (_shelly._tcp) */
    scan_mdns_service("_ewelink", LAN_PLUG_PROTO_EWELINK, 8081u, exo_gw_now_ms());
    scan_mdns_service("_shelly",  LAN_PLUG_PROTO_SHELLY,  80u,   exo_gw_now_ms());

    /* 2. Passive sniff on Tuya UDP 6666 & 6667 broadcasts for LAN_SCAN_WINDOW_MS */
    int fd66 = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int fd67 = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int reuse = 1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_ANY);

    if (fd66 >= 0) {
        (void)setsockopt(fd66, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        sa.sin_port = htons(6666);
        if (bind(fd66, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
            close(fd66);
            fd66 = -1;
        }
    }
    if (fd67 >= 0) {
        (void)setsockopt(fd67, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        sa.sin_port = htons(6667);
        if (bind(fd67, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
            close(fd67);
            fd67 = -1;
        }
    }

    int64_t end_us = esp_timer_get_time() + ((int64_t)LAN_SCAN_WINDOW_MS * 1000LL);
    while ((fd66 >= 0 || fd67 >= 0) && (esp_timer_get_time() < end_us)) {
        fd_set rfds;
        FD_ZERO(&rfds);
        int maxfd = -1;
        if (fd66 >= 0) { FD_SET(fd66, &rfds); if (fd66 > maxfd) maxfd = fd66; }
        if (fd67 >= 0) { FD_SET(fd67, &rfds); if (fd67 > maxfd) maxfd = fd67; }
        struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
        if (select(maxfd + 1, &rfds, NULL, NULL, &tv) > 0) {
            uint8_t pkt[384];
            struct sockaddr_in from;
            socklen_t flen = sizeof(from);
            int fds[2] = { fd66, fd67 };
            for (int k = 0; k < 2; k++) {
                if (fds[k] >= 0 && FD_ISSET(fds[k], &rfds)) {
                    int n = recvfrom(fds[k], pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &flen);
                    if (n > 20) {
                        char ip_str[20];
                        inet_ntoa_r(from.sin_addr, ip_str, sizeof(ip_str));
                        parse_tuya_udp_packet(pkt, (size_t)n, ip_str, exo_gw_now_ms());
                    }
                }
            }
        }
    }
    if (fd66 >= 0) close(fd66);
    if (fd67 >= 0) close(fd67);
    ESP_LOGI(TAG, "LAN smart-plug scan complete (UDP 6666/6667 + mDNS _ewelink/_shelly)");
}

/* ========================= Worker Task & Public API ========================= */

static void lan_plug_worker_task(void *arg)
{
    (void)arg;
    lan_job_t job;
    while (1) {
        if (xQueueReceive(s_job_q, &job, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (job.type == LAN_JOB_SCAN) {
            run_lan_discovery();
            continue;
        }
        lan_plug_entry_t copy;
        bool valid = false;
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            const lan_plug_entry_t *e = lan_plug_get(&s_reg, job.slot_id);
            if (e != NULL) {
                copy = *e;
                valid = true;
            }
            xSemaphoreGive(s_lock);
        }
        if (!valid) {
            continue;
        }
        int64_t t0 = esp_timer_get_time();
        uint8_t new_pwr = LAN_PLUG_PWR_UNKNOWN;
        int rc = -1;
        switch (copy.proto) {
        case LAN_PLUG_PROTO_TASMOTA: rc = exec_tasmota_cmd(&copy, job.action, &new_pwr); break;
        case LAN_PLUG_PROTO_SHELLY:  rc = exec_shelly_cmd(&copy, job.action, &new_pwr);  break;
        case LAN_PLUG_PROTO_EWELINK: rc = exec_ewelink_cmd(&copy, job.action, &new_pwr); break;
        case LAN_PLUG_PROTO_TUYA:    rc = exec_tuya_cmd(&copy, job.action, &new_pwr);    break;
        default: rc = -1; break;
        }
        int64_t dt_ms = (esp_timer_get_time() - t0) / 1000LL;
        if (dt_ms < 0) dt_ms = 0;
        if (dt_ms > 65535) dt_ms = 65535;
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            lan_plug_record_result(&s_reg, job.slot_id, (rc == 0) ? 1u : 0u,
                                   new_pwr, (uint16_t)dt_ms, (int16_t)rc, exo_gw_now_ms());
            xSemaphoreGive(s_lock);
        }
        ESP_LOGI(TAG, "LAN plug #%u (%s %s:%u) act=%u -> rc=%d (%ld ms)",
                 (unsigned)copy.id, lan_plug_proto_name(copy.proto),
                 copy.ip, (unsigned)copy.port, (unsigned)job.action, rc, (long)dt_ms);
    }
}

esp_err_t lan_plug_client_start(void)
{
    if (s_lock != NULL) {
        return ESP_OK;
    }
    lan_plug_registry_init(&s_reg);
    s_lock = xSemaphoreCreateMutex();
    s_job_q = xQueueCreate(LAN_JOB_QUEUE_DEPTH, sizeof(lan_job_t));
    if (s_lock == NULL || s_job_q == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        load_plugs_nvs_locked();
        xSemaphoreGive(s_lock);
    }
    xTaskCreate(lan_plug_worker_task, "lan_plug_wrk", 8192, NULL, 3, NULL);
    ESP_LOGI(TAG, "LAN Wi-Fi Smart Plug engine ready (Tuya v3.3-3.5 / eWeLink :8081 / OpenBeken / Shelly)");
    return ESP_OK;
}

size_t gw_lan_plugs_format_json(char *out, size_t cap)
{
    size_t n = 0u;
    if (s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        n = lan_plug_format_json(&s_reg, exo_gw_now_ms(), out, cap);
        xSemaphoreGive(s_lock);
    }
    return n;
}

uint8_t gw_lan_plug_add(uint8_t proto, const char *ip, uint16_t port, uint8_t endpoint,
                        uint8_t proto_ver, const char *name, const char *dev_id, const char *local_key)
{
    uint8_t id = 0u;
    if (s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        id = lan_plug_add(&s_reg, proto, ip, port, endpoint, proto_ver, name, dev_id, local_key);
        if (id > 0u) {
            save_plugs_nvs_locked();
        }
        xSemaphoreGive(s_lock);
    }
    return id;
}

esp_err_t gw_lan_plug_delete(uint8_t slot_id)
{
    int rc = -1;
    if (s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        rc = lan_plug_delete(&s_reg, slot_id);
        if (rc == 0) {
            save_plugs_nvs_locked();
        }
        xSemaphoreGive(s_lock);
    }
    return (rc == 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t gw_lan_plug_cmd(uint8_t slot_id, uint8_t action)
{
    if (s_lock == NULL || s_job_q == NULL || action > LAN_PLUG_ACT_TOGGLE) {
        return ESP_ERR_INVALID_ARG;
    }
    bool exists = false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        exists = (lan_plug_get(&s_reg, slot_id) != NULL);
        xSemaphoreGive(s_lock);
    }
    if (!exists) {
        return ESP_ERR_NOT_FOUND;
    }
    lan_job_t job = { .type = LAN_JOB_CMD, .slot_id = slot_id, .action = action };
    return (xQueueSend(s_job_q, &job, pdMS_TO_TICKS(50)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t gw_lan_plug_scan(void)
{
    if (s_job_q == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    lan_job_t job = { .type = LAN_JOB_SCAN, .slot_id = 0u, .action = 0u };
    return (xQueueSend(s_job_q, &job, pdMS_TO_TICKS(50)) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

void gw_lan_plugs_get_masks(uint8_t *out_exist_mask, uint8_t *out_power_mask)
{
    uint8_t exist = 0u;
    uint8_t pwr = 0u;
    if (s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        for (size_t i = 0u; i < LAN_PLUG_MAX; i++) {
            if (s_reg.plugs[i].used) {
                exist |= (uint8_t)(1u << i);
                if (s_reg.plugs[i].power_state == LAN_PLUG_PWR_ON) {
                    pwr |= (uint8_t)(1u << i);
                }
            }
        }
        xSemaphoreGive(s_lock);
    }
    if (out_exist_mask != NULL) *out_exist_mask = exist;
    if (out_power_mask != NULL) *out_power_mask = pwr;
}
