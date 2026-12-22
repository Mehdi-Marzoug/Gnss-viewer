#pragma once

#include "core/color_rules.hpp"
#include "core/file_reader.hpp"
#include "core/lru_cache.hpp"
#include "formats/rinex/obs_metadata.hpp"
#include "formats/rinex/rinex_header.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace gnss::rinex {

/// Compact per-epoch index entry (~24 bytes). Even 86,400 epochs = ~2 MB RAM.
struct EpochEntry {
    int64_t timestamp_ns = 0;
    uint64_t byte_offset = 0;
    uint32_t byte_length = 0;
    uint16_t sat_count = 0;
    uint8_t flag = 0;
};

struct RinexObsStats {
    std::string first_epoch_str;
    std::string last_epoch_str;
    double sampling_rate_sec = 0.0;
    size_t missing_epochs = 0;
    size_t gap_count = 0;
    std::vector<std::string> satellites; // Sorted unique satellite IDs (e.g. "E02", "G01", ...)
};

struct ParsedObsValue {
    double value = 0.0;
    bool present = false;
    uint8_t lli = 0;
    uint8_t ssi = 0;
};

struct ParsedSatRow {
    char sys = '\0';
    uint8_t prn = 0;
    std::string sat_id; // e.g. "G12"
    std::vector<ParsedObsValue> values;
};

struct ParsedEpoch {
    size_t index = 0;
    EpochEntry entry;
    std::string timestamp_str; // e.g. "2026-01-15 12:00:00.0000000"
    std::vector<ParsedSatRow> satellites;
};

/// Streaming RINEX 3/4 Observation indexer + on-demand LRU-cached epoch reader.
class RinexObsIndex {
public:
    explicit RinexObsIndex(size_t cache_capacity = 256);

    /// Open a RINEX 3/4 Observation file, parse its header, and build the
    /// streaming epoch byte-offset index.
    bool open_and_index(
        const std::filesystem::path& path,
        const std::function<void(uint64_t bytes_done, uint64_t bytes_total)>& progress_cb = {},
        const std::atomic<bool>* cancel_flag = nullptr,
        std::string* error_out = nullptr);

    [[nodiscard]] const RinexHeader& header() const noexcept { return header_; }
    [[nodiscard]] const std::vector<EpochEntry>& epochs() const noexcept { return epochs_; }
    [[nodiscard]] const RinexObsStats& stats() const noexcept { return stats_; }
    [[nodiscard]] size_t epoch_count() const noexcept { return epochs_.size(); }

    /// Build rich hover/inspector info summarizing file statistics and all satellites.
    [[nodiscard]] core::HoverInfo describe_stats() const;

    /// Instant O(log N) binary search for epochs within [start_ns, end_ns].
    /// Returns half-open index range [begin_idx, end_idx).
    [[nodiscard]] std::pair<size_t, size_t> find_time_range(
        int64_t start_ns, int64_t end_ns) const noexcept;

    /// Read and parse a single epoch on demand (served from LRU cache if hot).
    [[nodiscard]] const ParsedEpoch* read_epoch(size_t epoch_idx);

    /// Build rich hover info when the user hovers over an epoch header.
    [[nodiscard]] core::HoverInfo describe_epoch(size_t epoch_idx) const;

    /// Build rich hover info when the user hovers over an observable value cell.
    [[nodiscard]] core::HoverInfo describe_observable(
        const ParsedEpoch& epoch, size_t sat_idx, size_t slot_idx) const;

private:
    core::FileReader reader_;
    RinexHeader header_;
    std::vector<EpochEntry> epochs_;
    RinexObsStats stats_;
    core::LruCache<size_t, ParsedEpoch> cache_;
};

} // namespace gnss::rinex
