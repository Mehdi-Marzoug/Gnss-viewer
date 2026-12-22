#include "formats/ems/ems_index.hpp"
#include "formats/rinex/obs_metadata.hpp"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

static std::string make_valid_hex64(uint8_t preamble, uint8_t mt) {
    uint8_t bytes[32]{};
    bytes[0] = preamble;
    bytes[1] = static_cast<uint8_t>((mt & 0x3F) << 2);
    const uint32_t crc = gnss::ems::compute_sbas_crc24q(bytes);
    // Write 24-bit CRC at bits 226..249
    for (int i = 0; i < 24; ++i) {
        const uint8_t bit = (crc >> (23 - i)) & 1U;
        const int b = 226 + i;
        if (bit) bytes[b >> 3] |= static_cast<uint8_t>(1U << (7 - (b & 7)));
    }
    char out[65]{};
    for (int i = 0; i < 32; ++i) {
        std::snprintf(out + i * 2, 3, "%02X", bytes[i]);
    }
    return std::string(out);
}

int main() {
    namespace fs = std::filesystem;
    const fs::path tmp_file = fs::temp_directory_path() / "gnss_viewer_test.ems";

    {
        std::ofstream out(tmp_file, std::ios::binary);
        out << "123 26 01 15 00 00 00  2 " << make_valid_hex64(0x53, 2) << "\n"
            << "123 26 01 15 00 00 01 26 " << make_valid_hex64(0x9A, 26) << "\n"
            << "123 26 01 15 00 00 05  9 " << make_valid_hex64(0xC6, 9) << "\n"; // 3 missing epochs
    }

    gnss::ems::EmsIndex index(16);
    std::string err;
    assert(index.open_and_index(tmp_file, {}, nullptr, &err));
    assert(index.message_count() == 3);
    assert(index.stats().missing_epochs == 3);
    assert(index.stats().gap_count == 1);
    assert(index.stats().prns.size() == 1 && index.stats().prns[0] == 123);

    const auto* msg1 = index.read_message(1);
    assert(msg1 != nullptr);
    const auto decoded = gnss::ems::decode_sbas_hex64(msg1->hex64);
    assert(decoded.preamble == 0x9A && decoded.preamble_valid);
    assert(decoded.msg_type == 26);
    assert(decoded.crc_valid);

    const auto hover = index.describe_hex250(*msg1);
    assert(hover.title.find("MT 26") != std::string::npos);
    assert(hover.details.find("PASS") != std::string::npos);

    std::error_code ec;
    fs::remove(tmp_file, ec);

    std::cout << "All EMS streaming & 250-bit decoder tests passed!\n";
    return 0;
}
