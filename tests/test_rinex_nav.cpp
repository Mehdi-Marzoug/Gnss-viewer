#include "formats/rinex/rinex_nav.hpp"

#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

int main() {
    namespace fs = std::filesystem;
    const fs::path tmp_file = fs::temp_directory_path() / "gnss_test.nav";

    {
        std::ofstream out(tmp_file, std::ios::binary);
        out << "     3.04           N: GNSS NAV DATA    M: MIXED            RINEX VERSION / TYPE\n"
            << "GPSA   1.1176D-08  1.4901D-08 -5.9605D-08 -1.1921D-07       IONOSPHERIC CORR\n"
            << "                                                            END OF HEADER\n"
            << "G01 2026 01 15 00 00 00-1.234567890123D-04 2.345678901234D-12 0.000000000000D+00\n"
            << "     4.500000000000D+01-1.250000000000D+01 4.123456789012D-09 1.234567890123D+00\n"
            << "    -5.000000000000D-07 1.234567890123D-02 6.000000000000D-06 5.153650000000D+03\n"
            << "     3.456000000000D+05-1.000000000000D-07 2.000000000000D+00 1.000000000000D-07\n"
            << "     9.600000000000D-01 2.500000000000D+02 1.500000000000D+00-8.000000000000D-09\n"
            << "     1.000000000000D-10 1.000000000000D+00 2.401000000000D+03 0.000000000000D+00\n"
            << "     2.000000000000D+00 0.000000000000D+00-5.000000000000D-09 4.500000000000D+01\n"
            << "     3.456000000000D+05 4.000000000000D+00\n"
            << "R07 2026 01 15 00 15 00 3.456789012345D-05 9.094947017729D-13 0.000000000000D+00\n"
            << "     1.512345678901D+04 1.234567890123D+00 0.000000000000D+00 1.000000000000D+00\n"
            << "    -1.234567890123D+04 2.345678901234D+00 0.000000000000D+00 3.000000000000D+00\n"
            << "     1.654321098765D+04-1.500000000000D+00 0.000000000000D+00 0.000000000000D+00\n";
    }

    gnss::rinex::RinexNavIndex idx(16);
    std::string err;
    assert(idx.open_and_index(tmp_file, {}, nullptr, &err));
    assert(idx.record_count() == 2);
    assert(idx.stats().satellites.size() == 2);

    const auto* g01 = idx.read_record(0);
    assert(g01 != nullptr && g01->entry.sat_id == "G01");
    assert(g01->params.size() >= 28);
    assert(g01->params[0].name == "af0");
    assert(std::fabs(g01->params[0].value - (-1.234567890123e-4)) < 1e-12);
    assert(g01->params[10].name == "sqrtA");
    assert(std::fabs(g01->params[10].value - 5153.65) < 1e-6);

    const auto* r07 = idx.read_record(1);
    assert(r07 != nullptr && r07->entry.sat_id == "R07");
    assert(r07->params.size() == 15);
    assert(r07->params[3].name == "X");
    assert(r07->params[6].name == "Health" && r07->params[6].warning); // Health=1 triggers warning

    const auto ph = idx.describe_param(*g01, 10);
    assert(ph.title.find("sqrtA") != std::string::npos);

    std::error_code ec;
    fs::remove(tmp_file, ec);

    std::cout << "All RINEX Navigation engine tests passed!\n";
    return 0;
}
