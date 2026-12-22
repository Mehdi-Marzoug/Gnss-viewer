#pragma once

#include "core/color_rules.hpp"
#include "core/file_reader.hpp"
#include "core/lru_cache.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gnss::ems {

/// Compact per-message index entry (~24 bytes). 86,400 messages/day = ~2 MB RAM.
struct EmsEntry {
    int64_t timestamp_ns = 0;
    uint64_t byte_offset = 0;
    uint16_t byte_length = 0;
    uint16_t prn = 0;
    uint8_t msg_type = 0;
};

struct EmsStats {
    std::string first_epoch_str;
    std::string last_epoch_str;
    double sampling_rate_sec = 0.0;
    size_t missing_epochs = 0;
    size_t gap_count = 0;
    std::vector<uint16_t> prns;          // Sorted unique SBAS GEO PRNs
    std::array<size_t, 64> mt_counts{};  // Count per SBAS Message Type (0..63)
};

struct ParsedEmsMessage {
    size_t index = 0;
    EmsEntry entry;
    std::string timestamp_str; // "YYYY-MM-DD HH:MM:SS"
    std::string hex64;         // 64 hex chars (256 bits; first 250 bits = SBAS message)
};

/// Decoded structure of a 250-bit SBAS/EGNOS navigation message.
struct DecodedSbas250 {
    uint8_t preamble = 0;         // Bits 0..7 (valid: 0x53, 0x9A, 0xC6)
    bool preamble_valid = false;
    uint8_t msg_type = 0;         // Bits 8..13 (0..63)
    uint32_t crc24q_rx = 0;       // Bits 226..249 (transmitted CRC-24Q)
    uint32_t crc24q_calc = 0;     // Computed CRC-24Q over bits 0..225
    bool crc_valid = false;
    uint8_t trailing_pad = 0;     // Bits 250..255 (should be 0)
    std::string mt_name;
    std::string payload_summary;  // Message-type specific decoded fields
    std::string bit_layout;       // Grouped hex/bit summary
};

[[nodiscard]] std::string_view sbas_message_type_name(uint8_t mt) noexcept;
[[nodiscard]] core::ColorTag sbas_message_type_color(uint8_t mt) noexcept;

/// Compute RTCA DO-229 / SBAS CRC-24Q over the first 226 bits of a 32-byte message buffer.
[[nodiscard]] uint32_t compute_sbas_crc24q(const uint8_t bytes[32]) noexcept;

/// Decode a 64-character hex string representing a 250-bit SBAS/EGNOS message.
[[nodiscard]] DecodedSbas250 decode_sbas_hex64(std::string_view hex64);

/// Streaming EGNOS Message Server (.ems) indexer + LRU-cached reader.
class EmsIndex {
public:
    explicit EmsIndex(size_t cache_capacity = 512);

    bool open_and_index(
        const std::filesystem::path& path,
        const std::function<void(uint64_t bytes_done, uint64_t bytes_total)>& progress_cb = {},
        const std::atomic<bool>* cancel_flag = nullptr,
        std::string* error_out = nullptr);

    [[nodiscard]] const std::vector<EmsEntry>& entries() const noexcept { return entries_; }
    [[nodiscard]] const EmsStats& stats() const noexcept { return stats_; }
    [[nodiscard]] size_t message_count() const noexcept { return entries_.size(); }

    [[nodiscard]] std::pair<size_t, size_t> find_time_range(
        int64_t start_ns, int64_t end_ns) const noexcept;

    [[nodiscard]] const ParsedEmsMessage* read_message(size_t idx);

    [[nodiscard]] core::HoverInfo describe_stats() const;
    [[nodiscard]] core::HoverInfo describe_message_header(size_t idx) const;
    [[nodiscard]] core::HoverInfo describe_hex250(const ParsedEmsMessage& msg) const;

private:
    core::FileReader reader_;
    std::vector<EmsEntry> entries_;
    EmsStats stats_;
    core::LruCache<size_t, ParsedEmsMessage> cache_;
};

} // namespace gnss::ems
