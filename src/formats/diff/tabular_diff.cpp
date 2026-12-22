#include "formats/diff/tabular_diff.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace gnss::diff {

namespace {

bool try_parse_double(const std::string& s, double& out) noexcept {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    if (end == s.c_str()) return false;
    while (*end == ' ' || *end == '\t') ++end;
    return *end == '\0' && std::isfinite(out);
}

} // namespace

TabularDiff::TabularDiff() : idx_a_(512), idx_b_(512) {}

bool TabularDiff::open_files(
    const std::filesystem::path& path_a,
    const std::filesystem::path& path_b,
    const std::function<void(uint64_t, uint64_t)>& progress_cb,
    const std::atomic<bool>* cancel_flag,
    std::string* error_out) {
    auto cb_a = [&](uint64_t done, uint64_t total) {
        if (progress_cb && total > 0) progress_cb(done / 2, total);
    };
    if (!idx_a_.open_and_index(path_a, cb_a, cancel_flag, error_out)) {
        return false;
    }
    auto cb_b = [&](uint64_t done, uint64_t total) {
        if (progress_cb && total > 0) progress_cb(total / 2 + done / 2, total);
    };
    if (!idx_b_.open_and_index(path_b, cb_b, cancel_flag, error_out)) {
        return false;
    }
    configure(DiffConfig{});
    return true;
}

void TabularDiff::configure(const DiffConfig& cfg) {
    cfg_ = cfg;
    col_map_.clear();
    diff_row_indices_.clear();
    diffs_counted_ = false;

    const size_t max_rows = std::max(idx_a_.row_count(), idx_b_.row_count());
    effective_start_ = std::min(cfg_.start_row, max_rows);
    effective_end_ = std::min(cfg_.end_row, max_rows);
    if (effective_end_ < effective_start_) effective_end_ = effective_start_;
    total_compared_rows_ = effective_end_ - effective_start_;

    if (!cfg_.explicit_pairs.empty()) {
        for (const auto& [ca, cb] : cfg_.explicit_pairs) {
            DiffColumnMapping m;
            m.col_a = (ca >= 0 && static_cast<size_t>(ca) < idx_a_.column_count()) ? ca : -1;
            m.col_b = (cb >= 0 && static_cast<size_t>(cb) < idx_b_.column_count()) ? cb : -1;
            const std::string na = (m.col_a >= 0) ? idx_a_.headers()[static_cast<size_t>(m.col_a)] : "?";
            const std::string nb = (m.col_b >= 0) ? idx_b_.headers()[static_cast<size_t>(m.col_b)] : "?";
            m.label = (na == nb) ? na : (na + " ↔ " + nb);
            col_map_.push_back(std::move(m));
        }
    } else if (cfg_.columns.empty()) {
        const size_t n_cols = std::max(idx_a_.column_count(), idx_b_.column_count());
        for (size_t c = 0; c < n_cols; ++c) {
            DiffColumnMapping m;
            m.col_a = (c < idx_a_.column_count()) ? static_cast<int>(c) : -1;
            m.col_b = (c < idx_b_.column_count()) ? static_cast<int>(c) : -1;
            if (m.col_a >= 0) m.label = idx_a_.headers()[c];
            else if (m.col_b >= 0) m.label = idx_b_.headers()[c];
            else m.label = "Col #" + std::to_string(c + 1);
            col_map_.push_back(std::move(m));
        }
    } else {
        for (const auto& spec : cfg_.columns) {
            DiffColumnMapping m;
            m.col_a = idx_a_.find_column(spec);
            m.col_b = idx_b_.find_column(spec);
            if (m.col_a >= 0) m.label = idx_a_.headers()[static_cast<size_t>(m.col_a)];
            else if (m.col_b >= 0) m.label = idx_b_.headers()[static_cast<size_t>(m.col_b)];
            else m.label = spec;
            col_map_.push_back(std::move(m));
        }
    }

    if (cfg_.only_differences) {
        for (size_t r = effective_start_; r < effective_end_; ++r) {
            const DiffRow dr = compare_source_row(r);
            if (dr.has_diff) {
                diff_row_indices_.push_back(r);
            }
        }
        diffs_counted_ = true;
    }
}

size_t TabularDiff::display_row_count() const noexcept {
    if (cfg_.only_differences) {
        return diff_row_indices_.size();
    }
    return total_compared_rows_;
}

DiffRow TabularDiff::compare_display_row(size_t display_idx) {
    if (cfg_.only_differences) {
        if (display_idx >= diff_row_indices_.size()) return {};
        return compare_source_row(diff_row_indices_[display_idx]);
    }
    const size_t src_row = effective_start_ + display_idx;
    if (src_row >= effective_end_) return {};
    return compare_source_row(src_row);
}

SideBySideRow TabularDiff::compare_side_by_side_row(size_t display_idx) {
    SideBySideRow sbs;
    size_t src_row = 0;
    if (cfg_.only_differences) {
        if (display_idx >= diff_row_indices_.size()) return sbs;
        src_row = diff_row_indices_[display_idx];
    } else {
        src_row = effective_start_ + display_idx;
        if (src_row >= effective_end_) return sbs;
    }

    sbs.row_index = src_row;
    sbs.paired_diff = compare_source_row(src_row);

    const auto* row_a = idx_a_.read_row(src_row);
    const auto* row_b = idx_b_.read_row(src_row);
    const size_t na = idx_a_.column_count();
    const size_t nb = idx_b_.column_count();

    sbs.cells_a.resize(na);
    sbs.cells_b.resize(nb);
    sbs.status_a.assign(na, CellDiffStatus::Same);
    sbs.status_b.assign(nb, CellDiffStatus::Same);
    sbs.pair_idx_a.assign(na, -1);
    sbs.pair_idx_b.assign(nb, -1);

    if (row_a) {
        for (size_t i = 0; i < na && i < row_a->cells.size(); ++i) sbs.cells_a[i] = row_a->cells[i];
    }
    if (row_b) {
        for (size_t i = 0; i < nb && i < row_b->cells.size(); ++i) sbs.cells_b[i] = row_b->cells[i];
    }

    for (size_t p = 0; p < col_map_.size() && p < sbs.paired_diff.cells.size(); ++p) {
        const auto& m = col_map_[p];
        const auto st = sbs.paired_diff.cells[p].status;
        if (m.col_a >= 0 && static_cast<size_t>(m.col_a) < na) {
            sbs.pair_idx_a[static_cast<size_t>(m.col_a)] = static_cast<int>(p);
            sbs.status_a[static_cast<size_t>(m.col_a)] = st;
        }
        if (m.col_b >= 0 && static_cast<size_t>(m.col_b) < nb) {
            sbs.pair_idx_b[static_cast<size_t>(m.col_b)] = static_cast<int>(p);
            sbs.status_b[static_cast<size_t>(m.col_b)] = st;
        }
    }
    return sbs;
}

core::HoverInfo TabularDiff::describe_side_by_side_cell(
    const SideBySideRow& row, bool is_file_b, size_t col_idx) const {
    const auto& pidx_vec = is_file_b ? row.pair_idx_b : row.pair_idx_a;
    if (col_idx < pidx_vec.size() && pidx_vec[col_idx] >= 0) {
        return describe_cell(row.paired_diff, static_cast<size_t>(pidx_vec[col_idx]));
    }
    core::HoverInfo info;
    const auto& idx = is_file_b ? idx_b_ : idx_a_;
    const auto& cells = is_file_b ? row.cells_b : row.cells_a;
    const std::string col_name = (col_idx < idx.column_count())
        ? idx.headers()[col_idx]
        : ("Col #" + std::to_string(col_idx + 1));
    const std::string val = (col_idx < cells.size() && !cells[col_idx].empty()) ? cells[col_idx] : "(empty)";

    info.title = std::string(is_file_b ? "File B: " : "File A: ") + col_name + " (Unpaired)";
    info.subtitle = "Row #" + std::to_string(row.row_index + 1);
    info.details = "Value: " + val + "\n\nTip: Click a column header in File A, then File B to compare them.";
    return info;
}

DiffRow TabularDiff::compare_source_row(size_t src_row_idx) {
    DiffRow out;
    out.row_index = src_row_idx;
    out.cells.reserve(col_map_.size());

    const auto* row_a = idx_a_.read_row(src_row_idx);
    const auto* row_b = idx_b_.read_row(src_row_idx);

    for (const auto& m : col_map_) {
        DiffCell cell;
        cell.col_name = m.label;

        const bool has_a = row_a && m.col_a >= 0 && static_cast<size_t>(m.col_a) < row_a->cells.size();
        const bool has_b = row_b && m.col_b >= 0 && static_cast<size_t>(m.col_b) < row_b->cells.size();
        if (has_a) cell.val_a = row_a->cells[static_cast<size_t>(m.col_a)];
        if (has_b) cell.val_b = row_b->cells[static_cast<size_t>(m.col_b)];

        if (!has_a && !has_b) {
            cell.status = CellDiffStatus::Same;
        } else if (!has_a) {
            cell.status = CellDiffStatus::MissingInA;
            out.has_diff = true;
        } else if (!has_b) {
            cell.status = CellDiffStatus::MissingInB;
            out.has_diff = true;
        } else if (cell.val_a == cell.val_b) {
            cell.status = CellDiffStatus::Same;
        } else {
            double da = 0.0, db = 0.0;
            if (try_parse_double(cell.val_a, da) && try_parse_double(cell.val_b, db)) {
                cell.has_numeric_delta = true;
                cell.delta = db - da;
                if (std::fabs(cell.delta) <= cfg_.numeric_tolerance) {
                    cell.status = CellDiffStatus::Same;
                } else {
                    cell.status = CellDiffStatus::Modified;
                    out.has_diff = true;
                }
            } else {
                cell.status = CellDiffStatus::Modified;
                out.has_diff = true;
            }
        }
        out.cells.push_back(std::move(cell));
    }
    return out;
}

core::HoverInfo TabularDiff::describe_stats() const {
    core::HoverInfo info;
    info.title = "KDiff Comparison Summary";
    info.subtitle = idx_a_.path().filename().string() + "  vs  " + idx_b_.path().filename().string();

    std::ostringstream oss;
    oss << "File A:        " << idx_a_.path().filename().string()
        << " (" << idx_a_.row_count() << " rows, " << idx_a_.column_count() << " cols)\n"
        << "File B:        " << idx_b_.path().filename().string()
        << " (" << idx_b_.row_count() << " rows, " << idx_b_.column_count() << " cols)\n"
        << "Line Range:    #" << (effective_start_ + 1) << " .. #" << effective_end_
        << " (" << total_compared_rows_ << " rows)\n"
        << "Tolerance:     " << cfg_.numeric_tolerance << "\n";
    if (diffs_counted_) {
        oss << "Differing Rows: " << diff_row_indices_.size() << " / " << total_compared_rows_ << "\n";
    }
    oss << "\nCompared Columns (" << col_map_.size() << "):\n";
    for (size_t i = 0; i < col_map_.size(); ++i) {
        oss << "  [" << (i + 1) << "] " << col_map_[i].label << "\n";
    }
    info.details = oss.str();
    return info;
}

core::HoverInfo TabularDiff::describe_cell(const DiffRow& row, size_t col_pos) const {
    core::HoverInfo info;
    if (col_pos >= row.cells.size()) return info;
    const auto& c = row.cells[col_pos];

    const char* st_str = "SAME";
    info.color = core::ColorTag::Default;
    if (c.status == CellDiffStatus::Modified) {
        st_str = "DIFF";
        info.color = core::ColorTag::Warning;
    } else if (c.status == CellDiffStatus::MissingInA) {
        st_str = "MISSING IN A";
        info.color = core::ColorTag::Warning;
    } else if (c.status == CellDiffStatus::MissingInB) {
        st_str = "MISSING IN B";
        info.color = core::ColorTag::Warning;
    }

    info.title = c.col_name + " — " + st_str;
    info.subtitle = "Row #" + std::to_string(row.row_index + 1);

    std::ostringstream oss;
    oss << "File A: " << (c.val_a.empty() ? "(missing)" : c.val_a) << "\n"
        << "File B: " << (c.val_b.empty() ? "(missing)" : c.val_b);
    if (c.has_numeric_delta) {
        oss << "\nDelta (B - A): " << std::setprecision(9) << c.delta;
    }
    info.details = oss.str();
    return info;
}

} // namespace gnss::diff
