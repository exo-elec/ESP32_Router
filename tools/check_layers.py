#!/usr/bin/env python3
"""Enforce strict upward-only OSI layer includes across 00_common..70_application (C2000/EFR32 discipline)."""
import re
import sys
from pathlib import Path

LAYER_ORDER = {
    '00_common': 0,
    '10_phy': 10,
    '20_datalink': 20,
    '30_network': 30,
    '40_transport': 40,
    '60_presentation': 60,
    '70_application': 70,
}

FORBIDDEN_SDK_PREFIXES = (
    'esp_',
    'ezbee/',
    'freertos/',
    'driver/',
    'openthread/',
    'sdkconfig.h',
    'nvs_',
)

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)


def scan_layer_files(root: Path) -> list:
    files = []
    for layer in LAYER_ORDER:
        d = root / layer
        if d.is_dir():
            for p in sorted(d.rglob('*')):
                if p.is_file() and p.suffix in ('.c', '.h'):
                    files.append(p)
    return files


def layer_of(rel_posix: str):
    head = rel_posix.split('/', 1)[0]
    return LAYER_ORDER.get(head)


def main() -> int:
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
    files = scan_layer_files(root)
    errors = []
    inc_count = 0

    for path in files:
        rel = path.relative_to(root).as_posix()
        src_layer = layer_of(rel)
        text = path.read_text(encoding='utf-8')
        for m in INCLUDE_RE.finditer(text):
            inc = m.group(1)
            inc_count += 1
            for bad in FORBIDDEN_SDK_PREFIXES:
                if inc.startswith(bad):
                    errors.append('%s includes vendor SDK header "%s" (keep OSI core portable!)' % (rel, inc))
            dst_layer = layer_of(inc)
            if dst_layer is not None and dst_layer > src_layer:
                errors.append('%s (layer %d) includes upward layer "%s" (layer %d)' % (rel, src_layer, inc, dst_layer))

    if errors:
        for e in errors:
            print('LAYER ERROR:', e)
        return 1
    print('PASS: check_layers (%d OSI files, %d includes strictly upward-only & SDK-free)' % (len(files), inc_count))
    return 0


if __name__ == '__main__':
    sys.exit(main())
