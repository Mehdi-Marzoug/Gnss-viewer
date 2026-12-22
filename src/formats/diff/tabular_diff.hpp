#pragma once

#include "core/color_rules.hpp"
#include "formats/tabular/tabular_index.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace gnss::diff {

enum class CellDiffStatus : uint8_t {
    Same = 0,
    Modified,
    MissingInA,
    MissingInB,
};

struct DiffCell {
    std::string col_name;
    std::string val_a;
    std::string val_b;
    CellDiffStatus status = CellDiffStatus::Same;
    bool has_numeric_delta = false;
    double delta = 0.0; // B - A
};

struct DiffRow {
    size_t row_index = 0; // 0-based row in source files
    bool has_diff = false;
    std::vector<DiffCell> cells;
};

struct DiffConfig {
    std::vector<std::string> columns;               // Empty = compare all columns (unless explicit_pairs is set)
    std::vector<std::pair<int, int>> explicit_pairs; // Interactive (col_a, col_b) pairs
    size_t start_row = 0;                           // 0-based inclusive
    size_t end_row = std::numeric_limits<size_t>::max(); // 0-based exclusive
    double numeric_tolerance = 0.0;                 // |B - A| <= tolerance -> Same
    bool only_differences = false;
};

struct SideBySideRow {
    size_t row_index = 0;
    std::vector<std::string> cells_a;
    std::vector<std::string> cells_b;
    std::vector<CellDiffStatus> status_a; // Per-column status for File A
    std::vector<CellDiffStatus> status_b; // Per-column status for File B
    std::vector<int> pair_idx_a;          // Index into paired_diff.cells, or -1 if unpaired
    std::vector<int> pair_idx_b;          // Index into paired_diff.cells, or -1 if unpaired
    DiffRow paired_diff;
};

struct DiffColumnMapping {
    std::string label;
    int col_a = -1;
    int col_b = -1;
};

/// KDiff-style streaming two-file comparator over arbitrarily large tabular files.
/// Supports column selection, line-range selection, numeric tolerance, and diffs-only mode.
class TabularDiff {
public:
    TabularDiff();

    bool open_files(
        const std::filesystem::path& path_a,
        const std::filesystem::path& path_b,
        const std::function<void(uint64_t, uint64_t)>& progress_cb = {},
        const std::atomic<bool>* cancel_flag = nullptr,
        std::string* error_out = nullptr);

    /// Apply comparison settings (columns, line range, tolerance, only-diffs).
    /// When `only_differences` is true, scans the selected row range once to collect
    /// differing row indices without keeping row contents in RAM.
    void configure(const DiffConfig& cfg);

    [[nodiscard]] const tabular::TabularIndex& index_a() const noexcept { return idx_a_; }
    [[nodiscard]] const tabular::TabularIndex& index_b() const noexcept { return idx_b_; }
    [[nodiscard]] const DiffConfig& config() const noexcept { return cfg_; }
    [[nodiscard]] const std::vector<DiffColumnMapping>& column_mappings() const noexcept { return col_map_; }

    /// Number of rows visible under the current configuration.
    [[nodiscard]] size_t display_row_count() const noexcept;
    [[nodiscard]] size_t total_compared_rows() const noexcept { return total_compared_rows_; }
    [[nodiscard]] size_t differing_row_count() const noexcept { return diff_row_indices_.size(); }
    [[nodiscard]] bool diffs_counted() const noexcept { return diffs_counted_; }

    /// Compute the diff for visible row `display_idx` on demand.
    [[nodiscard]] DiffRow compare_display_row(size_t display_idx);

    /// Compute full side-by-side File A | File B row with per-column pair status.
    [[nodiscard]] SideBySideRow compare_side_by_side_row(size_t display_idx);

    [[nodiscard]] core::HoverInfo describe_stats() const;
    [[nodiscard]] core::HoverInfo describe_cell(const DiffRow& row, size_t col_pos) const;
    [[nodiscard]] core::HoverInfo describe_side_by_side_cell(
        const SideBySideRow& row, bool is_file_b, size_t col_idx) const;

private:
    DiffRow compare_source_row(size_t src_row_idx);

    tabular::TabularIndex idx_a_;
    tabular::TabularIndex idx_b_;
    DiffConfig cfg_;
    std::vector<DiffColumnMapping> col_map_;
    size_t effective_start_ = 0;
    size_t effective_end_ = 0;
    size_t total_compared_rows_ = 0;
    bool diffs_counted_ = false;
    std::vector<size_t> diff_row_indices_;
};

} // namespace gnss::diff
