#!/usr/bin/env python3
"""Check V1.2 schematic pinout in docs/hardware/PINS.md against 00_common/board_pins.h & sdkconfigs."""
import re
import sys
from pathlib import Path


def parse_table(text: str, start_marker: str, end_marker: str, pin_col: int) -> dict:
    body = text.split(start_marker)[1].split(end_marker)[0]
    out = {}
    for line in body.splitlines():
        cols = [c.strip() for c in line.strip().strip('|').split('|')]
        if len(cols) > pin_col and cols[pin_col].isdigit():
            out[cols[0]] = int(cols[pin_col])
    return out


def macro_int(text: str, name: str):
    m = re.search(r'#define\s+%s\s+(\d+)[uU]?\b' % re.escape(name), text)
    return int(m.group(1)) if m else None


def kconfig_int(text: str, name: str):
    m = re.search(r'^%s=(\d+)\s*$' % re.escape(name), text, re.MULTILINE)
    return int(m.group(1)) if m else None


def check(root: Path) -> list:
    errors = []
    pins_md = (root / 'docs' / 'hardware' / 'PINS.md').read_text(encoding='utf-8')
    board_h = (root / '00_common' / 'board_pins.h').read_text(encoding='utf-8')
    zb_cfg = (root / 'firmware' / 'zigbee_gateway' / 'sdkconfig.defaults').read_text(encoding='utf-8')
    ot_cfg = (root / 'firmware' / 'thread_br' / 'sdkconfig.defaults').read_text(encoding='utf-8')

    s3_h2 = parse_table(pins_md, '<!-- S3_H2_TABLE_BEGIN -->', '<!-- S3_H2_TABLE_END -->', 2)
    w5500 = parse_table(pins_md, '<!-- W5500_TABLE_BEGIN -->', '<!-- W5500_TABLE_END -->', 1)
    bench = parse_table(pins_md, '<!-- EFR32_BENCH_TABLE_BEGIN -->', '<!-- EFR32_BENCH_TABLE_END -->', 1)

    if len(s3_h2) != 11:
        errors.append('PINS.md S3_H2 table must have 11 pins, found %d' % len(s3_h2))
    if len(w5500) != 6:
        errors.append('PINS.md W5500 table must have 6 pins, found %d' % len(w5500))
    if len(bench) != 3:
        errors.append('PINS.md EFR32_BENCH table must have 3 pins, found %d' % len(bench))

    all_s3 = {}
    for group in (s3_h2, w5500, bench):
        for fn, gpio in group.items():
            if gpio in all_s3.values():
                errors.append('Duplicate ESP32-S3 GPIO%d on %s' % (gpio, fn))
            all_s3[fn] = gpio

    header_checks = [
        ('BOARD_PIN_S3_RCP_RESET', 'RCP_RESET'),
        ('BOARD_PIN_S3_RCP_BOOT', 'RCP_BOOT'),
        ('BOARD_PIN_S3_RCP_UART_RX', 'RCP_UART_RX'),
        ('BOARD_PIN_S3_RCP_UART_TX', 'RCP_UART_TX'),
        ('BOARD_PIN_S3_RCP_RSV0', 'RCP_RSV0'),
        ('BOARD_PIN_S3_RCP_RSV1', 'RCP_RSV1'),
        ('BOARD_PIN_S3_RCP_RSV2', 'RCP_RSV2'),
        ('BOARD_PIN_S3_PTA_REQ', 'PTA_REQ'),
        ('BOARD_PIN_S3_PTA_PRIO', 'PTA_PRIO'),
        ('BOARD_PIN_S3_PTA_GRANT', 'PTA_GRANT'),
        ('BOARD_PIN_S3_PTA_TXLINE', 'PTA_TXLINE'),
        ('BOARD_PIN_S3_ETH_SPI_SCLK', 'ETH_SPI_SCLK'),
        ('BOARD_PIN_S3_ETH_SPI_MOSI', 'ETH_SPI_MOSI'),
        ('BOARD_PIN_S3_ETH_SPI_MISO', 'ETH_SPI_MISO'),
        ('BOARD_PIN_S3_ETH_SPI_CS', 'ETH_SPI_CS'),
        ('BOARD_PIN_S3_ETH_INT', 'ETH_INT'),
        ('BOARD_PIN_S3_ETH_PHY_RST', 'ETH_PHY_RST'),
        ('BOARD_PIN_S3_EFR32_UART_TX', 'EFR32_UART_TX'),
        ('BOARD_PIN_S3_EFR32_UART_RX', 'EFR32_UART_RX'),
        ('BOARD_PIN_S3_EFR32_NRST_CTL', 'EFR32_NRST_CTL'),
    ]
    for macro, fn in header_checks:
        got = macro_int(board_h, macro)
        want = all_s3.get(fn)
        if got != want:
            errors.append('00_common/board_pins.h: %s=%s != PINS.md %s=%s' % (macro, got, fn, want))

    kconfig_checks = [
        ('zigbee_gateway', zb_cfg, 'CONFIG_DEFAULT_PIN_TO_RCP_RESET', 'RCP_RESET'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_DEFAULT_PIN_TO_RCP_BOOT', 'RCP_BOOT'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_DEFAULT_PIN_TO_RCP_TX', 'RCP_UART_RX'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_DEFAULT_PIN_TO_RCP_RX', 'RCP_UART_TX'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_EXAMPLE_ETH_SPI_SCLK_GPIO', 'ETH_SPI_SCLK'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_EXAMPLE_ETH_SPI_MOSI_GPIO', 'ETH_SPI_MOSI'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_EXAMPLE_ETH_SPI_MISO_GPIO', 'ETH_SPI_MISO'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_EXAMPLE_ETH_SPI_CS_GPIO', 'ETH_SPI_CS'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_EXAMPLE_ETH_SPI_INT_GPIO', 'ETH_INT'),
        ('zigbee_gateway', zb_cfg, 'CONFIG_EXAMPLE_ETH_PHY_RST_GPIO', 'ETH_PHY_RST'),
        ('thread_br', ot_cfg, 'CONFIG_DEFAULT_PIN_TO_RCP_RESET', 'RCP_RESET'),
        ('thread_br', ot_cfg, 'CONFIG_DEFAULT_PIN_TO_RCP_BOOT', 'RCP_BOOT'),
        ('thread_br', ot_cfg, 'CONFIG_PIN_TO_RCP_TX', 'RCP_UART_RX'),
        ('thread_br', ot_cfg, 'CONFIG_PIN_TO_RCP_RX', 'RCP_UART_TX'),
        ('thread_br', ot_cfg, 'CONFIG_EXAMPLE_ETH_SPI_SCLK_GPIO', 'ETH_SPI_SCLK'),
        ('thread_br', ot_cfg, 'CONFIG_EXAMPLE_ETH_SPI_MOSI_GPIO', 'ETH_SPI_MOSI'),
        ('thread_br', ot_cfg, 'CONFIG_EXAMPLE_ETH_SPI_MISO_GPIO', 'ETH_SPI_MISO'),
        ('thread_br', ot_cfg, 'CONFIG_EXAMPLE_ETH_SPI_CS_GPIO', 'ETH_SPI_CS'),
        ('thread_br', ot_cfg, 'CONFIG_EXAMPLE_ETH_SPI_INT_GPIO', 'ETH_INT'),
        ('thread_br', ot_cfg, 'CONFIG_EXAMPLE_ETH_PHY_RST_GPIO', 'ETH_PHY_RST'),
    ]
    for label, cfg, key, fn in kconfig_checks:
        got = kconfig_int(cfg, key)
        want = all_s3.get(fn)
        if got != want:
            errors.append('firmware/%s/sdkconfig.defaults: %s=%s != PINS.md %s=%s' % (label, key, got, fn, want))

    return errors


def main() -> int:
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[1]
    errors = check(root)
    for err in errors:
        print('PINMUX ERROR:', err)
    if errors:
        print('%d pinmux error(s)' % len(errors))
        return 1
    print('PASS: check_pinmux (20 header pins + 20 sdkconfig pins verified against PINS.md)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
