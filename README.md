# GNSS & Large Data Viewer (C++20 + Linux GNOME)

A fast, flat, utilitarian Linux GNOME application (**C++20 + GTK4 + Libadwaita**) for inspecting arbitrarily large GNSS files and structured scientific datasets without loading entire files into RAM.

## Features
- **Zero-Crash Streaming Architecture:** Lock-free POSIX `pread` random access + sparse byte-offset indexing + bounded LRU cache + widget-pooled virtualized `GtkListView` (60 FPS scrolling even on multi-GB files).
- **Operator Home Page:** Choose file mode (`Auto-Detect`, `RINEX Obs`, `RINEX Nav`, `EGNOS .ems`, `Tabular`, `HDF5`, `KDiff`) and pre-configure time frame (`HH:MM:SS` or `#epoch`), constellation, and specific satellites before loading.
- **RINEX 3/4 Observation Viewer (`.rnx` / `.obs`):**
  - Top stats strip (first/last epoch, sampling rate, missing epochs & gaps, full satellite list).
  - Hover or click any **epoch header** (GPS Week/TOW, epoch flag, byte offset) or **observable value** (`C1C`, `L2W`, etc. → signal/band, units, decoded LLI/SSI flags) in rustic tooltips or the resizable right-hand Inspector.
- **RINEX 3/4 Navigation Viewer (`.nav` / `.*n` / `.*g` / `.*p`):**
  - Supports both 8-line Keplerian (`G/E/C/J/I`) and 4-line State-Vector (`R/S`) ephemerides with Fortran `D`-exponent parsing, named parameter tooltips, units, and SV Health warning highlights.
- **EGNOS Message Server (`.ems`) Viewer & SBAS-Teacher 250-Bit Decoder:**
  - Inline drop-down drawer below each expanded message decoding RTCA DO-229 fields (MT 1 PRN masks, MT 2–5 Fast Corrections + UDREI, MT 6–7 integrity/degradation, MT 9 GEO nav, MT 10/12/17/18/24/25/26/27/28) with live **CRC-24Q** verification.
- **Header-Driven Tabular (`.csv`, `.dat`, `.txt`) & HDF5 (`.h5`, `.hdf5`) Viewer:**
  - Auto-detects commented/plain headers and delimiters with `memchr`-accelerated sparse line indexing, plus native `libhdf5` dataset browsing and on-demand hyperslab slicing.
- **Side-by-Side KDiff:**
  - Compare two files side by side with **interactive click-to-pair column headers**, line-range selection, numeric tolerance (`ε`), `Only Differences` mode, and exact `Delta (B - A)` inspection.

## Building on Linux (or Ubuntu WSL)

### 1. Install Dependencies
**Ubuntu / Debian:**
```bash
sudo apt update
sudo apt install -y g++ meson ninja-build pkg-config libgtk-4-dev libadwaita-1-dev libhdf5-dev
```

**Fedora:**
```bash
sudo dnf install -y gcc-c++ meson ninja-build pkgconf-pkg-config gtk4-devel libadwaita-devel hdf5-devel
```

**Arch Linux:**
```bash
sudo pacman -S gcc meson ninja pkgconf gtk4 libadwaita hdf5
```

### 2. Compile & Run Tests
```bash
meson setup build-linux
meson compile -C build-linux
meson test -C build-linux --verbose
```

### 3. Install System-Wide (Optional — registers GNOME icon & launcher)
```bash
sudo meson install -C build-linux
```

### 4. Generate Synthetic Test Files
```bash
python3 tests/gen_synthetic_rnx.py --epochs 5000 --out /tmp/sample_5k.rnx
python3 tests/gen_synthetic_nav.py --hours 24 --out /tmp/sample.nav
python3 tests/gen_synthetic_ems.py --messages 3600 --out /tmp/sample.ems
python3 tests/gen_synthetic_dat.py --rows 2000 --out-a /tmp/solution_a.dat --out-b /tmp/solution_b.dat
```
