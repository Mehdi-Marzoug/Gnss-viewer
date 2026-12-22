#!/usr/bin/env python3
"""Generate a realistic synthetic RINEX 3.04 Mixed Navigation (.nav) file."""

import argparse
from datetime import datetime, timedelta
from pathlib import Path


def f19(val: float) -> str:
    return f"{val:19.12E}".replace("E", "D")


def generate(out_path: Path, hours: int = 24) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    start = datetime(2026, 1, 15, 0, 0, 0)
    gps_sats = ["G01", "G05", "G12", "G24", "E02", "E11"]
    glo_sats = ["R03", "R07"]

    with out_path.open("w", encoding="ascii", newline="\n") as f:
        f.write(f"{'3.04':>9}{'':11}{'N: GNSS NAV DATA':<20}{'M: MIXED':<20}RINEX VERSION / TYPE\n")
        f.write(f"GPSA   1.1176D-08  1.4901D-08 -5.9605D-08 -1.1921D-07       IONOSPHERIC CORR\n")
        f.write(f"{'':60}END OF HEADER\n")

        for h in range(0, hours, 2):
            t = start + timedelta(hours=h)
            tow = 345600.0 + h * 3600.0
            for idx, sat in enumerate(gps_sats):
                health = 1.0 if (sat == "G24" and h == 4) else 0.0
                f.write(f"{sat} {t.year:04d} {t.month:02d} {t.day:02d} {t.hour:02d} {t.minute:02d} {t.second:02d}"
                        f"{f19(-1.2e-4 + idx*1e-5)}{f19(2.3e-12)}{f19(0.0)}\n")
                f.write(f"    {f19(45.0 + h)}{f19(-12.5 + idx)}{f19(4.1e-9)}{f19(1.2 + idx*0.3)}\n")
                f.write(f"    {f19(-5e-7)}{f19(0.012 + idx*1e-4)}{f19(6e-6)}{f19(5153.65 + idx*0.5)}\n")
                f.write(f"    {f19(tow)}{f19(-1e-7)}{f19(2.0 + idx*0.4)}{f19(1e-7)}\n")
                f.write(f"    {f19(0.96)}{f19(250.0)}{f19(1.5)}{f19(-8e-9)}\n")
                f.write(f"    {f19(1e-10)}{f19(1.0)}{f19(2401.0)}{f19(0.0)}\n")
                f.write(f"    {f19(2.0)}{f19(health)}{f19(-5e-9)}{f19(45.0 + h)}\n")
                f.write(f"    {f19(tow)}{f19(4.0)}\n")

            for idx, sat in enumerate(glo_sats):
                t_glo = t + timedelta(minutes=15)
                health = 1.0 if (sat == "R07" and h == 2) else 0.0
                f.write(f"{sat} {t_glo.year:04d} {t_glo.month:02d} {t_glo.day:02d} {t_glo.hour:02d} {t_glo.minute:02d} {t_glo.second:02d}"
                        f"{f19(3.4e-5)}{f19(9.1e-13)}{f19(tow)}\n")
                f.write(f"    {f19(15123.4 + h*100)}{f19(1.23)}{f19(0.0)}{f19(health)}\n")
                f.write(f"    {f19(-12345.6 + idx*500)}{f19(2.34)}{f19(0.0)}{f19(float(idx + 1))}\n")
                f.write(f"    {f19(16543.2)}{f19(-1.50)}{f19(0.0)}{f19(0.0)}\n")


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate synthetic RINEX 3.04 Nav file.")
    parser.add_argument("--hours", type=int, default=24)
    parser.add_argument("--out", type=Path, default=Path("/tmp/sample.nav"))
    args = parser.parse_args()
    generate(args.out, args.hours)
    print(f"Wrote synthetic RINEX Nav file to {args.out} ({args.out.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
