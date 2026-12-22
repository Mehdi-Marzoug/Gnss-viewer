#pragma once

#include "core/color_rules.hpp"
#include "core/file_reader.hpp"
#include "core/lru_cache.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace gnss::rinex {

struct NavEntry {
    int64_t toc_ns = 0;
    uint64_t byte_offset = 0;
    uint32_t byte_length = 0;
    char sys = '\0';
    uint8_t prn = 0;
    std::string sat_id;
};

struct NavParam {
    std::string name;        // e.g. "af0", "sqrtA", "e", "X"
    std::string description; // e.g. "SV Clock Bias", "Square Root of Semi-Major Axis"
    std::string units;       // e.g. "s", "m^1/2", "rad", "km"
    double value = 0.0;
    bool present = false;
    bool warning = false;    // e.g. non-zero SV Health
};

struct ParsedNavRecord {
    size_t index = 0;
    NavEntry entry;
    std::string toc_str; // "YYYY-MM-DD HH:MM:SS"
    std::vector<NavParam> params;
};

struct RinexNavStats {
    double version = 0.0;
    std::string first_toc_str;
    std::string last_toc_str;
    std::vector<std::string> satellites;
    std::vector<std::string> iono_corr_lines;
};

/// Streaming RINEX 3/4 Navigation (.nav / .rnx) indexer + LRU-cached ephemeris parser.
class RinexNavIndex {
public:
    explicit RinexNavIndex(size_t cache_capacity = 256);

    bool open_and_index(
        const std::filesystem::path& path,
        const std::function<void(uint64_t bytes_done, uint64_t bytes_total)>& progress_cb = {},
        const std::atomic<bool>* cancel_flag = nullptr,
        std::string* error_out = nullptr);

    [[nodiscard]] const std::vector<NavEntry>& entries() const noexcept { return entries_; }
    [[nodiscard]] const RinexNavStats& stats() const noexcept { return stats_; }
    [[nodiscard]] size_t record_count() const noexcept { return entries_.size(); }

    /// Find records whose Toc falls within [start_ns, end_ns].
    [[nodiscard]] std::pair<size_t, size_t> find_time_range(
        int64_t start_ns, int64_t end_ns) const noexcept;

    [[nodiscard]] const ParsedNavRecord* read_record(size_t idx);

    [[nodiscard]] core::HoverInfo describe_stats() const;
    [[nodiscard]] core::HoverInfo describe_record_header(size_t idx) const;
    [[nodiscard]] core::HoverInfo describe_param(const ParsedNavRecord& rec, size_t param_idx) const;

private:
    core::FileReader reader_;
    uint64_t data_start_offset_ = 0;
    std::vector<NavEntry> entries_;
    RinexNavStats stats_;
    core::LruCache<size_t, ParsedNavRecord> cache_;
};

} // namespace gnss::rinex
