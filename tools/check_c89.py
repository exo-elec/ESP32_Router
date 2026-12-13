#!/usr/bin/env python3
"""Whole-stack strict C89 compliance sweep on 00_common..70_application (EFR32/C2000 discipline)."""
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_layers  # noqa: E402

GCC_FLAGS = [
    '-std=c89',
    '-pedantic-errors',
    '-D_ISOC99_SOURCE',
    '-Wall',
    '-Wextra',
    '-Werror',
    '-Wdeclaration-after-statement',
    '-Wunused',
    '-fsyntax-only',
]


def main() -> int:
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
    files = check_layers.scan_layer_files(root)
    c_files = [p for p in files if p.suffix == '.c']
    h_files = [p for p in files if p.suffix == '.h']

    for cf in c_files:
        cmd = ['gcc'] + GCC_FLAGS + ['-I', str(root), str(cf)]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print('C89 ERROR in %s:\n%s' % (cf.relative_to(root), res.stderr))
            return 1

    with tempfile.TemporaryDirectory() as tmp:
        for hf in h_files:
            rel = hf.relative_to(root).as_posix()
            tu = Path(tmp) / 'header_check.c'
            tu.write_text('#include "%s"\nint header_check_dummy(void) { return 0; }\n' % rel, encoding='utf-8')
            cmd = ['gcc'] + GCC_FLAGS + ['-I', str(root), str(tu)]
            res = subprocess.run(cmd, capture_output=True, text=True)
            if res.returncode != 0:
                print('C89 HEADER ERROR in %s:\n%s' % (rel, res.stderr))
                return 1

    print('PASS: check_c89 (%d .c files and %d standalone headers strict C89 clean)' % (len(c_files), len(h_files)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
