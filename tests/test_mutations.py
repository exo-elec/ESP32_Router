#!/usr/bin/env python3
"""Source-level mutation tests verifying every safety, BSP, protocol, and HIL gate has real test coverage."""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SRCS = [
    '00_common/dtc.c',
    '00_common/debug_monitor.c',
    '00_common/persist_store.c',
    '00_common/sync_proto.c',
    '00_common/host_frame.c',
    '00_common/zcl_exo_mfg.c',
    '10_phy/bsp_s3h2_v12.c',
    '20_datalink/efr32_uart_mux.c',
    '20_datalink/usb_host_link.c',
    '30_network/zcl_efr32.c',
    '30_network/zb_mesh_registry.c',
    '40_transport/lan_plug_proto.c',
    '40_transport/aws_iot_proto.c',
    '40_transport/ble_setup_proto.c',
    '60_presentation/ws_json_codec.c',
    '70_application/75_core/efr32_test_harness.c',
    '70_application/75_core/edge_rules.c',
    'tests/test_gateway_core.c',
]

MUTANTS = [
    ('bsp_disable_collision_check', '10_phy/bsp_s3h2_v12.c',
     'errs |= BSP_ERR_GPIO_COLLISION;', '/* mutant */'),
    ('bsp_disable_strapping_check', '10_phy/bsp_s3h2_v12.c',
     'errs |= BSP_ERR_STRAPPING_CONFLICT;', '/* mutant */'),
    ('bsp_disable_octal_psram_check', '10_phy/bsp_s3h2_v12.c',
     'errs |= BSP_ERR_OCTAL_PSRAM_PIN;', '/* mutant */'),
    ('bsp_disable_flash_size_check', '10_phy/bsp_s3h2_v12.c',
     'errs |= BSP_ERR_INVALID_FLASH_SIZE;', '/* mutant */'),
    ('bsp_disable_port_collision', '10_phy/bsp_s3h2_v12.c',
     'errs |= BSP_ERR_INVALID_BAUD;', '/* mutant */'),
    ('mux_skip_ctrl_reply_status_ok', '20_datalink/efr32_uart_mux.c',
     'if (rep.status != HOST_CTRL_STATUS_OK)', 'if (0)'),
    ('mux_disable_ping_counter', '20_datalink/efr32_uart_mux.c',
     'mux->ping_replies_ok++;', '/* mutant */'),
    ('mux_disable_timeout_tick', '20_datalink/efr32_uart_mux.c',
     'return host_frame_decoder_check_timeout(', 'return 0u; (void)host_frame_decoder_check_timeout('),
    ('zcl_disable_nan_reject', '30_network/zcl_efr32.c',
     'if ((bits & 0x7F800000UL) == 0x7F800000UL)', 'if (0)'),
    ('zcl_disable_quality_25_guard', '30_network/zcl_efr32.c',
     'if ((occ != 0u) && (qual >= ZCL_EFR32_MIN_QUALITY_PCT))', 'if (occ != 0u)'),
    ('zcl_disable_65s_stale_timeout', '30_network/zcl_efr32.c',
     'if (elapsed >= ZCL_EFR32_STALE_TIMEOUT_MS)', 'if (0)'),
    ('zcl_leak_fall_when_unoccupied', '30_network/zcl_efr32.c',
     '((occ != 0u) && ((st->raw_ias_status & ZCL_EFR32_IAS_ALARM1_FALL) != 0u))',
     '((st->raw_ias_status & ZCL_EFR32_IAS_ALARM1_FALL) != 0u)'),
    ('ws_allow_13_zones', '60_presentation/ws_json_codec.c',
     'if ((zone_count < 0) || (zone_count > (int)WS_CODEC_MAX_ZONES))', 'if (zone_count < 0)'),
    ('ws_allow_empty_room_id', '60_presentation/ws_json_codec.c',
     '(room_id[0] == \'\\0\'))', '(0))'),
    ('hil_disable_ias_latency_gate', '70_application/75_core/efr32_test_harness.c',
     '(th->ias_latency_ms <= EFR32_TEST_MAX_IAS_LATENCY_MS)', '(1)'),
    ('hil_disable_rssi_margin_gate', '70_application/75_core/efr32_test_harness.c',
     '((int32_t)th->rssi_min_dbm >= (int32_t)EFR32_TEST_MIN_RSSI_DBM)', '(1)'),
    ('dtc_disable_critical_mil', '00_common/dtc.c',
     'out->mil_on = ((out->active_count > 0u) || (out->critical_count > 0u)) ? 1u : 0u;',
     'out->mil_on = (out->active_count > 0u) ? 1u : 0u;'),
    ('dbg_skip_seqlock_odd_check', '00_common/debug_monitor.c',
     'if ((s1 & 1UL) != 0UL)', 'if (0)'),
    ('persist_disable_life_crc', '00_common/persist_store.c',
     'return (rec->crc32 == expected) ? 1u : 0u;', 'return 1u; (void)expected;'),
    ('persist_disable_dirty_power_loss', '00_common/persist_store.c',
     'if (gw_dtc_raise(st->diag.dtc_words, GW_DTC_DIRTY_POWER_LOSS,', 'if (0 && gw_dtc_raise(st->diag.dtc_words, GW_DTC_DIRTY_POWER_LOSS,'),
    ('usblink_skip_framed_activation', '20_datalink/usb_host_link.c',
     'ctx->framed_active = 1u;', '/* mutant */'),
    ('usblink_disable_exit_framed', '20_datalink/usb_host_link.c',
     'if (post == USB_LINK_POST_EXIT_FRAMED)', 'if (0)'),
    ('usblink_disable_relay_drop_oldest', '20_datalink/usb_host_link.c',
     'ctx->tx_drops_relay++;', '/* mutant */'),
    ('ws_disable_room_cmd_ack', '60_presentation/ws_json_codec.c',
     '(strncmp(cmd, "room.", 5u) == 0) ||', ''),
    ('exo_mfg_disable_crc16', '00_common/zcl_exo_mfg.c',
     'if (rx_crc != calc_crc)', 'if (0)'),
    ('zcl_leak_posture_when_unoccupied', '30_network/zcl_efr32.c',
     'if (occ != 0u) {', 'if (1) {'),
    ('zcl_leak_hrv_low_quality', '30_network/zcl_efr32.c',
     'if (qual >= ZCL_EFR32_MIN_QUALITY_PCT) {', 'if (1) {'),
    ('exo_mfg_allow_control_char_cli', '00_common/zcl_exo_mfg.c',
     'if ((ch < 0x20u) || (ch > 0x7Eu))', 'if (0)'),
    ('mesh_disable_stale_expiry', '30_network/zb_mesh_registry.c',
     'if ((uint32_t)(now_ms - d->last_seen_ms) > ZB_MESH_STALE_MS)', 'if (0)'),
    ('mesh_expire_coordinator', '30_network/zb_mesh_registry.c',
     'if (!d->used || !d->online || (d->role == ZB_ROLE_COORDINATOR))', 'if (!d->used || !d->online)'),
    ('rules_fire_when_link_stale', '70_application/75_core/edge_rules.c',
     'if ((eng == NULL) || (snap == NULL) || (snap->link_stale != 0u))', 'if ((eng == NULL) || (snap == NULL))'),
    ('rules_disable_cooldown_guard', '70_application/75_core/edge_rules.c',
     'if (r->has_fired && ((uint32_t)(now_ms - r->last_fire_ms) < cd_ms))', 'if (0)'),
    ('lan_plug_disable_ipv4_guard', '40_transport/lan_plug_proto.c',
     'if (!lan_plug_validate_ipv4(ip))', 'if (0)'),
    ('lan_plug_disable_persist_crc', '40_transport/lan_plug_proto.c',
     'if (calc != blob->crc32)', 'if (0)'),
    ('lan_plug_disable_tuya_55aa_crc', '40_transport/lan_plug_proto.c',
     'if (want_crc != calc_crc)', 'if (0)'),
    ('lan_plug_disable_tuya_6699_suffix', '40_transport/lan_plug_proto.c',
     'if (get_be32(&buf[total_len - 4u]) != TUYA_6699_SUFFIX)', 'if (0)'),
    ('lan_plug_disable_pkcs7_check', '40_transport/lan_plug_proto.c',
     'if (in[in_len - 1u - i] != pad)', 'if (0)'),
    ('aws_disable_endpoint_guard', '40_transport/aws_iot_proto.c',
     'if (!aws_iot_validate_endpoint(endpoint))', 'if (0)'),
    ('aws_allow_unprovisioned_cert', '40_transport/aws_iot_proto.c',
     'st->has_root_ca && st->has_client_cert && st->has_private_key', '1'),
    ('ble_setup_allow_unknown_proto', '40_transport/ble_setup_proto.c',
     'if (out_cmd->proto == LAN_PLUG_PROTO_NONE) return -1;', '/* mutant */'),
]


def main() -> int:
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
    killed = 0
    survivors = []

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp) / 'repo'
        for d in ('00_common', '10_phy', '20_datalink', '30_network', '40_transport', '60_presentation', '70_application', 'tests'):
            shutil.copytree(root / d, work / d)

        for name, rel, old, new in MUTANTS:
            target = work / rel
            orig = target.read_text(encoding='utf-8')
            if old not in orig:
                print('MUTATION SETUP ERROR: pattern not found for %s in %s' % (name, rel))
                return 1
            target.write_text(orig.replace(old, new, 1), encoding='utf-8')
            exe = Path(tmp) / ('mut_' + name)
            comp = subprocess.run(
                ['gcc', '-std=c89', '-pedantic-errors', '-D_ISOC99_SOURCE', '-O1', '-I', str(work)]
                + [str(work / s) for s in SRCS] + ['-o', str(exe)],
                capture_output=True, text=True,
            )
            if comp.returncode != 0:
                killed += 1
            else:
                run = subprocess.run([str(exe)], capture_output=True, text=True)
                if run.returncode != 0:
                    killed += 1
                else:
                    survivors.append(name)
            target.write_text(orig, encoding='utf-8')

    if survivors:
        print('MUTATION SURVIVORS:', survivors)
        return 1
    print('PASS: test_mutations (%d/%d mutants killed, 0 survivors)' % (killed, len(MUTANTS)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
