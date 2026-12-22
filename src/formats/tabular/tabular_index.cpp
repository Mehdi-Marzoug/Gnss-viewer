#include "formats/tabular/tabular_index.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string_view>

namespace gnss::tabular {

namespace {

std::string trim_sv(std::string_view sv) {
    size_t s = 0;
    while (s < sv.size() && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
    size_t e = sv.size();
    while (e > s && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    // Strip surrounding quotes if present
    if (e - s >= 2 && ((sv[s] == '"' && sv[e - 1] == '"') || (sv[s] == '\'' && sv[e - 1] == '\''))) {
        ++s;
        --e;
    }
    return std::string(sv.substr(s, e - s));
}

char detect_delimiter(std::string_view sample_line) noexcept {
    size_t commas = 0, semis = 0, tabs = 0;
    for (char c : sample_line) {
        if (c == ',') ++commas;
        else if (c == ';') ++semis;
        else if (c == '\t') ++tabs;
    }
    if (commas >= semis && commas >= tabs && commas > 0) return ',';
    if (semis >= commas && semis >= tabs && semis > 0) return ';';
    if (tabs > 0) return '\t';
    return ' '; // Whitespace-delimited (.dat / .txt)
}

std::vector<std::string> split_line(std::string_view line, char delim) {
    std::vector<std::string> out;
    if (delim == ' ') {
        size_t pos = 0;
        while (pos < line.size()) {
            while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) ++pos;
            if (pos >= line.size()) break;
            size_t end = pos;
            while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end]))) ++end;
            out.push_back(trim_sv(line.substr(pos, end - pos)));
            pos = end;
        }
        return out;
    }

    size_t pos = 0;
    bool in_quotes = false;
    size_t field_start = 0;
    for (; pos < line.size(); ++pos) {
        if (line[pos] == '"') {
            in_quotes = !in_quotes;
        } else if (line[pos] == delim && !in_quotes) {
            out.push_back(trim_sv(line.substr(field_start, pos - field_start)));
            field_start = pos + 1;
        }
    }
    out.push_back(trim_sv(line.substr(field_start)));
    return out;
}

bool is_nan_or_inf_str(std::string_view s) noexcept {
    if (s.empty()) return false;
    std::string lower;
    lower.reserve(s.size());
    for (char c : s) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return lower == "nan" || lower == "-nan" || lower == "inf" || lower == "-inf" || lower == "+inf" || lower == "infinity";
}

bool iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace

TabularIndex::TabularIndex(size_t cache_capacity) : cache_(cache_capacity) {}

std::string TabularIndex::delimiter_name() const {
    switch (delimiter_) {
        case ',':  return "Comma (,)";
        case ';':  return "Semicolon (;)";
        case '\t': return "Tab (\\t)";
        default:   return "Whitespace";
    }
}

int TabularIndex::find_column(const std::string& name_or_1based_idx) const {
    for (size_t i = 0; i < headers_.size(); ++i) {
        if (iequals(headers_[i], name_or_1based_idx)) {
            return static_cast<int>(i);
        }
    }
    char* end = nullptr;
    const long idx = std::strtol(name_or_1based_idx.c_str(), &end, 10);
    if (end != name_or_1based_idx.c_str() && *end == '\0' && idx >= 1 &&
        static_cast<size_t>(idx) <= headers_.size()) {
        return static_cast<int>(idx - 1);
    }
    return -1;
}

bool TabularIndex::open_and_index(
    const std::filesystem::path& path,
    const std::function<void(uint64_t, uint64_t)>& progress_cb,
    const std::atomic<bool>* cancel_flag,
    std::string* error_out) {
    headers_.clear();
    stride_offsets_.clear();
    cache_.clear();
    total_rows_ = 0;
    data_start_offset_ = 0;

    if (!reader_.open(path, error_out)) {
        return false;
    }
    if (reader_.size() == 0) {
        if (error_out) *error_out = "File is empty";
        return false;
    }

    // 1) Inspect the first 64 KB to detect comment lines, header row, and delimiter.
    const std::string head = reader_.read_string(0, 65536);
    size_t pos = 0;
    std::string last_comment_header;
    bool got_header = false;

    while (pos < head.size()) {
        size_t nl = head.find('\n', pos);
        const size_t line_end = (nl == std::string::npos) ? head.size() : nl;
        std::string_view line(head.data() + pos, line_end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t next_pos = (nl == std::string::npos) ? head.size() : nl + 1;

        const std::string trimmed = trim_sv(line);
        if (trimmed.empty()) {
            pos = next_pos;
            continue;
        }
        if (trimmed[0] == '#' || trimmed[0] == '%') {
            // Remember the last comment line in case the header is commented (common in .dat/.txt)
            std::string_view stripped(trimmed);
            while (!stripped.empty() && (stripped[0] == '#' || stripped[0] == '%' || stripped[0] == ' ')) {
                stripped.remove_prefix(1);
            }
            if (!stripped.empty()) {
                last_comment_header = std::string(stripped);
            }
            pos = next_pos;
            continue;
        }

        // First non-comment, non-blank line:
        // If we saw a commented header AND this line starts with a number/sign, treat comment as header!
        const bool starts_numeric =
            std::isdigit(static_cast<unsigned char>(trimmed[0])) ||
            trimmed[0] == '-' || trimmed[0] == '+' || trimmed[0] == '.';
        if (!last_comment_header.empty() && starts_numeric) {
            delimiter_ = detect_delimiter(line);
            headers_ = split_line(last_comment_header, delimiter_);
            data_start_offset_ = pos;
            got_header = true;
        } else {
            delimiter_ = detect_delimiter(line);
            headers_ = split_line(line, delimiter_);
            data_start_offset_ = next_pos;
            got_header = true;
        }
        break;
    }

    if (!got_header || headers_.empty()) {
        if (error_out) *error_out = "Could not detect header row";
        return false;
    }

    // 2) Ultra-fast memchr newline scan across the entire file in 512 KB chunks.
    constexpr size_t kChunkSize = 512 * 1024;
    const uint64_t total_size = reader_.size();
    size_t row_idx = 0;

    if (data_start_offset_ < total_size) {
        stride_offsets_.push_back(data_start_offset_);
    }

    const bool ok = reader_.stream_chunks(
        data_start_offset_,
        kChunkSize,
        [&](std::span<const char> chunk, uint64_t chunk_offset) -> bool {
            if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
                return false;
            }
            size_t p = 0;
            while (p < chunk.size()) {
                const char* nl = static_cast<const char*>(
                    std::memchr(chunk.data() + p, '\n', chunk.size() - p));
                if (!nl) break;
                const size_t next_p = static_cast<size_t>(nl - chunk.data()) + 1;
                ++row_idx;
                const uint64_t next_row_off = chunk_offset + next_p;
                if (row_idx % kLineStride == 0 && next_row_off < total_size) {
                    stride_offsets_.push_back(next_row_off);
                }
                p = next_p;
            }
            if (progress_cb) {
                progress_cb(chunk_offset + chunk.size(), total_size);
            }
            return true;
        });

    // If the file doesn't end with a trailing '\n', count the final line.
    if (total_size > data_start_offset_) {
        char last_ch = '\n';
        if (reader_.read_at(total_size - 1, std::span<char>(&last_ch, 1)) == 1 && last_ch != '\n') {
            ++row_idx;
        }
    }
    total_rows_ = row_idx;

    if (!ok && cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
        if (error_out) *error_out = "Indexing cancelled";
        return false;
    }
    return true;
}

const ParsedTabularRow* TabularIndex::read_row(size_t row_idx) {
    if (row_idx >= total_rows_ || stride_offsets_.empty()) {
        return nullptr;
    }
    if (auto* cached = cache_.get(row_idx)) {
        return cached;
    }

    const size_t block_idx = row_idx / kLineStride;
    if (block_idx >= stride_offsets_.size()) return nullptr;
    size_t skip = row_idx % kLineStride;

    uint64_t cur_off = stride_offsets_[block_idx];
    const uint64_t file_sz = reader_.size();
    constexpr size_t kStepBuf = 65536;
    std::string buf(kStepBuf, '\0');

    // Step forward `skip` newlines from the nearest sparse checkpoint
    while (skip > 0 && cur_off < file_sz) {
        const size_t got = reader_.read_at(cur_off, buf);
        if (got == 0) return nullptr;
        size_t p = 0;
        while (skip > 0 && p < got) {
            const char* nl = static_cast<const char*>(std::memchr(buf.data() + p, '\n', got - p));
            if (!nl) {
                cur_off += got;
                break;
            }
            p = static_cast<size_t>(nl - buf.data()) + 1;
            --skip;
            if (skip == 0) {
                cur_off += p;
            }
        }
    }

    // Read the target line starting at cur_off (handles arbitrarily long lines)
    std::string line;
    uint64_t read_off = cur_off;
    while (read_off < file_sz) {
        const size_t got = reader_.read_at(read_off, std::span<char>(buf.data(), 4096));
        if (got == 0) break;
        const char* nl = static_cast<const char*>(std::memchr(buf.data(), '\n', got));
        if (nl) {
            line.append(buf.data(), static_cast<size_t>(nl - buf.data()));
            break;
        }
        line.append(buf.data(), got);
        read_off += got;
        if (line.size() > 1024 * 1024) break; // safety cap for corrupt single line
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }

    ParsedTabularRow row;
    row.row_index = row_idx;
    row.byte_offset = cur_off;
    row.cells = split_line(line, delimiter_);
    return &cache_.put(row_idx, std::move(row));
}

core::HoverInfo TabularIndex::describe_stats() const {
    core::HoverInfo info;
    info.title = "Tabular Dataset Statistics";
    info.subtitle = reader_.path().filename().string() + " • " + delimiter_name();

    std::ostringstream oss;
    oss << "Rows:        " << total_rows_ << "\n"
        << "Columns:     " << headers_.size() << "\n"
        << "Delimiter:   " << delimiter_name() << "\n"
        << "File Size:   " << reader_.size() << " bytes\n"
        << "Index Marks: " << stride_offsets_.size() << " (stride " << kLineStride << ")\n\n"
        << "Columns:\n";
    for (size_t i = 0; i < headers_.size(); ++i) {
        oss << "  [" << (i + 1) << "] " << headers_[i] << "\n";
    }
    info.details = oss.str();
    return info;
}

core::HoverInfo TabularIndex::describe_cell(const ParsedTabularRow& row, size_t col_idx) const {
    core::HoverInfo info;
    const std::string col_name = (col_idx < headers_.size())
        ? headers_[col_idx]
        : ("Col #" + std::to_string(col_idx + 1));
    const std::string val = (col_idx < row.cells.size()) ? row.cells[col_idx] : "(empty)";

    info.title = col_name;
    info.subtitle = "Row #" + std::to_string(row.row_index + 1) + " • Column #" + std::to_string(col_idx + 1);
    info.color = is_nan_or_inf_str(val) ? core::ColorTag::Warning : core::ColorTag::Default;

    std::ostringstream oss;
    oss << "Value:       " << val << "\n"
        << "Header:      " << col_name << "\n"
        << "Row Index:   " << (row.row_index + 1) << " / " << total_rows_ << "\n"
        << "Byte Offset: " << row.byte_offset;
    info.details = oss.str();
    return info;
}

} // namespace gnss::tabular
