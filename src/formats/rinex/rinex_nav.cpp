#include "formats/rinex/rinex_nav.hpp"
#include "formats/rinex/obs_metadata.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <set>
#include <sstream>
#include <string_view>

namespace gnss::rinex {

namespace {

bool is_nav_sys(char c) noexcept {
    return c == 'G' || c == 'R' || c == 'E' || c == 'C' || c == 'J' || c == 'S' || c == 'I';
}

bool parse_fortran_double(std::string_view sv, double& out) noexcept {
    size_t s = 0;
    while (s < sv.size() && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
    if (s == sv.size()) return false;

    char buf[40]{};
    const size_t len = std::min<size_t>(sv.size() - s, sizeof(buf) - 1);
    for (size_t i = 0; i < len; ++i) {
        char c = sv[s + i];
        if (c == 'D' || c == 'd') c = 'E';
        buf[i] = c;
    }
    char* end = nullptr;
    out = std::strtod(buf, &end);
    return end != buf;
}

bool parse_nav_epoch_line(
    std::string_view line,
    char& sys,
    uint8_t& prn,
    std::string& sat_id,
    int64_t& toc_ns,
    std::string* toc_str = nullptr) {
    // RINEX 3/4 Nav record header: "G01 2026 01 15 00 00 00  1.23D-04 ..."
    if (line.size() < 23 || !is_nav_sys(line[0])) return false;
    if (!(std::isdigit(static_cast<unsigned char>(line[1])) || line[1] == ' ')) return false;
    if (!std::isdigit(static_cast<unsigned char>(line[2]))) return false;
    if (line[3] != ' ') return false;

    char buf[40]{};
    const size_t n = std::min<size_t>(line.size(), 26);
    std::memcpy(buf, line.data(), n);

    int y = 0, mo = 0, d = 0, h = 0, mi = 0;
    double sec = 0.0;
    if (std::sscanf(buf + 3, "%d %d %d %d %d %lf", &y, &mo, &d, &h, &mi, &sec) < 6) {
        return false;
    }
    if (y < 1980 || y > 2100 || mo < 1 || mo > 12 || d < 1 || d > 31) {
        return false;
    }

    sys = line[0];
    sat_id = std::string(line.substr(0, 3));
    if (sat_id[1] == ' ') sat_id[1] = '0';
    prn = static_cast<uint8_t>(std::atoi(sat_id.c_str() + 1));
    toc_ns = calendar_to_unix_ns(y, mo, d, h, mi, sec);

    if (toc_str) {
        char tb[32]{};
        std::snprintf(tb, sizeof(tb), "%04d-%02d-%02d %02d:%02d:%02d",
                      y, mo, d, h, mi, static_cast<int>(sec));
        *toc_str = tb;
    }
    return true;
}

struct ParamSpec {
    const char* name;
    const char* desc;
    const char* units;
    bool is_health;
};

const ParamSpec kKeplerSpecs[31] = {
    // Line 0 (clock)
    {"af0",   "SV Clock Bias",                     "s",      false},
    {"af1",   "SV Clock Drift",                    "s/s",    false},
    {"af2",   "SV Clock Drift Rate",               "s/s²",   false},
    // Orbit 1
    {"IODE",  "Issue of Data, Ephemeris",          "",       false},
    {"Crs",   "Sine Harmonic Corr. to Orbit Rad.", "m",      false},
    {"dn",    "Mean Motion Difference",            "rad/s",  false},
    {"M0",    "Mean Anomaly at Ref. Time",         "rad",    false},
    // Orbit 2
    {"Cuc",   "Cosine Harmonic Corr. to Lat.",     "rad",    false},
    {"e",     "Orbital Eccentricity",              "",       false},
    {"Cus",   "Sine Harmonic Corr. to Lat.",       "rad",    false},
    {"sqrtA", "Square Root of Semi-Major Axis",    "m^1/2",  false},
    // Orbit 3
    {"Toe",   "Time of Ephemeris (Sec of Week)",   "s",      false},
    {"Cic",   "Cosine Harmonic Corr. to Incl.",    "rad",    false},
    {"Omega0","Longitude of Ascending Node",       "rad",    false},
    {"Cis",   "Sine Harmonic Corr. to Incl.",      "rad",    false},
    // Orbit 4
    {"i0",    "Inclination Angle at Ref. Time",    "rad",    false},
    {"Crc",   "Cosine Harmonic Corr. to Rad.",     "m",      false},
    {"omega", "Argument of Perigee",               "rad",    false},
    {"OmegaDot","Rate of Right Ascension",         "rad/s",  false},
    // Orbit 5
    {"IDOT",  "Rate of Inclination Angle",         "rad/s",  false},
    {"CodesL2","Codes on L2 / Data Sources",       "",       false},
    {"Week",  "GNSS Week Number",                  "wk",     false},
    {"L2P",   "L2 P Data Flag",                    "",       false},
    // Orbit 6
    {"URA",   "SV Accuracy / SISA",                "m",      false},
    {"Health","SV Health Status (0 = Healthy)",    "",       true},
    {"TGD",   "Total Group Delay / BGD",           "s",      false},
    {"IODC",  "Issue of Data, Clock",              "",       false},
    // Orbit 7
    {"TxTime","Transmission Time of Message",      "s",      false},
    {"FitInt","Fit Interval",                      "h",      false},
    {"Spare1","Spare Field",                       "",       false},
    {"Spare2","Spare Field",                       "",       false},
};

const ParamSpec kStateVecSpecs[15] = {
    // Line 0 (clock)
    {"-TauN",  "SV Clock Bias",                    "s",      false},
    {"GammaN", "Relative Frequency Bias",          "",       false},
    {"MsgTime","Message Frame Time (UTC)",         "s",      false},
    // Orbit 1
    {"X",      "Satellite ECEF X Position",        "km",     false},
    {"Vx",     "Satellite ECEF X Velocity",        "km/s",   false},
    {"Ax",     "Satellite ECEF X Acceleration",    "km/s²",  false},
    {"Health", "SV Health (0 = OK)",               "",       true},
    // Orbit 2
    {"Y",      "Satellite ECEF Y Position",        "km",     false},
    {"Vy",     "Satellite ECEF Y Velocity",        "km/s",   false},
    {"Ay",     "Satellite ECEF Y Acceleration",    "km/s²",  false},
    {"FreqNum","Frequency Channel / URA",          "",       false},
    // Orbit 3
    {"Z",      "Satellite ECEF Z Position",        "km",     false},
    {"Vz",     "Satellite ECEF Z Velocity",        "km/s",   false},
    {"Az",     "Satellite ECEF Z Acceleration",    "km/s²",  false},
    {"Age",    "Age of Operation Info",            "days",   false},
};

} // namespace

RinexNavIndex::RinexNavIndex(size_t cache_capacity) : cache_(cache_capacity) {}

bool RinexNavIndex::open_and_index(
    const std::filesystem::path& path,
    const std::function<void(uint64_t, uint64_t)>& progress_cb,
    const std::atomic<bool>* cancel_flag,
    std::string* error_out) {
    entries_.clear();
    stats_ = RinexNavStats{};
    cache_.clear();
    data_start_offset_ = 0;

    if (!reader_.open(path, error_out)) {
        return false;
    }

    // 1) Parse header up to END OF HEADER
    constexpr size_t kHdrChunk = 65536;
    std::string carry;
    bool found_end = false;

    reader_.stream_chunks(0, kHdrChunk, [&](std::span<const char> chunk, uint64_t off) -> bool {
        size_t pos = 0;
        while (pos < chunk.size()) {
            const char* nl = static_cast<const char*>(std::memchr(chunk.data() + pos, '\n', chunk.size() - pos));
            if (!nl) {
                carry.append(chunk.data() + pos, chunk.size() - pos);
                break;
            }
            const size_t seg = static_cast<size_t>(nl - (chunk.data() + pos));
            std::string line = carry;
            line.append(chunk.data() + pos, seg);
            carry.clear();
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const uint64_t next_off = off + pos + seg + 1;
            pos += seg + 1;

            std::string_view label;
            if (line.size() >= 60) label = std::string_view(line).substr(60);

            if (label.find("END OF HEADER") != std::string_view::npos) {
                data_start_offset_ = next_off;
                found_end = true;
                return false;
            }
            if (label.find("RINEX VERSION / TYPE") != std::string_view::npos && line.size() >= 9) {
                stats_.version = std::strtod(line.substr(0, 9).c_str(), nullptr);
            } else if (label.find("IONOSPHERIC CORR") != std::string_view::npos) {
                stats_.iono_corr_lines.push_back(line.substr(0, std::min<size_t>(60, line.size())));
            }
        }
        return true;
    });

    if (!found_end) {
        if (error_out) *error_out = "END OF HEADER not found in RINEX Navigation file";
        return false;
    }

    // 2) Stream-index all navigation ephemeris records
    constexpr size_t kChunkSize = 512 * 1024;
    carry.clear();
    uint64_t carry_off = data_start_offset_;
    const uint64_t total_size = reader_.size();
    std::set<std::string> sat_set;
    std::string last_toc;

    const bool ok = reader_.stream_chunks(
        data_start_offset_,
        kChunkSize,
        [&](std::span<const char> chunk, uint64_t chunk_offset) -> bool {
            if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) return false;
            size_t pos = 0;
            while (pos < chunk.size()) {
                const char* nl = static_cast<const char*>(std::memchr(chunk.data() + pos, '\n', chunk.size() - pos));
                if (!nl) {
                    if (carry.empty()) carry_off = chunk_offset + pos;
                    carry.append(chunk.data() + pos, chunk.size() - pos);
                    break;
                }
                const size_t seg = static_cast<size_t>(nl - (chunk.data() + pos));
                uint64_t line_off = chunk_offset + pos;
                std::string_view lv;
                std::string assembled;
                if (!carry.empty()) {
                    line_off = carry_off;
                    assembled = std::move(carry);
                    carry.clear();
                    assembled.append(chunk.data() + pos, seg);
                    lv = assembled;
                } else {
                    lv = std::string_view(chunk.data() + pos, seg);
                }
                pos += seg + 1;

                char sys = '\0';
                uint8_t prn = 0;
                std::string sat_id;
                int64_t toc_ns = 0;
                std::string toc_str;
                if (parse_nav_epoch_line(lv, sys, prn, sat_id, toc_ns, &toc_str)) {
                    if (entries_.empty()) stats_.first_toc_str = toc_str;
                    last_toc = std::move(toc_str);
                    sat_set.insert(sat_id);

                    if (!entries_.empty()) {
                        entries_.back().byte_length =
                            static_cast<uint32_t>(line_off - entries_.back().byte_offset);
                    }
                    entries_.push_back(NavEntry{
                        .toc_ns = toc_ns,
                        .byte_offset = line_off,
                        .byte_length = 0,
                        .sys = sys,
                        .prn = prn,
                        .sat_id = std::move(sat_id),
                    });
                }
            }
            if (progress_cb) progress_cb(chunk_offset + chunk.size(), total_size);
            return true;
        });

    if (!entries_.empty()) {
        entries_.back().byte_length =
            static_cast<uint32_t>(total_size - entries_.back().byte_offset);
        stats_.last_toc_str = std::move(last_toc);
    }
    stats_.satellites.assign(sat_set.begin(), sat_set.end());

    if (!ok && cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
        if (error_out) *error_out = "Indexing cancelled";
        return false;
    }
    return true;
}

std::pair<size_t, size_t> RinexNavIndex::find_time_range(
    int64_t start_ns, int64_t end_ns) const noexcept {
    // Nav files may not be strictly monotonic across satellites, so scan bounds safely.
    size_t first = entries_.size();
    size_t last = 0;
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].toc_ns >= start_ns && entries_[i].toc_ns <= end_ns) {
            if (first == entries_.size()) first = i;
            last = i + 1;
        }
    }
    if (first == entries_.size()) return {0, 0};
    return {first, last};
}

const ParsedNavRecord* RinexNavIndex::read_record(size_t idx) {
    if (idx >= entries_.size()) return nullptr;
    if (auto* cached = cache_.get(idx)) return cached;

    const NavEntry& e = entries_[idx];
    const std::string raw = reader_.read_string(e.byte_offset, e.byte_length);

    ParsedNavRecord rec;
    rec.index = idx;
    rec.entry = e;

    const bool is_state_vec = (e.sys == 'R' || e.sys == 'S');
    const ParamSpec* specs = is_state_vec ? kStateVecSpecs : kKeplerSpecs;
    const size_t max_params = is_state_vec ? 15 : 29;

    std::vector<std::string_view> lines;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = raw.find('\n', pos);
        if (nl == std::string::npos) nl = raw.size();
        std::string_view lv(raw.data() + pos, nl - pos);
        if (!lv.empty() && lv.back() == '\r') lv.remove_suffix(1);
        lines.push_back(lv);
        pos = (nl < raw.size()) ? nl + 1 : raw.size();
    }

    if (!lines.empty()) {
        char sys = '\0';
        uint8_t prn = 0;
        std::string sid;
        int64_t toc = 0;
        parse_nav_epoch_line(lines[0], sys, prn, sid, toc, &rec.toc_str);
    }

    size_t p_idx = 0;
    // Line 0 has 3 clock fields starting at col 23 (19 chars each)
    if (!lines.empty()) {
        for (int f = 0; f < 3 && p_idx < max_params; ++f, ++p_idx) {
            NavParam p;
            p.name = specs[p_idx].name;
            p.description = specs[p_idx].desc;
            p.units = specs[p_idx].units;
            const size_t start = 23 + static_cast<size_t>(f) * 19;
            if (start < lines[0].size()) {
                p.present = parse_fortran_double(
                    lines[0].substr(start, std::min<size_t>(19, lines[0].size() - start)), p.value);
            }
            rec.params.push_back(std::move(p));
        }
    }

    // Subsequent broadcast orbit lines have 4 fields starting at col 4 (19 chars each)
    for (size_t li = 1; li < lines.size() && p_idx < max_params; ++li) {
        const auto lv = lines[li];
        for (int f = 0; f < 4 && p_idx < max_params; ++f, ++p_idx) {
            NavParam p;
            p.name = specs[p_idx].name;
            p.description = specs[p_idx].desc;
            p.units = specs[p_idx].units;
            const size_t start = 4 + static_cast<size_t>(f) * 19;
            if (start < lv.size()) {
                p.present = parse_fortran_double(
                    lv.substr(start, std::min<size_t>(19, lv.size() - start)), p.value);
            }
            if (specs[p_idx].is_health && p.present && std::fabs(p.value) > 1e-12) {
                p.warning = true;
            }
            rec.params.push_back(std::move(p));
        }
    }

    return &cache_.put(idx, std::move(rec));
}

core::HoverInfo RinexNavIndex::describe_stats() const {
    core::HoverInfo info;
    info.title = "RINEX Navigation Statistics";
    info.subtitle = "RINEX v" + std::to_string(stats_.version).substr(0, 4)
                  + " • " + std::to_string(entries_.size()) + " ephemeris records";

    std::ostringstream oss;
    oss << "First Toc:  " << stats_.first_toc_str << "\n"
        << "Last Toc:   " << stats_.last_toc_str << "\n"
        << "Records:    " << entries_.size() << "\n"
        << "Satellites (" << stats_.satellites.size() << "):\n";
    for (size_t i = 0; i < stats_.satellites.size(); ++i) {
        if (i > 0) oss << ((i % 8 == 0) ? "\n" : " ");
        oss << stats_.satellites[i];
    }
    if (!stats_.iono_corr_lines.empty()) {
        oss << "\n\nIonospheric Corrections:\n";
        for (const auto& l : stats_.iono_corr_lines) oss << "  " << l << "\n";
    }
    info.details = oss.str();
    return info;
}

core::HoverInfo RinexNavIndex::describe_record_header(size_t idx) const {
    core::HoverInfo info;
    if (idx >= entries_.size()) return info;
    const NavEntry& e = entries_[idx];
    const GpsTime gpst = unix_ns_to_gps_time(e.toc_ns);

    info.title = e.sat_id + " (" + std::string(constellation_name(e.sys)) + ") Ephemeris #"
               + std::to_string(idx + 1);
    info.subtitle = (e.sys == 'R' || e.sys == 'S') ? "ECEF State-Vector Navigation Record" : "Keplerian Broadcast Ephemeris";
    info.color = constellation_color(e.sys);

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "GPS Week:    " << gpst.week << "\n"
        << "GPS TOW:     " << gpst.tow_sec << " s\n"
        << "Byte Offset: " << e.byte_offset << " (" << e.byte_length << " bytes)";
    info.details = oss.str();
    return info;
}

core::HoverInfo RinexNavIndex::describe_param(const ParsedNavRecord& rec, size_t param_idx) const {
    core::HoverInfo info;
    if (param_idx >= rec.params.size()) return info;
    const NavParam& p = rec.params[param_idx];

    info.title = p.name + " — " + p.description;
    info.subtitle = rec.entry.sat_id + " • Toc " + rec.toc_str + " • Record #" + std::to_string(rec.index + 1);
    info.color = p.warning ? core::ColorTag::Warning : core::ColorTag::Default;

    std::ostringstream oss;
    if (p.present) {
        oss << "Value:   " << std::setprecision(12) << p.value
            << (p.units.empty() ? "" : (" " + p.units)) << "\n";
    } else {
        oss << "Value:   (empty)\n";
    }
    oss << "System:  " << constellation_name(rec.entry.sys) << " (" << rec.entry.sat_id << ")";
    if (p.warning) {
        oss << "\nWARNING: Non-zero SV Health flag!";
    }
    info.details = oss.str();
    return info;
}

} // namespace gnss::rinex
