#include "formats/rinex/rinex_obs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <set>
#include <sstream>

namespace gnss::rinex {

namespace {

bool parse_epoch_header_line(
    std::string_view line,
    int64_t& timestamp_ns,
    uint8_t& flag,
    uint16_t& sat_count,
    std::string* formatted_ts = nullptr) {
    // RINEX 3/4 epoch header starts with "> YYYY MM DD HH MM SS.sssssss  F NN"
    if (line.size() < 35 || line[0] != '>') {
        return false;
    }
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
    double second = 0.0;
    int fl = 0, nsat = 0;

    // Copy small fixed prefix for sscanf safety.
    char buf[64]{};
    const size_t n = std::min<size_t>(line.size(), sizeof(buf) - 1);
    std::memcpy(buf, line.data(), n);

    const int matched = std::sscanf(
        buf + 1, "%d %d %d %d %d %lf %d %d",
        &year, &month, &day, &hour, &minute, &second, &fl, &nsat);
    if (matched < 8) {
        return false;
    }

    timestamp_ns = calendar_to_unix_ns(year, month, day, hour, minute, second);
    flag = static_cast<uint8_t>(fl);
    sat_count = static_cast<uint16_t>(std::max(0, nsat));

    if (formatted_ts) {
        char ts_buf[40]{};
        std::snprintf(
            ts_buf, sizeof(ts_buf), "%04d-%02d-%02d %02d:%02d:%010.7f",
            year, month, day, hour, minute, second);
        *formatted_ts = ts_buf;
    }
    return true;
}

bool parse_double_field(std::string_view sv, double& out) {
    size_t s = 0;
    while (s < sv.size() && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
    if (s == sv.size()) return false;
    char buf[32]{};
    const size_t len = std::min<size_t>(sv.size() - s, sizeof(buf) - 1);
    std::memcpy(buf, sv.data() + s, len);
    char* end = nullptr;
    out = std::strtod(buf, &end);
    return end != buf;
}

uint8_t parse_digit_flag(char c) noexcept {
    if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
    return 0;
}

} // namespace

RinexObsIndex::RinexObsIndex(size_t cache_capacity)
    : cache_(cache_capacity) {}

bool RinexObsIndex::open_and_index(
    const std::filesystem::path& path,
    const std::function<void(uint64_t, uint64_t)>& progress_cb,
    const std::atomic<bool>* cancel_flag,
    std::string* error_out) {
    epochs_.clear();
    stats_ = RinexObsStats{};
    cache_.clear();

    if (!reader_.open(path, error_out)) {
        return false;
    }
    if (!RinexHeader::parse(reader_, header_, error_out)) {
        return false;
    }

    constexpr size_t kChunkSize = 512 * 1024; // 512 KB streaming chunks
    std::string carry;
    uint64_t carry_offset = header_.data_start_offset;
    const uint64_t total_size = reader_.size();
    std::set<std::string> sat_set;
    std::string last_ts_str;

    const bool ok = reader_.stream_chunks(
        header_.data_start_offset,
        kChunkSize,
        [&](std::span<const char> chunk, uint64_t chunk_offset) -> bool {
            if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
                return false;
            }

            size_t pos = 0;
            while (pos < chunk.size()) {
                const char* nl = static_cast<const char*>(
                    std::memchr(chunk.data() + pos, '\n', chunk.size() - pos));
                if (!nl) {
                    if (carry.empty()) {
                        carry_offset = chunk_offset + pos;
                    }
                    carry.append(chunk.data() + pos, chunk.size() - pos);
                    break;
                }

                const size_t seg_len = static_cast<size_t>(nl - (chunk.data() + pos));
                uint64_t line_offset = chunk_offset + pos;
                std::string_view line_view;
                std::string assembled;

                if (!carry.empty()) {
                    line_offset = carry_offset;
                    assembled = std::move(carry);
                    carry.clear();
                    assembled.append(chunk.data() + pos, seg_len);
                    line_view = assembled;
                } else {
                    line_view = std::string_view(chunk.data() + pos, seg_len);
                }

                pos += seg_len + 1;

                if (!line_view.empty() && line_view[0] == '>') {
                    int64_t ts_ns = 0;
                    uint8_t flag = 0;
                    uint16_t sat_count = 0;
                    std::string ts_str;
                    if (parse_epoch_header_line(line_view, ts_ns, flag, sat_count, &ts_str)) {
                        if (epochs_.empty()) {
                            stats_.first_epoch_str = ts_str;
                        }
                        last_ts_str = std::move(ts_str);
                        if (!epochs_.empty()) {
                            epochs_.back().byte_length =
                                static_cast<uint32_t>(line_offset - epochs_.back().byte_offset);
                        }
                        epochs_.push_back(EpochEntry{
                            .timestamp_ns = ts_ns,
                            .byte_offset = line_offset,
                            .byte_length = 0,
                            .sat_count = sat_count,
                            .flag = flag,
                        });
                    }
                } else if (line_view.size() >= 3 && !epochs_.empty()) {
                    const char sys = line_view[0];
                    if ((sys == 'G' || sys == 'R' || sys == 'E' || sys == 'C' ||
                         sys == 'J' || sys == 'S' || sys == 'I') &&
                        (std::isdigit(static_cast<unsigned char>(line_view[1])) || line_view[1] == ' ') &&
                        std::isdigit(static_cast<unsigned char>(line_view[2]))) {
                        sat_set.emplace(line_view.substr(0, 3));
                    }
                }
            }

            if (progress_cb) {
                progress_cb(chunk_offset + chunk.size(), total_size);
            }
            return true;
        });

    if (!epochs_.empty()) {
        epochs_.back().byte_length =
            static_cast<uint32_t>(total_size - epochs_.back().byte_offset);
        stats_.last_epoch_str = std::move(last_ts_str);
    }

    stats_.satellites.assign(sat_set.begin(), sat_set.end());

    // Determine sampling rate (header INTERVAL or minimum positive epoch delta)
    double rate = header_.interval_sec;
    if (rate <= 0.0 && epochs_.size() >= 2) {
        int64_t min_dt_ns = 0;
        const size_t sample_lim = std::min<size_t>(epochs_.size(), 200);
        for (size_t i = 1; i < sample_lim; ++i) {
            const int64_t dt = epochs_[i].timestamp_ns - epochs_[i - 1].timestamp_ns;
            if (dt > 0 && (min_dt_ns == 0 || dt < min_dt_ns)) {
                min_dt_ns = dt;
            }
        }
        if (min_dt_ns > 0) {
            rate = static_cast<double>(min_dt_ns) * 1e-9;
        }
    }
    stats_.sampling_rate_sec = rate;

    if (rate > 0.0 && epochs_.size() >= 2) {
        const double rate_ns = rate * 1e9;
        for (size_t i = 1; i < epochs_.size(); ++i) {
            const double dt = static_cast<double>(epochs_[i].timestamp_ns - epochs_[i - 1].timestamp_ns);
            if (dt > rate_ns * 1.5) {
                const auto missed = static_cast<size_t>(std::llround(dt / rate_ns)) - 1;
                if (missed > 0) {
                    stats_.missing_epochs += missed;
                    ++stats_.gap_count;
                }
            }
        }
    }

    if (!ok && cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
        if (error_out) *error_out = "Indexing cancelled";
        return false;
    }
    return true;
}

core::HoverInfo RinexObsIndex::describe_stats() const {
    core::HoverInfo info;
    info.title = "RINEX Observation Statistics";
    info.subtitle = (header_.marker_name.empty() ? "Station" : header_.marker_name)
                  + " • RINEX v" + std::to_string(header_.version).substr(0, 4);
    info.color = (stats_.missing_epochs > 0) ? core::ColorTag::Warning : core::ColorTag::Default;

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3)
        << "First Epoch:    " << stats_.first_epoch_str << "\n"
        << "Last Epoch:     " << stats_.last_epoch_str << "\n"
        << "Total Epochs:   " << epochs_.size() << "\n"
        << "Sampling Rate:  " << stats_.sampling_rate_sec << " s\n"
        << "Missing Epochs: " << stats_.missing_epochs
        << " (" << stats_.gap_count << " gaps)\n"
        << "Satellites (" << stats_.satellites.size() << "):\n";

    for (size_t i = 0; i < stats_.satellites.size(); ++i) {
        if (i > 0) oss << ((i % 8 == 0) ? "\n" : " ");
        oss << stats_.satellites[i];
    }
    info.details = oss.str();
    return info;
}

std::pair<size_t, size_t> RinexObsIndex::find_time_range(
    int64_t start_ns, int64_t end_ns) const noexcept {
    auto it_begin = std::lower_bound(
        epochs_.begin(), epochs_.end(), start_ns,
        [](const EpochEntry& e, int64_t t) { return e.timestamp_ns < t; });
    auto it_end = std::upper_bound(
        it_begin, epochs_.end(), end_ns,
        [](int64_t t, const EpochEntry& e) { return t < e.timestamp_ns; });
    return {
        static_cast<size_t>(it_begin - epochs_.begin()),
        static_cast<size_t>(it_end - epochs_.begin()),
    };
}

const ParsedEpoch* RinexObsIndex::read_epoch(size_t epoch_idx) {
    if (epoch_idx >= epochs_.size()) {
        return nullptr;
    }
    if (auto* cached = cache_.get(epoch_idx)) {
        return cached;
    }

    const EpochEntry& entry = epochs_[epoch_idx];
    const std::string raw = reader_.read_string(entry.byte_offset, entry.byte_length);

    ParsedEpoch parsed;
    parsed.index = epoch_idx;
    parsed.entry = entry;
    parsed.satellites.reserve(entry.sat_count);

    size_t pos = 0;
    bool first_line = true;
    while (pos < raw.size()) {
        size_t nl = raw.find('\n', pos);
        if (nl == std::string::npos) nl = raw.size();
        std::string_view line(raw.data() + pos, nl - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        pos = (nl < raw.size()) ? nl + 1 : raw.size();

        if (first_line) {
            first_line = false;
            int64_t ts_ns = 0;
            uint8_t flag = 0;
            uint16_t sat_count = 0;
            parse_epoch_header_line(line, ts_ns, flag, sat_count, &parsed.timestamp_str);
            continue;
        }

        if (line.size() < 3) continue;

        ParsedSatRow row;
        row.sys = line[0];
        row.sat_id = std::string(line.substr(0, 3));
        row.prn = static_cast<uint8_t>(std::atoi(row.sat_id.c_str() + 1));

        auto it_types = header_.sys_obs_types.find(row.sys);
        const size_t num_obs = (it_types != header_.sys_obs_types.end()) ? it_types->second.size() : 0;
        row.values.resize(num_obs);

        // Each RINEX 3/4 observable slot is 16 chars: 14-char F14.3 value + 1 LLI + 1 SSI.
        for (size_t i = 0; i < num_obs; ++i) {
            const size_t slot_start = 3 + i * 16;
            if (slot_start >= line.size()) break;

            const size_t val_len = std::min<size_t>(14, line.size() - slot_start);
            double val = 0.0;
            if (parse_double_field(line.substr(slot_start, val_len), val)) {
                row.values[i].value = val;
                row.values[i].present = true;
            }
            if (slot_start + 14 < line.size()) {
                row.values[i].lli = parse_digit_flag(line[slot_start + 14]);
            }
            if (slot_start + 15 < line.size()) {
                row.values[i].ssi = parse_digit_flag(line[slot_start + 15]);
            }
        }

        parsed.satellites.push_back(std::move(row));
    }

    return &cache_.put(epoch_idx, std::move(parsed));
}

core::HoverInfo RinexObsIndex::describe_epoch(size_t epoch_idx) const {
    core::HoverInfo info;
    if (epoch_idx >= epochs_.size()) return info;

    const EpochEntry& e = epochs_[epoch_idx];
    const GpsTime gpst = unix_ns_to_gps_time(e.timestamp_ns);

    info.title = "Epoch #" + std::to_string(epoch_idx + 1) + " / " + std::to_string(epochs_.size());
    info.subtitle = std::string("Flag: ") + std::string(describe_epoch_flag(e.flag));
    info.color = (e.flag == 0) ? core::ColorTag::Default : core::ColorTag::Warning;

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3)
        << "GPS Week:    " << gpst.week << "\n"
        << "GPS TOW:     " << gpst.tow_sec << " s\n"
        << "Satellites:  " << e.sat_count << "\n"
        << "Byte Offset: " << e.byte_offset << " (" << e.byte_length << " bytes)";
    info.details = oss.str();
    return info;
}

core::HoverInfo RinexObsIndex::describe_observable(
    const ParsedEpoch& epoch, size_t sat_idx, size_t slot_idx) const {
    core::HoverInfo info;
    if (sat_idx >= epoch.satellites.size()) return info;
    const ParsedSatRow& sat = epoch.satellites[sat_idx];

    auto it = header_.sys_obs_types.find(sat.sys);
    if (it == header_.sys_obs_types.end() || slot_idx >= it->second.size()) {
        return info;
    }

    const std::string& code = it->second[slot_idx];
    const ObsMetadata meta = decode_observable(sat.sys, code);

    info.title = code + " — " + std::string(constellation_name(sat.sys)) + " " + meta.type_name;
    info.subtitle = "Satellite " + sat.sat_id + " • Epoch #" + std::to_string(epoch.index + 1)
                  + " (" + epoch.timestamp_str + ")";
    info.color = meta.color;

    std::ostringstream oss;
    oss << "Band:     " << meta.band_name << "\n";
    if (!meta.tracking.empty()) {
        oss << "Tracking: " << meta.tracking << "\n";
    }
    if (slot_idx < sat.values.size() && sat.values[slot_idx].present) {
        const auto& v = sat.values[slot_idx];
        oss << std::fixed << std::setprecision(3)
            << "Value:    " << v.value << (meta.units.empty() ? "" : " " + meta.units) << "\n"
            << "LLI:      " << describe_lli(v.lli) << "\n"
            << "SSI:      " << describe_ssi(v.ssi);
        if (v.lli != 0) {
            info.color = core::ColorTag::Warning;
        }
    } else {
        oss << "Value:    (empty / not observed)";
        info.color = core::ColorTag::Muted;
    }
    info.details = oss.str();
    return info;
}

} // namespace gnss::rinex
