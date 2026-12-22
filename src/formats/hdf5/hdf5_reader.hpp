#pragma once

#include "core/color_rules.hpp"
#include "core/lru_cache.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gnss::hdf5 {

struct Hdf5DatasetInfo {
    std::string path; // e.g. "/gnss/residuals"
    size_t rows = 0;
    size_t cols = 0;
    std::string type_desc;
    std::vector<std::string> column_names;
};

struct ParsedHdf5Row {
    size_t row_index = 0;
    std::vector<std::string> cells;
};

/// On-demand HDF5 reader using native libhdf5 hyperslab slicing (never loads
/// full datasets into RAM). Compiles cleanly even if libhdf5 is absent.
class Hdf5Reader {
public:
    explicit Hdf5Reader(size_t cache_capacity = 256);
    ~Hdf5Reader();

    Hdf5Reader(const Hdf5Reader&) = delete;
    Hdf5Reader& operator=(const Hdf5Reader&) = delete;

    static bool is_supported() noexcept;

    bool open(const std::filesystem::path& path, std::string* error_out = nullptr);
    void close();

    [[nodiscard]] const std::vector<Hdf5DatasetInfo>& datasets() const noexcept { return datasets_; }
    [[nodiscard]] size_t active_dataset_index() const noexcept { return active_ds_idx_; }
    [[nodiscard]] const Hdf5DatasetInfo* active_dataset() const noexcept;

    bool select_dataset(size_t ds_idx);

    [[nodiscard]] size_t row_count() const noexcept;
    [[nodiscard]] size_t column_count() const noexcept;
    [[nodiscard]] const std::vector<std::string>& headers() const noexcept;

    /// Read a single row via H5Sselect_hyperslab (LRU cached).
    [[nodiscard]] const ParsedHdf5Row* read_row(size_t row_idx);

    [[nodiscard]] core::HoverInfo describe_stats() const;
    [[nodiscard]] core::HoverInfo describe_cell(const ParsedHdf5Row& row, size_t col_idx) const;

private:
    std::filesystem::path path_;
    int64_t file_id_ = -1;
    int64_t active_dset_id_ = -1;
    size_t active_ds_idx_ = 0;
    std::vector<Hdf5DatasetInfo> datasets_;
    core::LruCache<size_t, ParsedHdf5Row> cache_;
};

} // namespace gnss::hdf5
