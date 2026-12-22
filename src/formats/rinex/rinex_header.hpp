#pragma once

#include "core/file_reader.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace gnss::rinex {

struct RinexHeader {
    double version = 0.0;
    char file_type = 'O'; // 'O' = Observation, 'N' = Navigation
    std::string marker_name;
    double interval_sec = 0.0;
    uint64_t data_start_offset = 0;

    /// Maps constellation char ('G', 'R', 'E', 'C', 'J', 'S', 'I') to ordered
    /// list of 3-character observable codes (e.g. {"C1C", "L1C", "D1C", "S1C"}).
    std::unordered_map<char, std::vector<std::string>> sys_obs_types;

    /// Parse only the header section of a RINEX 3/4 Observation file.
    /// Stops immediately at "END OF HEADER" without reading the rest of the file.
    static bool parse(
        const core::FileReader& reader,
        RinexHeader& out,
        std::string* error_out = nullptr);
};

} // namespace gnss::rinex
