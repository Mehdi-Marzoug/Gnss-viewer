#include "formats/diff/tabular_diff.hpp"
#include "formats/hdf5/hdf5_reader.hpp"
#include "formats/tabular/tabular_index.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

int main() {
    namespace fs = std::filesystem;
    const fs::path csv_a = fs::temp_directory_path() / "gnss_test_a.csv";
    const fs::path csv_b = fs::temp_directory_path() / "gnss_test_b.csv";
    const fs::path dat_f = fs::temp_directory_path() / "gnss_test.dat";

    // 1) Write CSV A and CSV B with subtle floating-point differences
    {
        std::ofstream a(csv_a, std::ios::binary);
        a << "epoch,x_err,y_err,z_err\n"
          << "00:00:00,1.000000,2.000000,3.000000\n"
          << "00:00:01,1.000001,2.500000,3.000000\n"
          << "00:00:02,1.250000,2.000000,NaN\n";

        std::ofstream b(csv_b, std::ios::binary);
        b << "epoch,x_err,y_err,z_err\n"
          << "00:00:00,1.000000,2.000000,3.000000\n"
          << "00:00:01,1.000002,2.500000,3.000000\n" // diff in x_err = 1e-6
          << "00:00:02,1.750000,2.000000,3.100000\n"; // diff in x_err = +0.5, z_err modified
    }

    // 2) Write whitespace-delimited .dat with commented header
    {
        std::ofstream d(dat_f, std::ios::binary);
        d << "# GNSS Solution Output\n"
          << "# tow   lat      lon      alt\n"
          << "100.0   48.8566  2.3522   35.0\n"
          << "101.0   48.8567  2.3523   35.2\n";
    }

    // Test TabularIndex on .dat
    gnss::tabular::TabularIndex dat_idx(16);
    std::string err;
    assert(dat_idx.open_and_index(dat_f, {}, nullptr, &err));
    assert(dat_idx.column_count() == 4);
    assert(dat_idx.headers()[0] == "tow" && dat_idx.headers()[3] == "alt");
    assert(dat_idx.row_count() == 2);
    const auto* r1 = dat_idx.read_row(1);
    assert(r1 && r1->cells[0] == "101.0" && r1->cells[3] == "35.2");
    const auto cell_hover = dat_idx.describe_cell(*r1, 3);
    assert(cell_hover.title == "alt");

    // Test TabularDiff (KDiff): select only columns "x_err" and "z_err", tolerance 1e-5, only_differences=true
    gnss::diff::TabularDiff diff;
    assert(diff.open_files(csv_a, csv_b, {}, nullptr, &err));
    gnss::diff::DiffConfig cfg;
    cfg.columns = {"x_err", "z_err"};
    cfg.start_row = 0;
    cfg.end_row = 3;
    cfg.numeric_tolerance = 1e-5; // Row 1 (1e-6) should be treated as Same!
    cfg.only_differences = true;
    diff.configure(cfg);

    assert(diff.display_row_count() == 1); // Only row index 2 differs beyond 1e-5
    const auto dr = diff.compare_display_row(0);
    assert(dr.row_index == 2);
    assert(dr.has_diff);
    assert(dr.cells.size() == 2);
    assert(dr.cells[0].status == gnss::diff::CellDiffStatus::Modified);
    assert(dr.cells[0].has_numeric_delta && std::fabs(dr.cells[0].delta - 0.5) < 1e-9);

    std::error_code ec;
    fs::remove(csv_a, ec);
    fs::remove(csv_b, ec);
    fs::remove(dat_f, ec);

    std::cout << "All Phase 4 Tabular & KDiff engine tests passed! (HDF5 supported="
              << (gnss::hdf5::Hdf5Reader::is_supported() ? "yes" : "no") << ")\n";
    return 0;
}
