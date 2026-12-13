#!/usr/bin/env python3
"""Mandatory pre-commit & CI gate for ESP32_Router (dev/S3H2, Hardware V1.2)."""
import json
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


def verify_flutter_json_contract(raw_json: str) -> None:
    """Validate emitted WebSocket JSON against EFR32_Flutter VitalsReading.fromJson() contract."""
    obj = json.loads(raw_json)
    required = {
        'occupied': bool,
        'signal_quality': (int, float),
        'vital_state': str,
        'state_confidence': int,
        'ddisp_um': (int, float),
        'branch': str,
        'timestamp_ms': int,
        'awake_member': str,
        'fall_alert': bool,
        'bed_exit': bool,
        'fan_3d_vetoed': bool,
        'radar_trouble': bool,
        'link_stale': bool,
        'lqi': int,
        'rssi_dbm': int,
        'posture': str,
        'active_zone_type': int,
        'resp_pause_flag': bool,
        'radar_sleeping': bool,
        'radome_blocked': bool,
        'co_sleep_guarded': bool,
        'co_sleep_separated': bool,
        'co_sleepers': list,
    }
    for key, typ in required.items():
        if key not in obj or not isinstance(obj[key], typ):
            raise AssertionError('Missing/bad key %s in WS JSON: %r' % (key, obj))
    if obj['vital_state'] not in ('UNKNOWN', 'AWAKE', 'RESTLESS', 'LIGHT', 'DEEP', 'REM'):
        raise AssertionError('Invalid vital_state: %r' % obj['vital_state'])
    if obj['awake_member'] not in ('None', 'Away', 'Resting', 'Quiet', 'Active', 'Exercise'):
        raise AssertionError('Invalid awake_member: %r' % obj['awake_member'])


def main() -> int:
    root = Path(__file__).resolve().parents[1]

    for script in ('check_pinmux.py', 'check_layers.py', 'check_c89.py', 'check_configs.py'):
        subprocess.run([sys.executable, str(root / 'tools' / script), str(root)], check=True)

    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'test_gateway_core'
        cmd = [
            'gcc', '-std=c89', '-pedantic-errors', '-D_ISOC99_SOURCE',
            '-Wall', '-Wextra', '-Werror', '-Wdeclaration-after-statement', '-O2',
            '-I', str(root),
        ] + [str(root / s) for s in SRCS] + ['-o', str(exe)]
        subprocess.run(cmd, check=True)
        subprocess.run([str(exe)], check=True)

        sync_golden = root / 'tests' / 'golden' / 'sync_proto_golden.json'
        hf_golden = root / 'tests' / 'golden' / 'host_frame_golden.json'
        exo_golden = root / 'tests' / 'golden' / 'zcl_exo_mfg_golden.json'
        subprocess.run([str(exe), '--verify-sync-golden', str(sync_golden)], check=True)
        subprocess.run([str(exe), '--verify-host-frame-golden', str(hf_golden)], check=True)
        subprocess.run([str(exe), '--verify-zcl-exo-mfg-golden', str(exo_golden)], check=True)

        ws_json = subprocess.check_output([str(exe), '--dump-vitals-json'], text=True).strip()
        verify_flutter_json_contract(ws_json)
        print('PASS: EFR32_Flutter VitalsReading.fromJson() WebSocket JSON contract verified')

        rep_json = subprocess.check_output([str(exe), '--dump-test-report'], text=True).strip()
        rep = json.loads(rep_json)
        assert rep['overall_pass'] is True and rep['hw'] == 'V1.2', rep
        print('PASS: EFR32 7-gate HIL test report JSON schema verified')

    subprocess.run([sys.executable, str(root / 'tests' / 'test_mutations.py'), str(root)], check=True)
    print('ALL ESP32_Router CHECKS PASSED')
    return 0


if __name__ == '__main__':
    sys.exit(main())
