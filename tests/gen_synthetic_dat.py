#!/usr/bin/env python3
"""Generate two realistic GNSS solution .dat files with headers for KDiff testing."""

import argparse
from pathlib import Path


def generate(path_a: Path, path_b: Path, rows: int) -> None:
    hdr = (
        "# GNSS Post-Processing Solution Output\n"
        "# tow       sat  x_err_m    y_err_m    z_err_m    clk_ns   hdop\n"
    )
    with path_a.open("w", encoding="ascii", newline="\n") as a, \
         path_b.open("w", encoding="ascii", newline="\n") as b:
        a.write(hdr)
        b.write(hdr)
        for i in range(rows):
            tow = 345600.0 + i
            sat = f"G{(i % 32) + 1:02d}"
            x_a = 0.120 + (i % 10) * 0.005
            y_a = -0.045 + (i % 7) * 0.003
            z_a = 0.310 + (i % 5) * 0.008
            clk_a = 1.450
            hdop_a = 0.85

            # Tiny 1e-7 noise on every row of x_err_m (tests numeric tolerance!)
            # plus deliberate larger diffs at regular intervals.
            x_b = x_a + (0.250 if i % 25 == 0 else 1e-7)
            y_b = y_a
            z_b = z_a + (-0.180 if i % 40 == 0 else 0.0)
            clk_b = clk_a + (0.500 if i % 100 == 0 else 0.0)
            hdop_b = hdop_a + (0.40 if i % 60 == 0 else 0.0)

            z_a_str = "NaN" if i == 15 else f"{z_a:9.6f}"
            a.write(f"{tow:9.1f}  {sat}  {x_a:9.6f}  {y_a:9.6f}  {z_a_str:>9s}  {clk_a:7.3f}  {hdop_a:5.2f}\n")
            b.write(f"{tow:9.1f}  {sat}  {x_b:9.6f}  {y_b:9.6f}  {z_b:9.6f}  {clk_b:7.3f}  {hdop_b:5.2f}\n")


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate paired .dat files for KDiff.")
    parser.add_argument("--rows", type=int, default=2000)
    parser.add_argument("--out-a", type=Path, default=Path("/tmp/solution_a.dat"))
    parser.add_argument("--out-b", type=Path, default=Path("/tmp/solution_b.dat"))
    args = parser.parse_args()
    generate(args.out_a, args.out_b, args.rows)
    print(f"Wrote {args.rows} rows to {args.out_a} and {args.out_b}")


if __name__ == "__main__":
    main()
