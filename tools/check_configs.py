#!/usr/bin/env python3
"""Validate ESP-IDF partition budgets (4 MB V1.2 / 8 MB V1.3), CMake lists, version & EFR32 parity."""
import hashlib
import re
import sys
from pathlib import Path


def parse_size(token: str) -> int:
    s = token.strip()
    if s.lower().startswith('0x'):
        return int(s, 16)
    if s.lower().endswith('m'):
        return int(s[:-1]) * 1024 * 1024
    if s.lower().endswith('k'):
        return int(s[:-1]) * 1024
    return int(s)


def check_partition_csv(path: Path, max_bytes: int, required_names: set) -> list:
    errors = []
    if not path.is_file():
        return ['Missing partition table: %s' % path]
    total = 0x9000  # Bootloader + partition table reserve (36 KiB)
    seen = set()
    for line in path.read_text(encoding='utf-8').splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        parts = [p.strip() for p in line.split(',')]
        if len(parts) < 5:
            errors.append('%s: malformed row %r' % (path.name, line))
            continue
        name, _, _, _, size_s = parts[:5]
        sz = parse_size(size_s)
        total += sz
        seen.add(name)
    missing = required_names - seen
    if missing:
        errors.append('%s: missing required partitions %s' % (path, sorted(missing)))
    if total > max_bytes:
        errors.append('%s: total %d B exceeds flash limit %d B' % (path, total, max_bytes))
    return errors


def sha256(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def main() -> int:
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
    errors = []

    # 1. Validate all 4 MB (V1.2 default) and 8 MB (V1.3 optional) partition tables
    errors += check_partition_csv(
        root / 'firmware' / 'zigbee_gateway' / 'partitions.csv',
        4 * 1024 * 1024,
        {'nvs', 'otadata', 'phy_init', 'factory', 'zb_fct', 'rcp_fw'},
    )
    errors += check_partition_csv(
        root / 'firmware' / 'zigbee_gateway' / 'partitions_8mb.csv',
        8 * 1024 * 1024,
        {'nvs', 'otadata', 'phy_init', 'ota_0', 'ota_1', 'zb_fct', 'rcp_fw'},
    )
    errors += check_partition_csv(
        root / 'firmware' / 'thread_br' / 'partitions.csv',
        4 * 1024 * 1024,
        {'nvs', 'phy_init', 'factory', 'web_storage', 'rcp_fw'},
    )
    errors += check_partition_csv(
        root / 'firmware' / 'thread_br' / 'partitions_8mb.csv',
        8 * 1024 * 1024,
        {'nvs', 'otadata', 'phy_init', 'ota_0', 'ota_1', 'web_storage', 'rcp_fw'},
    )

    # 2. Verify V1.2 4 MB default flash size & unified ot_rcp vendor hook
    for proj in ('zigbee_gateway', 'thread_br'):
        cfg = (root / 'firmware' / proj / 'sdkconfig.defaults').read_text(encoding='utf-8')
        if 'CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y' not in cfg:
            errors.append('firmware/%s/sdkconfig.defaults must default to 4MB for V1.2 hardware' % proj)
        if 'CONFIG_EXAMPLE_CONNECT_ETHERNET=y' not in cfg or 'CONFIG_EXAMPLE_USE_W5500=y' not in cfg:
            errors.append('firmware/%s/sdkconfig.defaults must enable W5500 Sub-Ethernet by default' % proj)
        if 'CONFIG_AUTO_UPDATE_RCP=y' not in cfg:
            errors.append('firmware/%s/sdkconfig.defaults must enable CONFIG_AUTO_UPDATE_RCP=y' % proj)

    rcp_cfg = (root / 'firmware' / 'rcp_h2' / 'sdkconfig.defaults.esp32h2').read_text(encoding='utf-8')
    if 'CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y' not in rcp_cfg:
        errors.append('firmware/rcp_h2/sdkconfig.defaults.esp32h2 must set CONFIG_OPENTHREAD_NCP_VENDOR_HOOK=y')

    # 3. Verify every OSI .c source is registered in zigbee_gateway/main/CMakeLists.txt
    zb_cmake = (root / 'firmware' / 'zigbee_gateway' / 'main' / 'CMakeLists.txt').read_text(encoding='utf-8')
    for layer in ('00_common', '10_phy', '20_datalink', '30_network', '40_transport', '60_presentation', '70_application'):
        for cf in sorted((root / layer).rglob('*.c')):
            rel = cf.relative_to(root).as_posix()
            if rel not in zb_cmake:
                errors.append('firmware/zigbee_gateway/main/CMakeLists.txt missing OSI source %s' % rel)

    # 4. Version parity between 00_common/fw_version.h and CHANGELOG.md
    fw_h = (root / '00_common' / 'fw_version.h').read_text(encoding='utf-8')
    m = re.search(r'#define\s+ESP32_ROUTER_FW_VER_STR\s+"([^"]+)"', fw_h)
    changelog = (root / 'CHANGELOG.md').read_text(encoding='utf-8')
    if not m or ('## [%s]' % m.group(1)) not in changelog:
        errors.append('Version mismatch between 00_common/fw_version.h and CHANGELOG.md')

    # 5. Cross-repo byte-identical check against sibling EFR32_Zigbee when checked out alongside
    sibling = root.parent / 'EFR32_Zigbee'
    sibling_checked = 0
    if sibling.is_dir():
        pairs = [
            ('00_common/sync_proto.h', '00_common/sync_proto.h'),
            ('00_common/sync_proto.c', '00_common/sync_proto.c'),
            ('00_common/host_frame.h', '00_common/host_frame.h'),
            ('00_common/host_frame.c', '00_common/host_frame.c'),
            ('00_common/zcl_exo_mfg.h', '00_common/zcl_exo_mfg.h'),
            ('00_common/zcl_exo_mfg.c', '00_common/zcl_exo_mfg.c'),
            ('tests/golden/sync_proto_golden.json', 'tests/golden/sync_proto_golden.json'),
            ('tests/golden/host_frame_golden.json', 'tests/golden/host_frame_golden.json'),
            ('tests/golden/zcl_exo_mfg_golden.json', 'tests/golden/zcl_exo_mfg_golden.json'),
        ]
        for local_rel, peer_rel in pairs:
            lp = root / local_rel
            pp = sibling / peer_rel
            if pp.is_file():
                if sha256(lp) != sha256(pp):
                    errors.append('Byte drift vs sibling EFR32_Zigbee: %s != %s' % (local_rel, peer_rel))
                sibling_checked += 1

    # 6. Cross-repo MAJOR.MINOR (x.y) version parity with sibling ESP32_HOST (patch z independent)
    host_repo = root.parent / 'ESP32_HOST'
    host_xy_ok = ''
    if host_repo.is_dir() and m:
        fw_xy = '.'.join(m.group(1).split('.')[:2])
        host_ver_file = host_repo / 'esp32_host' / 'version.py'
        if not host_ver_file.is_file():
            host_ver_file = host_repo / 'esp32_host' / '__init__.py'
        if host_ver_file.is_file():
            hm = re.search(r'(?:VERSION|__version__)\s*=\s*"([^"]+)"', host_ver_file.read_text(encoding='utf-8'))
            if hm:
                host_xy = '.'.join(hm.group(1).split('.')[:2])
                if fw_xy != host_xy:
                    errors.append('MAJOR.MINOR drift vs ESP32_HOST: fw=%s (x.y=%s) != host=%s (x.y=%s)' %
                                  (m.group(1), fw_xy, hm.group(1), host_xy))
                else:
                    host_xy_ok = ', ESP32_HOST x.y=%s matched' % host_xy

    if errors:
        for e in errors:
            print('CONFIG ERROR:', e)
        return 1

    print('PASS: check_configs (4 partition maps, V1.2 4MB/W5500 defaults, CMake OSI srcs, version%s%s)' %
          (', %d/9 EFR32_Zigbee byte-identical files' % sibling_checked if sibling_checked else '', host_xy_ok))
    return 0


if __name__ == '__main__':
    sys.exit(main())
