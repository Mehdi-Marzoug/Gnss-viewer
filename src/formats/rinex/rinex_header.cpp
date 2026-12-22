#include "formats/rinex/rinex_header.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string_view>

namespace gnss::rinex {

namespace {

std::string trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

} // namespace

bool RinexHeader::parse(
    const core::FileReader& reader,
    RinexHeader& out,
    std::string* error_out) {
    out = RinexHeader{};
    if (!reader.is_open()) {
        if (error_out) *error_out = "FileReader is not open";
        return false;
    }

    // Read in 64 KB chunks until we find "END OF HEADER".
    constexpr size_t kChunkSize = 65536;
    std::string carry;
    bool found_end = false;
    char current_sys = '\0';

    reader.stream_chunks(0, kChunkSize, [&](std::span<const char> chunk, uint64_t chunk_offset) -> bool {
        size_t pos = 0;
        while (pos < chunk.size()) {
            const char* nl = static_cast<const char*>(
                std::memchr(chunk.data() + pos, '\n', chunk.size() - pos));
            if (!nl) {
                carry.append(chunk.data() + pos, chunk.size() - pos);
                break;
            }
            const size_t line_len_in_chunk = static_cast<size_t>(nl - (chunk.data() + pos));
            std::string line = carry;
            line.append(chunk.data() + pos, line_len_in_chunk);
            carry.clear();

            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }

            const uint64_t next_line_offset = chunk_offset + pos + line_len_in_chunk + 1;
            pos += line_len_in_chunk + 1;

            std::string_view label;
            if (line.size() >= 60) {
                label = std::string_view(line).substr(60);
            }

            if (label.find("END OF HEADER") != std::string_view::npos) {
                out.data_start_offset = next_line_offset;
                found_end = true;
                return false; // Stop streaming header
            }

            if (label.find("RINEX VERSION / TYPE") != std::string_view::npos) {
                if (line.size() >= 9) {
                    out.version = std::strtod(line.substr(0, 9).c_str(), nullptr);
                }
                if (line.size() >= 21) {
                    out.file_type = line[20];
                }
            } else if (label.find("MARKER NAME") != std::string_view::npos) {
                out.marker_name = trim(std::string_view(line).substr(0, std::min<size_t>(60, line.size())));
            } else if (label.find("INTERVAL") != std::string_view::npos) {
                out.interval_sec = std::strtod(line.substr(0, std::min<size_t>(10, line.size())).c_str(), nullptr);
            } else if (label.find("SYS / # / OBS TYPES") != std::string_view::npos) {
                if (!line.empty() && !std::isspace(static_cast<unsigned char>(line[0]))) {
                    current_sys = line[0];
                }
                if (current_sys != '\0' && line.size() > 7) {
                    const size_t limit = std::min<size_t>(60, line.size());
                    std::istringstream iss(line.substr(7, limit - 7));
                    std::string code;
                    auto& vec = out.sys_obs_types[current_sys];
                    while (iss >> code) {
                        vec.push_back(std::move(code));
                    }
                }
            }
        }
        return true;
    });

    if (!found_end) {
        if (error_out) *error_out = "END OF HEADER not found";
        return false;
    }
    return true;
}

} // namespace gnss::rinex
