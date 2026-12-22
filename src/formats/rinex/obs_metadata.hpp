#pragma once

#include "core/color_rules.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace gnss::rinex {

struct ObsMetadata {
    std::string code;        // e.g. "C1C"
    std::string type_name;   // e.g. "Pseudorange"
    std::string band_name;   // e.g. "L1 (1575.42 MHz)"
    std::string tracking;    // e.g. "C/A"
    std::string units;       // e.g. "m", "cycles", "Hz", "dB-Hz"
    core::ColorTag color = core::ColorTag::Default;
};

struct GpsTime {
    int32_t week = 0;
    double tow_sec = 0.0;
};

[[nodiscard]] std::string_view constellation_name(char sys) noexcept;
[[nodiscard]] core::ColorTag constellation_color(char sys) noexcept;

/// Decode a 3-character RINEX 3/4 observable code (e.g. "C1C", "L2W", "D5Q", "S1X")
/// for a given constellation ('G', 'R', 'E', 'C', 'J', 'S', 'I').
[[nodiscard]] ObsMetadata decode_observable(char sys, std::string_view code);

[[nodiscard]] std::string describe_lli(uint8_t lli);
[[nodiscard]] std::string describe_ssi(uint8_t ssi);
[[nodiscard]] std::string_view describe_epoch_flag(uint8_t flag) noexcept;

/// Convert a Gregorian calendar date/time (in GPST/UTC as stored in RINEX) to
/// nanoseconds since Unix epoch (1970-01-01T00:00:00).
[[nodiscard]] int64_t calendar_to_unix_ns(
    int year, int month, int day, int hour, int minute, double second) noexcept;

/// Convert nanoseconds since Unix epoch (in GPST) to GPS Week & Time of Week (TOW).
[[nodiscard]] GpsTime unix_ns_to_gps_time(int64_t unix_ns) noexcept;

} // namespace gnss::rinex
