#!/usr/bin/env python3
"""Generate realistic synthetic RINEX 3.04 Observation files for stress testing."""

import argparse
from datetime import datetime, timedelta
from pathlib import Path


def generate(out_path: Path, num_epochs: int, interval_sec: float = 1.0) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    start = datetime(2026, 1, 15, 0, 0, 0)

    with out_path.open("w", encoding="ascii", newline="\n") as f:
        f.write(f"{'3.04':>9}{'':11}{'OBSERVATION DATA':<20}{'M: Mixed':<20}RINEX VERSION / TYPE\n")
        f.write(f"{'SYNTH-STATION':<60}MARKER NAME\n")
        f.write(f"{interval_sec:10.3f}{'':50}INTERVAL\n")
        f.write(f"G    4 C1C L1C D1C S1C{'':38}SYS / # / OBS TYPES\n")
        f.write(f"E    4 C1X L1X D1X S1X{'':38}SYS / # / OBS TYPES\n")
        f.write(f"{'':60}END OF HEADER\n")

        sats = ["G01", "G05", "G12", "G24", "E02", "E11", "E19", "E27"]
        for i in range(num_epochs):
            t = start + timedelta(seconds=i * interval_sec)
            sec = t.second + t.microsecond / 1e6
            f.write(
                f"> {t.year:04d} {t.month:02d} {t.day:02d} "
                f"{t.hour:02d} {t.minute:02d} {sec:10.7f}  0 {len(sats):2d}\n"
            )
            for s_idx, sat in enumerate(sats):
                pr = 21000000.123 + i * 0.5 + s_idx * 1000.0
                cp = 110000000.456 + i * 2.5 + s_idx * 500.0
                dop = -1234.567 + s_idx * 10.0
                snr = 45.250 - s_idx * 0.5
                lli = 1 if (i % 50 == 0 and s_idx == 0) else 0
                ssi = 7
                f.write(
                    f"{sat}{pr:14.3f} {ssi}"
                    f"{cp:14.3f}{lli}{ssi}"
                    f"{dop:14.3f}  "
                    f"{snr:14.3f}  \n"
                )


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate synthetic RINEX 3.04 Obs file.")
    parser.add_argument("--epochs", type=int, default=1000, help="Number of epochs")
    parser.add_argument("--interval", type=float, default=1.0, help="Epoch interval (seconds)")
    parser.add_argument("--out", type=Path, default=Path("testdata/synthetic.rnx"), help="Output path")
    args = parser.parse_args()
    generate(args.out, args.epochs, args.interval)
    print(f"Wrote {args.epochs} epochs to {args.out} ({args.out.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
