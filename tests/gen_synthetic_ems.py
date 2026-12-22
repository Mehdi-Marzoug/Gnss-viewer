#!/usr/bin/env python3
"""Generate realistic synthetic EGNOS Message Server (.ems) files with valid CRC-24Q."""

import argparse
from datetime import datetime, timedelta
from pathlib import Path

PREAMBLES = (0x53, 0x9A, 0xC6)


def compute_crc24q(buf: bytearray) -> int:
    poly = 0x1864CFB
    crc = 0
    for bit in range(226):
        in_bit = (buf[bit >> 3] >> (7 - (bit & 7))) & 1
        msb = (crc >> 23) & 1
        crc = ((crc << 1) | in_bit) & 0xFFFFFF
        if msb:
            crc ^= poly & 0xFFFFFF
    for _ in range(24):
        msb = (crc >> 23) & 1
        crc = (crc << 1) & 0xFFFFFF
        if msb:
            crc ^= poly & 0xFFFFFF
    return crc


def set_bits(buf: bytearray, bit_pos: int, length: int, val: int) -> None:
    for i in range(length):
        bit = (val >> (length - 1 - i)) & 1
        b = bit_pos + i
        if bit:
            buf[b >> 3] |= 1 << (7 - (b & 7))
        else:
            buf[b >> 3] &= ~(1 << (7 - (b & 7)))


def build_sbas_hex64(sec_idx: int, mt: int) -> str:
    buf = bytearray(32)
    set_bits(buf, 0, 8, PREAMBLES[sec_idx % 3])
    set_bits(buf, 8, 6, mt)

    if mt == 1:
        # Mark 32 GPS PRNs active in the PRN mask
        for p in range(32):
            set_bits(buf, 14 + p, 1, 1)
        set_bits(buf, 224, 2, 1)  # IODP = 1
    elif mt == 2:
        set_bits(buf, 14, 2, sec_idx % 4)  # IODF
        set_bits(buf, 16, 2, 1)            # IODP
        set_bits(buf, 18, 12, 12)          # PRC[0] = +1.500 m
        set_bits(buf, 174, 4, 5)           # UDREI[0] = 5
    elif mt == 9:
        set_bits(buf, 22, 13, (sec_idx * 16) % 5400)
        set_bits(buf, 35, 4, 2)            # URA = 2
        set_bits(buf, 39, 30, 527000000)   # GEO X (~42,160 km)
    elif mt == 18:
        set_bits(buf, 14, 4, 9)            # 9 bands
        set_bits(buf, 18, 4, 4)            # Band 4
        set_bits(buf, 22, 2, 1)            # IODI = 1
        for k in range(40):
            set_bits(buf, 24 + k * 4, 1, 1)
    elif mt == 26:
        set_bits(buf, 14, 4, 4)            # Band 4
        set_bits(buf, 18, 4, 2)            # Block 2
        set_bits(buf, 22, 9, 28)           # VDelay = 3.500 m
        set_bits(buf, 31, 4, 7)            # GIVEI = 7
        set_bits(buf, 217, 2, 1)           # IODI = 1

    crc = compute_crc24q(buf)
    set_bits(buf, 226, 24, crc)
    return buf.hex().upper()


def generate(out_path: Path, num_msgs: int, prn: int = 123) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    start = datetime(2026, 1, 15, 0, 0, 0)
    mt_cycle = (2, 26, 9, 1, 18, 6, 25, 63)

    with out_path.open("w", encoding="ascii", newline="\n") as f:
        sec_offset = 0
        for i in range(num_msgs):
            # Inject a 3-second gap at message 20 to exercise missing-epoch detection
            if i == 20:
                sec_offset += 3
            t = start + timedelta(seconds=sec_offset)
            mt = mt_cycle[i % len(mt_cycle)]
            hex64 = build_sbas_hex64(sec_offset, mt)
            f.write(
                f"{prn:3d} {t.year % 100:02d} {t.month:02d} {t.day:02d} "
                f"{t.hour:02d} {t.minute:02d} {t.second:02d} {mt:2d} {hex64}\n"
            )
            sec_offset += 1


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate synthetic EGNOS .ems file.")
    parser.add_argument("--messages", type=int, default=3600, help="Number of 1 Hz messages")
    parser.add_argument("--prn", type=int, default=123, help="SBAS GEO PRN (e.g. 120, 123, 136)")
    parser.add_argument("--out", type=Path, default=Path("testdata/sample.ems"), help="Output path")
    args = parser.parse_args()
    generate(args.out, args.messages, args.prn)
    print(f"Wrote {args.messages} EMS messages to {args.out} ({args.out.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
