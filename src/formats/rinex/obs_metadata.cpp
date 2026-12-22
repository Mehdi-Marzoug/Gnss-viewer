#include "formats/rinex/obs_metadata.hpp"

#include <cmath>
#include <sstream>

namespace gnss::rinex {

std::string_view constellation_name(char sys) noexcept {
    switch (sys) {
        case 'G': return "GPS";
        case 'R': return "GLONASS";
        case 'E': return "Galileo";
        case 'C': return "BeiDou";
        case 'J': return "QZSS";
        case 'S': return "SBAS";
        case 'I': return "NavIC (IRNSS)";
        default:  return "Unknown";
    }
}

core::ColorTag constellation_color(char sys) noexcept {
    switch (sys) {
        case 'G': return core::ColorTag::ConstellationGps;
        case 'R': return core::ColorTag::ConstellationGlonass;
        case 'E': return core::ColorTag::ConstellationGalileo;
        case 'C': return core::ColorTag::ConstellationBeidou;
        default:  return core::ColorTag::ConstellationOther;
    }
}

namespace {

std::string_view band_description(char sys, char band) noexcept {
    if (sys == 'G' || sys == 'J' || sys == 'S') {
        switch (band) {
            case '1': return "L1 (1575.42 MHz)";
            case '2': return "L2 (1227.60 MHz)";
            case '5': return "L5 (1176.45 MHz)";
            case '6': return "L6 / LEX (1278.75 MHz)";
            default:  return "Unknown Band";
        }
    }
    if (sys == 'R') {
        switch (band) {
            case '1': return "G1 (1602+k*9/16 MHz)";
            case '2': return "G2 (1246+k*7/16 MHz)";
            case '3': return "G3 (1202.025 MHz)";
            case '4': return "G1a (1600.995 MHz)";
            case '6': return "G2a (1248.06 MHz)";
            default:  return "Unknown Band";
        }
    }
    if (sys == 'E') {
        switch (band) {
            case '1': return "E1 (1575.42 MHz)";
            case '5': return "E5a (1176.45 MHz)";
            case '6': return "E6 (1278.75 MHz)";
            case '7': return "E5b (1207.14 MHz)";
            case '8': return "E5a+b (1191.795 MHz)";
            default:  return "Unknown Band";
        }
    }
    if (sys == 'C') {
        switch (band) {
            case '1': return "B1C (1575.42 MHz)";
            case '2': return "B1I (1561.098 MHz)";
            case '5': return "B2a (1176.45 MHz)";
            case '6': return "B3I (1268.52 MHz)";
            case '7': return "B2I / B2b (1207.14 MHz)";
            case '8': return "B2a+b (1191.795 MHz)";
            default:  return "Unknown Band";
        }
    }
    if (sys == 'I') {
        switch (band) {
            case '5': return "L5 (1176.45 MHz)";
            case '9': return "S (2492.028 MHz)";
            default:  return "Unknown Band";
        }
    }
    return "Unknown Band";
}

std::string_view tracking_description(char attr) noexcept {
    switch (attr) {
        case 'C': return "C/A / Civil";
        case 'P': return "P-code";
        case 'W': return "Z-tracking (AS on)";
        case 'Y': return "Y-code";
        case 'M': return "M-code";
        case 'N': return "Codeless";
        case 'S': return "L2C(M) / Short";
        case 'L': return "L2C(L) / Long";
        case 'X': return "Combined (I+Q / B+C / M+L)";
        case 'I': return "In-phase (Data)";
        case 'Q': return "Quadrature (Pilot)";
        case 'A': return "A channel (PRS/Auth)";
        case 'B': return "B channel (Data)";
        case 'D': return "Data channel";
        case 'Z': return "Combined (A+B+C)";
        default:  return "Standard";
    }
}

} // namespace

ObsMetadata decode_observable(char sys, std::string_view code) {
    ObsMetadata meta;
    meta.code = std::string(code);
    if (code.size() < 2) {
        meta.type_name = "Unknown";
        return meta;
    }

    switch (code[0]) {
        case 'C':
            meta.type_name = "Pseudorange";
            meta.units = "m";
            meta.color = core::ColorTag::ObsPseudorange;
            break;
        case 'L':
            meta.type_name = "Carrier Phase";
            meta.units = "cycles";
            meta.color = core::ColorTag::ObsCarrierPhase;
            break;
        case 'D':
            meta.type_name = "Doppler";
            meta.units = "Hz";
            meta.color = core::ColorTag::ObsDoppler;
            break;
        case 'S':
            meta.type_name = "Signal Strength (C/N0)";
            meta.units = "dB-Hz";
            meta.color = core::ColorTag::ObsSnr;
            break;
        default:
            meta.type_name = "Other";
            meta.units = "";
            meta.color = core::ColorTag::Default;
            break;
    }

    meta.band_name = std::string(band_description(sys, code[1]));
    meta.tracking = code.size() >= 3 ? std::string(tracking_description(code[2])) : "";
    return meta;
}

std::string describe_lli(uint8_t lli) {
    if (lli == 0) return "0 (OK)";
    std::ostringstream oss;
    oss << static_cast<int>(lli) << " (";
    bool first = true;
    auto add = [&](const char* msg) {
        if (!first) oss << ", ";
        oss << msg;
        first = false;
    };
    if (lli & 0x01) add("Lost lock / possible cycle slip");
    if (lli & 0x02) add("Half-cycle ambiguity");
    if (lli & 0x04) add("Under anti-spoofing");
    oss << ")";
    return oss.str();
}

std::string describe_ssi(uint8_t ssi) {
    switch (ssi) {
        case 0: return "0 (Not known / don't care)";
        case 1: return "1 (< 12 dB-Hz, minimum)";
        case 2: return "2 (12-17 dB-Hz)";
        case 3: return "3 (18-23 dB-Hz)";
        case 4: return "4 (24-29 dB-Hz)";
        case 5: return "5 (30-35 dB-Hz, threshold for good tracking)";
        case 6: return "6 (36-41 dB-Hz)";
        case 7: return "7 (42-47 dB-Hz)";
        case 8: return "8 (48-53 dB-Hz)";
        case 9: return "9 (>= 54 dB-Hz, maximum)";
        default: return std::to_string(ssi);
    }
}

std::string_view describe_epoch_flag(uint8_t flag) noexcept {
    switch (flag) {
        case 0: return "OK";
        case 1: return "Power failure between previous and current epoch";
        case 2: return "Start moving antenna";
        case 3: return "New site occupation";
        case 4: return "Header information follows";
        case 5: return "External event (epoch is significant)";
        case 6: return "Cycle slip records follow";
        default: return "Unknown epoch flag";
    }
}

int64_t calendar_to_unix_ns(
    int year, int month, int day, int hour, int minute, double second) noexcept {
    // Howard Hinnant's civil-from-days algorithm (exact, no locale/TZ issues).
    int y = year - (month <= 2 ? 1 : 0);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned m = static_cast<unsigned>(month);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(day) - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days_since_unix = static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;

    const int64_t whole_sec = days_since_unix * 86400LL + hour * 3600LL + minute * 60LL;
    const int64_t sec_ns = static_cast<int64_t>(std::llround(second * 1e9));
    return whole_sec * 1'000'000'000LL + sec_ns;
}

GpsTime unix_ns_to_gps_time(int64_t unix_ns) noexcept {
    // GPS epoch: 1980-01-06T00:00:00Z = 315964800 seconds since Unix epoch.
    constexpr int64_t kGpsEpochUnixSec = 315964800LL;
    constexpr int64_t kSecPerWeek = 604800LL;
    const double gps_sec = static_cast<double>(unix_ns) * 1e-9 - static_cast<double>(kGpsEpochUnixSec);
    if (gps_sec < 0.0) {
        return {0, 0.0};
    }
    const auto week = static_cast<int32_t>(gps_sec / static_cast<double>(kSecPerWeek));
    const double tow = gps_sec - static_cast<double>(week) * static_cast<double>(kSecPerWeek);
    return {week, tow};
}

} // namespace gnss::rinex
