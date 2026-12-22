#include "formats/rinex/rinex_obs.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

int main() {
    namespace fs = std::filesystem;
    const fs::path tmp_file = fs::temp_directory_path() / "gnss_viewer_test.rnx";

    {
        std::ofstream out(tmp_file, std::ios::binary);
        out << "     3.04           OBSERVATION DATA    M: Mixed            RINEX VERSION / TYPE\n"
            << "TEST-MARKER                                                 MARKER NAME\n"
            << "     1.000                                                  INTERVAL\n"
            << "G    4 C1C L1C D1C S1C                                      SYS / # / OBS TYPES\n"
            << "E    2 C1X L1X                                              SYS / # / OBS TYPES\n"
            << "                                                            END OF HEADER\n"
            << "> 2026 01 15 12 00 00.0000000  0  2\n"
            << "G12  21234567.123 7 111234567.45617     -1234.567          45.250  \n"
            << "E05  23456789.321 8 123456789.654 8\n"
            << "> 2026 01 15 12 00 01.0000000  0  1\n"
            << "G12  21234568.123 7 111234569.456 7     -1234.000          46.000  \n"
            << "> 2026 01 15 12 00 02.0000000  1  1\n"
            << "G12  21234569.123 7 111234571.456 7     -1233.500          46.500  \n";
    }

    gnss::rinex::RinexObsIndex index(16);
    std::string err;
    const bool ok = index.open_and_index(tmp_file, {}, nullptr, &err);
    assert(ok && "open_and_index failed");
    assert(index.epoch_count() == 3);
    assert(index.header().marker_name == "TEST-MARKER");
    assert(index.header().sys_obs_types.at('G').size() == 4);
    assert(index.header().sys_obs_types.at('E').size() == 2);

    // Test time-frame binary search: [12:00:01, 12:00:02] -> epochs 1..3
    const int64_t t1 = gnss::rinex::calendar_to_unix_ns(2026, 1, 15, 12, 0, 1.0);
    const int64_t t2 = gnss::rinex::calendar_to_unix_ns(2026, 1, 15, 12, 0, 2.0);
    const auto [b, e] = index.find_time_range(t1, t2);
    assert(b == 1 && e == 3);

    // Test on-demand epoch read & observable hover metadata
    const auto* ep0 = index.read_epoch(0);
    assert(ep0 != nullptr);
    assert(ep0->satellites.size() == 2);
    assert(ep0->satellites[0].sat_id == "G12");
    assert(std::abs(ep0->satellites[0].values[0].value - 21234567.123) < 1e-6);
    assert(ep0->satellites[0].values[1].lli == 1); // cycle slip flag

    const auto obs_hover = index.describe_observable(*ep0, 0, 1); // L1C on G12
    assert(obs_hover.title.find("L1C") != std::string::npos);
    assert(obs_hover.title.find("Carrier Phase") != std::string::npos);
    assert(obs_hover.color == gnss::core::ColorTag::Warning); // LLI=1 triggers warning

    const auto ep_hover = index.describe_epoch(2); // Epoch #3 with flag=1
    assert(ep_hover.title.find("Epoch #3 / 3") != std::string::npos);
    assert(ep_hover.color == gnss::core::ColorTag::Warning);

    std::error_code ec;
    fs::remove(tmp_file, ec);

    std::cout << "All Phase 1 RINEX Obs engine tests passed!\n";
    return 0;
}
