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
#include <vector>

namespace gnss::tabular {

struct ParsedTabularRow {
    size_t row_index = 0; // 0-based data row (excluding header)
    uint64_t byte_offset = 0;
    std::vector<std::string> cells;
};

/// Ultra-fast streaming sparse line-offset indexer for arbitrarily large
/// header-driven .csv, .dat, and .txt files.
class TabularIndex {
public:
    static constexpr size_t kLineStride = 512;

    explicit TabularIndex(size_t cache_capacity = 512);

    bool open_and_index(
        const std::filesystem::path& path,
        const std::function<void(uint64_t bytes_done, uint64_t bytes_total)>& progress_cb = {},
        const std::atomic<bool>* cancel_flag = nullptr,
        std::string* error_out = nullptr);

    [[nodiscard]] const std::vector<std::string>& headers() const noexcept { return headers_; }
    [[nodiscard]] size_t column_count() const noexcept { return headers_.size(); }
    [[nodiscard]] size_t row_count() const noexcept { return total_rows_; }
    [[nodiscard]] char delimiter() const noexcept { return delimiter_; }
    [[nodiscard]] std::string delimiter_name() const;
    [[nodiscard]] uint64_t file_size() const noexcept { return reader_.size(); }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return reader_.path(); }

    /// Find a column index by name (case-insensitive) or 1-based numeric index string.
    /// Returns -1 if not found.
    [[nodiscard]] int find_column(const std::string& name_or_1based_idx) const;

    /// Read a single data row on demand (LRU cached, zero full-file load).
    [[nodiscard]] const ParsedTabularRow* read_row(size_t row_idx);

    [[nodiscard]] core::HoverInfo describe_stats() const;
    [[nodiscard]] core::HoverInfo describe_cell(const ParsedTabularRow& row, size_t col_idx) const;

private:
    core::FileReader reader_;
    std::vector<std::string> headers_;
    char delimiter_ = ','; // '\0' or ' ' means whitespace-delimited
    uint64_t data_start_offset_ = 0;
    size_t total_rows_ = 0;
    std::vector<uint64_t> stride_offsets_; // byte_offset of row (i * kLineStride)
    core::LruCache<size_t, ParsedTabularRow> cache_;
};

} // namespace gnss::tabular
