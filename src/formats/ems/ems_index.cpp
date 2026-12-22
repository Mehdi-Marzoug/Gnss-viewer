#include "formats/ems/ems_index.hpp"
#include "formats/rinex/obs_metadata.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <set>
#include <sstream>

namespace gnss::ems {

namespace {

int hex_nibble(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool hex64_to_bytes(std::string_view hex64, uint8_t out[32]) noexcept {
    std::memset(out, 0, 32);
    const size_t n = std::min<size_t>(hex64.size(), 64);
    for (size_t i = 0; i < n; ++i) {
        const int v = hex_nibble(hex64[i]);
        if (v < 0) return false;
        if ((i & 1U) == 0) {
            out[i / 2] = static_cast<uint8_t>(v << 4);
        } else {
            out[i / 2] |= static_cast<uint8_t>(v);
        }
    }
    return n >= 63; // 250 bits = 62.5 hex chars (63 or 64 chars)
}

/// Extract `len` bits (1..32) starting at MSB bit index `bit_pos` (0..255).
uint32_t get_bits_u(const uint8_t bytes[32], int bit_pos, int len) noexcept {
    uint32_t val = 0;
    for (int i = 0; i < len; ++i) {
        const int b = bit_pos + i;
        const uint8_t bit = (bytes[b >> 3] >> (7 - (b & 7))) & 1U;
        val = (val << 1) | bit;
    }
    return val;
}

int32_t get_bits_s(const uint8_t bytes[32], int bit_pos, int len) noexcept {
    const uint32_t u = get_bits_u(bytes, bit_pos, len);
    const uint32_t sign_bit = 1U << (len - 1);
    if (u & sign_bit) {
        return static_cast<int32_t>(u | (~0U << len));
    }
    return static_cast<int32_t>(u);
}

bool parse_ems_line(
    std::string_view line,
    uint16_t& prn,
    int64_t& timestamp_ns,
    uint8_t& msg_type,
    std::string* ts_str = nullptr,
    std::string* hex_out = nullptr) {
    if (line.size() < 20) return false;

    char buf[160]{};
    const size_t n = std::min<size_t>(line.size(), sizeof(buf) - 1);
    std::memcpy(buf, line.data(), n);

    int prn_i = 0, yy = 0, mo = 0, dd = 0, hh = 0, mi = 0, ss = 0, mt_i = 0;
    char hex_buf[80]{};
    const int matched = std::sscanf(
        buf, "%d %d %d %d %d %d %d %d %79s",
        &prn_i, &yy, &mo, &dd, &hh, &mi, &ss, &mt_i, hex_buf);
    if (matched < 9) return false;

    const int year = (yy < 100) ? ((yy >= 80) ? 1900 + yy : 2000 + yy) : yy;
    prn = static_cast<uint16_t>(std::max(0, prn_i));
    msg_type = static_cast<uint8_t>(mt_i & 0x3F);
    timestamp_ns = rinex::calendar_to_unix_ns(year, mo, dd, hh, mi, static_cast<double>(ss));

    if (ts_str) {
        char tb[32]{};
        std::snprintf(tb, sizeof(tb), "%04d-%02d-%02d %02d:%02d:%02d", year, mo, dd, hh, mi, ss);
        *ts_str = tb;
    }
    if (hex_out) {
        *hex_out = hex_buf;
    }
    return true;
}

} // namespace

std::string_view sbas_message_type_name(uint8_t mt) noexcept {
    switch (mt) {
        case 0:  return "Do Not Use (Test Mode)";
        case 1:  return "PRN Mask Assignments";
        case 2:  return "Fast Corrections (Block 1: PRN 1-13)";
        case 3:  return "Fast Corrections (Block 2: PRN 14-26)";
        case 4:  return "Fast Corrections (Block 3: PRN 27-39)";
        case 5:  return "Fast Corrections (Block 4: PRN 40-51)";
        case 6:  return "Integrity Information (UDREI)";
        case 7:  return "Fast Correction Degradation Factor";
        case 9:  return "GEO Navigation Message";
        case 10: return "Degradation Parameters";
        case 12: return "SBAS Network Time / UTC Offset";
        case 17: return "GEO Satellite Almanacs";
        case 18: return "Ionospheric Grid Point (IGP) Masks";
        case 24: return "Mixed Fast / Long-Term Corrections";
        case 25: return "Long-Term Satellite Error Corrections";
        case 26: return "Ionospheric Delay Corrections";
        case 27: return "SBAS Service Message";
        case 28: return "Clock-Ephemeris Covariance Matrix";
        case 62: return "Internal Test Message";
        case 63: return "Null Message";
        default: return "Reserved / Spare Message Type";
    }
}

core::ColorTag sbas_message_type_color(uint8_t mt) noexcept {
    if (mt == 0 || mt == 62) return core::ColorTag::Warning;
    if (mt == 63) return core::ColorTag::Muted;
    if ((mt >= 2 && mt <= 7) || mt == 1) return core::ColorTag::ObsPseudorange;
    if (mt == 18 || mt == 26) return core::ColorTag::ObsCarrierPhase;
    if (mt == 9 || mt == 17) return core::ColorTag::ObsDoppler;
    if (mt == 24 || mt == 25 || mt == 28 || mt == 10 || mt == 12 || mt == 27) return core::ColorTag::ObsSnr;
    return core::ColorTag::Default;
}

uint32_t compute_sbas_crc24q(const uint8_t bytes[32]) noexcept {
    // RTCA DO-229 / Qualcomm CRC-24Q generator polynomial: 0x1864CFB
    constexpr uint32_t kPoly = 0x1864CFBU;
    uint32_t crc = 0;
    for (int bit = 0; bit < 226; ++bit) {
        const uint32_t in_bit = (bytes[bit >> 3] >> (7 - (bit & 7))) & 1U;
        const uint32_t msb = (crc >> 23) & 1U;
        crc = ((crc << 1) | in_bit) & 0xFFFFFFU;
        if (msb) {
            crc ^= (kPoly & 0xFFFFFFU);
        }
    }
    // Flush 24 zero bits
    for (int i = 0; i < 24; ++i) {
        const uint32_t msb = (crc >> 23) & 1U;
        crc = (crc << 1) & 0xFFFFFFU;
        if (msb) {
            crc ^= (kPoly & 0xFFFFFFU);
        }
    }
    return crc;
}

const char* udrei_sigma_str(uint32_t udrei) noexcept {
    static constexpr const char* kTable[16] = {
        "0.052 m", "0.092 m", "0.184 m", "0.304 m",
        "0.456 m", "0.608 m", "0.912 m", "1.216 m",
        "1.520 m", "2.280 m", "3.040 m", "4.560 m",
        "15.20 m", "45.60 m", "Not Monitored", "DO NOT USE",
    };
    return kTable[udrei & 0x0F];
}

const char* givei_sigma_str(uint32_t givei) noexcept {
    static constexpr const char* kTable[16] = {
        "0.084 m", "0.129 m", "0.184 m", "0.246 m",
        "0.304 m", "0.365 m", "0.456 m", "0.547 m",
        "0.638 m", "0.729 m", "0.912 m", "1.216 m",
        "1.824 m", "4.560 m", "13.68 m", "Not Monitored",
    };
    return kTable[givei & 0x0F];
}

const char* utc_std_name(uint32_t id) noexcept {
    switch (id) {
        case 0: return "No standard";
        case 1: return "CRL (Japan)";
        case 2: return "NIST (US)";
        case 3: return "USNO (US)";
        case 4: return "BIPM";
        case 5: return "European Lab";
        case 6: return "SU (Russia)";
        default: return "Reserved";
    }
}

DecodedSbas250 decode_sbas_hex64(std::string_view hex64) {
    DecodedSbas250 d;
    uint8_t bytes[32]{};
    if (!hex64_to_bytes(hex64, bytes)) {
        d.mt_name = "Invalid Hex Payload";
        return d;
    }

    d.preamble = static_cast<uint8_t>(get_bits_u(bytes, 0, 8));
    d.preamble_valid = (d.preamble == 0x53 || d.preamble == 0x9A || d.preamble == 0xC6);
    d.msg_type = static_cast<uint8_t>(get_bits_u(bytes, 8, 6));
    d.crc24q_rx = get_bits_u(bytes, 226, 24);
    d.crc24q_calc = compute_sbas_crc24q(bytes);
    d.crc_valid = (d.crc24q_rx == d.crc24q_calc);
    d.trailing_pad = static_cast<uint8_t>(get_bits_u(bytes, 250, 6));
    d.mt_name = std::string(sbas_message_type_name(d.msg_type));

    // SBAS-Teacher style full RTCA DO-229 message content decoding (bits 14..225)
    std::ostringstream p;
    p << std::fixed;

    if (d.msg_type == 0) {
        p << "SAFETY WARNING: Satellite in Test Mode — Do Not Use for Navigation.\n";
    } else if (d.msg_type == 1) {
        std::vector<std::string> gps, glo, geo, other;
        for (int slot = 1; slot <= 210; ++slot) {
            if (!get_bits_u(bytes, 14 + (slot - 1), 1)) continue;
            char id[16];
            if (slot <= 37) {
                std::snprintf(id, sizeof(id), "G%02d", slot);
                gps.emplace_back(id);
            } else if (slot <= 61) {
                std::snprintf(id, sizeof(id), "R%02d", slot - 37);
                glo.emplace_back(id);
            } else if (slot >= 120 && slot <= 138) {
                std::snprintf(id, sizeof(id), "S%d", slot);
                geo.emplace_back(id);
            } else {
                std::snprintf(id, sizeof(id), "#%d", slot);
                other.emplace_back(id);
            }
        }
        const uint32_t iodp = get_bits_u(bytes, 224, 2);
        const size_t total = gps.size() + glo.size() + geo.size() + other.size();
        p << "IODP: " << iodp << "   Active Satellites in PRN Mask: " << total << " / 210\n";
        auto dump_list = [&](const char* label, const std::vector<std::string>& v) {
            if (v.empty()) return;
            p << label << " (" << v.size() << "): ";
            for (size_t i = 0; i < v.size(); ++i) {
                if (i > 0) p << ((i % 12 == 0) ? "\n          " : " ");
                p << v[i];
            }
            p << "\n";
        };
        dump_list("GPS      ", gps);
        dump_list("GLONASS  ", glo);
        dump_list("SBAS GEO ", geo);
        dump_list("Other    ", other);
    } else if (d.msg_type >= 2 && d.msg_type <= 5) {
        const uint32_t iodf = get_bits_u(bytes, 14, 2);
        const uint32_t iodp = get_bits_u(bytes, 16, 2);
        const int base_slot = (d.msg_type - 2) * 13 + 1;
        const int n_slots = (d.msg_type == 5) ? 12 : 13;
        p << "IODF: " << iodf << "   IODP: " << iodp
          << "   PRN Mask Slots: " << base_slot << ".." << (base_slot + n_slots - 1) << "\n"
          << "Slot |  PRC (m)  | UDREI | Sigma_UDRE\n"
          << "-----+-----------+-------+---------------\n";
        for (int i = 0; i < n_slots; ++i) {
            const double prc = get_bits_s(bytes, 18 + i * 12, 12) * 0.125;
            const uint32_t udrei = get_bits_u(bytes, 174 + i * 4, 4);
            p << std::setw(4) << (base_slot + i) << " | "
              << std::setw(9) << std::setprecision(3) << prc << " | "
              << std::setw(5) << udrei << " | " << udrei_sigma_str(udrei) << "\n";
        }
    } else if (d.msg_type == 6) {
        p << "IODF2=" << get_bits_u(bytes, 14, 2)
          << "  IODF3=" << get_bits_u(bytes, 16, 2)
          << "  IODF4=" << get_bits_u(bytes, 18, 2)
          << "  IODF5=" << get_bits_u(bytes, 20, 2) << "\n";
        int monitored = 0, dnu = 0;
        for (int i = 0; i < 51; ++i) {
            const uint32_t u = get_bits_u(bytes, 22 + i * 4, 4);
            if (u < 14) ++monitored;
            else if (u == 15) ++dnu;
        }
        p << "Monitored: " << monitored << "/51   Do Not Use: " << dnu << "\n"
          << "UDREI[1..51]:\n";
        for (int i = 0; i < 51; ++i) {
            const uint32_t u = get_bits_u(bytes, 22 + i * 4, 4);
            p << std::setw(2) << (i + 1) << ":" << std::setw(2) << u
              << ((i % 10 == 9 || i == 50) ? "\n" : "  ");
        }
    } else if (d.msg_type == 7) {
        const uint32_t t_lat = get_bits_u(bytes, 14, 4);
        const uint32_t iodp = get_bits_u(bytes, 18, 2);
        p << "System Latency (t_lat): " << t_lat << " s   IODP: " << iodp << "\n"
          << "Degradation Factor Indicators ai[1..51]:\n";
        for (int i = 0; i < 51; ++i) {
            const uint32_t ai = get_bits_u(bytes, 22 + i * 4, 4);
            p << std::setw(2) << (i + 1) << ":" << std::setw(2) << ai
              << ((i % 10 == 9 || i == 50) ? "\n" : "  ");
        }
    } else if (d.msg_type == 9) {
        const uint32_t t0 = get_bits_u(bytes, 22, 13) * 16;
        const uint32_t ura = get_bits_u(bytes, 35, 4);
        const double xg = get_bits_s(bytes, 39, 30) * 0.08;
        const double yg = get_bits_s(bytes, 69, 30) * 0.08;
        const double zg = get_bits_s(bytes, 99, 25) * 0.4;
        const double vx = get_bits_s(bytes, 124, 17) * 0.000625;
        const double vy = get_bits_s(bytes, 141, 17) * 0.000625;
        const double vz = get_bits_s(bytes, 158, 18) * 0.004;
        const double ax = get_bits_s(bytes, 176, 10) * 0.0000125;
        const double ay = get_bits_s(bytes, 186, 10) * 0.0000125;
        const double az = get_bits_s(bytes, 196, 10) * 0.0000625;
        const double agf0 = get_bits_s(bytes, 206, 12) * std::ldexp(1.0, -31);
        const double agf1 = get_bits_s(bytes, 218, 8) * std::ldexp(1.0, -40);
        p << "Reference Time t0: " << t0 << " s   URA: " << ura << "\n"
          << std::setprecision(3)
          << "Position (ECEF):  X = " << xg << " m,  Y = " << yg << " m,  Z = " << zg << " m\n"
          << std::setprecision(5)
          << "Velocity (ECEF): Vx = " << vx << " m/s, Vy = " << vy << " m/s, Vz = " << vz << " m/s\n"
          << std::setprecision(7)
          << "Accel    (ECEF): Ax = " << ax << " m/s², Ay = " << ay << " m/s², Az = " << az << " m/s²\n"
          << std::scientific << std::setprecision(4)
          << "Clock:          aGf0 = " << agf0 << " s,  aGf1 = " << agf1 << " s/s";
    } else if (d.msg_type == 10) {
        const double brrc = get_bits_u(bytes, 14, 10) * 0.002;
        const double cltc_lsb = get_bits_u(bytes, 24, 10) * 0.002;
        const double cltc_v1 = get_bits_u(bytes, 34, 10) * 0.00005;
        const uint32_t iltc_v1 = get_bits_u(bytes, 44, 9);
        const double cltc_v0 = get_bits_u(bytes, 53, 10) * 0.002;
        const uint32_t iltc_v0 = get_bits_u(bytes, 63, 9);
        const double cgeo_lsb = get_bits_u(bytes, 72, 10) * 0.0005;
        const double cgeo_v = get_bits_u(bytes, 82, 10) * 0.00005;
        const uint32_t igeo = get_bits_u(bytes, 92, 9);
        const double cer = get_bits_u(bytes, 101, 6) * 0.5;
        const double ciono_step = get_bits_u(bytes, 107, 10) * 0.001;
        const uint32_t iiono = get_bits_u(bytes, 117, 9);
        const double ciono_ramp = get_bits_u(bytes, 126, 10) * 0.000005;
        const uint32_t rss_udre = get_bits_u(bytes, 136, 1);
        const uint32_t rss_iono = get_bits_u(bytes, 137, 1);
        const double ccov = get_bits_u(bytes, 138, 7) * 0.1;
        p << std::setprecision(4)
          << "Brrc=" << brrc << " m   Cltc_lsb=" << cltc_lsb << " m   Cltc_v0=" << cltc_v0 << " m (I=" << iltc_v0 << "s)\n"
          << "Cltc_v1=" << cltc_v1 << " m/s (I=" << iltc_v1 << "s)   Cer=" << cer << " m   Ccov=" << ccov << "\n"
          << "Cgeo_lsb=" << cgeo_lsb << " m   Cgeo_v=" << cgeo_v << " m/s (I=" << igeo << "s)\n"
          << "Ciono_step=" << ciono_step << " m   Ciono_ramp=" << ciono_ramp << " m/s (I=" << iiono << "s)\n"
          << "RSS_udre=" << rss_udre << "   RSS_iono=" << rss_iono;
    } else if (d.msg_type == 12) {
        const double a1 = get_bits_s(bytes, 14, 24) * std::ldexp(1.0, -50);
        const double a0 = get_bits_s(bytes, 38, 32) * std::ldexp(1.0, -30);
        const uint32_t t0t = get_bits_u(bytes, 70, 8) * 4096;
        const uint32_t wnt = get_bits_u(bytes, 78, 8);
        const int32_t dt_ls = get_bits_s(bytes, 86, 8);
        const uint32_t utc_id = get_bits_u(bytes, 94, 3);
        const uint32_t wn_lsf = get_bits_u(bytes, 97, 8);
        const uint32_t dn = get_bits_u(bytes, 105, 8);
        const int32_t dt_lsf = get_bits_s(bytes, 113, 8);
        p << "UTC Standard: " << utc_std_name(utc_id) << " (ID=" << utc_id << ")\n"
          << "Leap Seconds: Δt_LS = " << dt_ls << " s   Future Δt_LSF = " << dt_lsf
          << " s (WN_LSF=" << wn_lsf << ", DN=" << dn << ")\n"
          << "Reference: t0t = " << t0t << " s   WNt = " << wnt << "\n"
          << std::scientific << std::setprecision(4)
          << "Offset: A0_SNT = " << a0 << " s   Drift: A1_SNT = " << a1 << " s/s";
    } else if (d.msg_type == 17) {
        const uint32_t t0 = get_bits_u(bytes, 215, 11) * 64;
        p << "Almanac Reference Time t0: " << t0 << " s\n";
        for (int i = 0; i < 3; ++i) {
            const int b = 14 + i * 67;
            const uint32_t data_id = get_bits_u(bytes, b, 2);
            const uint32_t prn = get_bits_u(bytes, b + 2, 8);
            const uint32_t health = get_bits_u(bytes, b + 10, 8);
            const double xg = get_bits_s(bytes, b + 18, 15) * 2600.0;
            const double yg = get_bits_s(bytes, b + 33, 15) * 2600.0;
            const double zg = get_bits_s(bytes, b + 48, 9) * 26000.0;
            const double vx = get_bits_s(bytes, b + 57, 3) * 10.0;
            const double vy = get_bits_s(bytes, b + 60, 3) * 10.0;
            const double vz = get_bits_s(bytes, b + 63, 4) * 60.0;
            p << "GEO[" << i << "] PRN=" << prn << " (ID=" << data_id << ", Health=0x"
              << std::hex << health << std::dec << "): "
              << std::setprecision(0) << "Pos=(" << xg << ", " << yg << ", " << zg << ") m  "
              << "Vel=(" << vx << ", " << vy << ", " << vz << ") m/s\n";
        }
    } else if (d.msg_type == 18) {
        const uint32_t num_bands = get_bits_u(bytes, 14, 4);
        const uint32_t band_num = get_bits_u(bytes, 18, 4);
        const uint32_t iodi = get_bits_u(bytes, 22, 2);
        std::vector<int> active;
        for (int i = 0; i < 201; ++i) {
            if (get_bits_u(bytes, 24 + i, 1)) active.push_back(i + 1);
        }
        p << "Band: " << band_num << " / " << num_bands << "   IODI: " << iodi
          << "   Active IGPs: " << active.size() << " / 201\n";
        if (!active.empty()) {
            p << "Active IGP Indices: ";
            const size_t lim = std::min<size_t>(active.size(), 36);
            for (size_t i = 0; i < lim; ++i) {
                if (i > 0) p << ", ";
                p << active[i];
            }
            if (active.size() > lim) p << " ... (+" << (active.size() - lim) << " more)";
        }
    } else if (d.msg_type == 24) {
        const uint32_t iodp = get_bits_u(bytes, 110, 2);
        const uint32_t block_id = get_bits_u(bytes, 112, 2);
        const uint32_t iodf = get_bits_u(bytes, 114, 2);
        p << "Fast Corrections (Block " << block_id << ", IODF=" << iodf << ", IODP=" << iodp << "):\n";
        for (int i = 0; i < 6; ++i) {
            const double prc = get_bits_s(bytes, 14 + i * 12, 12) * 0.125;
            const uint32_t udrei = get_bits_u(bytes, 86 + i * 4, 4);
            p << "  Slot[" << i << "]: PRC=" << std::setw(8) << std::setprecision(3) << prc
              << " m   UDREI=" << udrei << " (" << udrei_sigma_str(udrei) << ")\n";
        }
        const uint32_t vc = get_bits_u(bytes, 120, 1);
        const uint32_t prn_idx = get_bits_u(bytes, 121, 6);
        const uint32_t iode = get_bits_u(bytes, 127, 8);
        const double dx = get_bits_s(bytes, 135, 9) * 0.125;
        const double dy = get_bits_s(bytes, 144, 9) * 0.125;
        const double dz = get_bits_s(bytes, 153, 9) * 0.125;
        const double daf0 = get_bits_s(bytes, 162, 10) * std::ldexp(1.0, -31);
        p << "Long-Term Correction (VC=" << vc << ", MaskSlot=" << prn_idx << ", IODE=" << iode << "):\n"
          << "  dX=" << dx << " m, dY=" << dy << " m, dZ=" << dz << " m, daf0="
          << std::scientific << std::setprecision(3) << daf0 << " s";
    } else if (d.msg_type == 25) {
        auto decode_half = [&](int start_bit, int half_idx) {
            const uint32_t vc = get_bits_u(bytes, start_bit, 1);
            p << "Half " << half_idx << " (Velocity Code=" << vc << "):\n";
            if (vc == 0) {
                for (int s = 0; s < 2; ++s) {
                    const int b = start_bit + 1 + s * 51;
                    const uint32_t prn_idx = get_bits_u(bytes, b, 6);
                    if (prn_idx == 0) continue;
                    const uint32_t iode = get_bits_u(bytes, b + 6, 8);
                    const double dx = get_bits_s(bytes, b + 14, 9) * 0.125;
                    const double dy = get_bits_s(bytes, b + 23, 9) * 0.125;
                    const double dz = get_bits_s(bytes, b + 32, 9) * 0.125;
                    const double daf0 = get_bits_s(bytes, b + 41, 10) * std::ldexp(1.0, -31);
                    p << "  MaskSlot=" << prn_idx << " IODE=" << iode
                      << std::fixed << std::setprecision(3)
                      << " dXYZ=(" << dx << ", " << dy << ", " << dz << ") m"
                      << " daf0=" << std::scientific << std::setprecision(3) << daf0 << " s\n";
                }
            } else {
                const int b = start_bit + 1;
                const uint32_t prn_idx = get_bits_u(bytes, b, 6);
                const uint32_t iode = get_bits_u(bytes, b + 6, 8);
                const double dx = get_bits_s(bytes, b + 14, 11) * 0.125;
                const double dy = get_bits_s(bytes, b + 25, 11) * 0.125;
                const double dz = get_bits_s(bytes, b + 36, 11) * 0.125;
                const double daf0 = get_bits_s(bytes, b + 47, 11) * std::ldexp(1.0, -31);
                const double dvx = get_bits_s(bytes, b + 58, 8) * std::ldexp(1.0, -11);
                const double dvy = get_bits_s(bytes, b + 66, 8) * std::ldexp(1.0, -11);
                const double dvz = get_bits_s(bytes, b + 74, 8) * std::ldexp(1.0, -11);
                const double daf1 = get_bits_s(bytes, b + 82, 8) * std::ldexp(1.0, -39);
                const uint32_t t0 = get_bits_u(bytes, b + 90, 13) * 16;
                p << "  MaskSlot=" << prn_idx << " IODE=" << iode << " t0=" << t0 << "s\n"
                  << std::fixed << std::setprecision(3)
                  << "  dXYZ=(" << dx << ", " << dy << ", " << dz << ") m  "
                  << std::setprecision(5) << "dV=(" << dvx << ", " << dvy << ", " << dvz << ") m/s\n"
                  << std::scientific << std::setprecision(3)
                  << "  daf0=" << daf0 << " s  daf1=" << daf1 << " s/s\n";
            }
        };
        decode_half(14, 1);
        decode_half(120, 2);
    } else if (d.msg_type == 26) {
        const uint32_t band_id = get_bits_u(bytes, 14, 4);
        const uint32_t block_id = get_bits_u(bytes, 18, 4);
        const uint32_t iodi = get_bits_u(bytes, 217, 2);
        p << "Band ID: " << band_id << "   Block ID: " << block_id << "   IODI: " << iodi << "\n"
          << "IGP# | VDelay (m) | GIVEI | Sigma_GIVE\n"
          << "-----+------------+-------+---------------\n";
        for (int i = 0; i < 15; ++i) {
            const uint32_t raw_delay = get_bits_u(bytes, 22 + i * 13, 9);
            const uint32_t givei = get_bits_u(bytes, 22 + i * 13 + 9, 4);
            const double vdelay = raw_delay * 0.125;
            p << std::setw(4) << (block_id * 15 + i + 1) << " | ";
            if (raw_delay == 511) {
                p << "DO NOT USE";
            } else {
                p << std::setw(10) << std::setprecision(3) << vdelay;
            }
            p << " | " << std::setw(5) << givei << " | " << givei_sigma_str(givei) << "\n";
        }
    } else if (d.msg_type == 27) {
        const uint32_t iods = get_bits_u(bytes, 14, 3);
        const uint32_t n_msgs = get_bits_u(bytes, 17, 3) + 1;
        const uint32_t msg_num = get_bits_u(bytes, 20, 3) + 1;
        const uint32_t n_regions = get_bits_u(bytes, 23, 3);
        const uint32_t prio = get_bits_u(bytes, 26, 2);
        const uint32_t dudre_in = get_bits_u(bytes, 28, 4);
        const uint32_t dudre_out = get_bits_u(bytes, 32, 4);
        p << "IODS: " << iods << "   Message " << msg_num << "/" << n_msgs
          << "   Priority: " << prio << "   Regions: " << n_regions << "\n"
          << "dUDRE Inside=" << dudre_in << "   Outside=" << dudre_out;
    } else if (d.msg_type == 28) {
        for (int s = 0; s < 2; ++s) {
            const int b = 14 + s * 106;
            const uint32_t prn_idx = get_bits_u(bytes, b, 6);
            const uint32_t scale_exp = get_bits_u(bytes, b + 6, 3);
            const uint32_t e11 = get_bits_u(bytes, b + 9, 9);
            const uint32_t e22 = get_bits_u(bytes, b + 18, 9);
            const uint32_t e33 = get_bits_u(bytes, b + 27, 9);
            const uint32_t e44 = get_bits_u(bytes, b + 36, 9);
            if (prn_idx == 0) continue;
            p << "Sat[" << s << "] MaskSlot=" << prn_idx << " Scale=2^" << (static_cast<int>(scale_exp) - 5)
              << "  Diag(E11..E44)=(" << e11 << ", " << e22 << ", " << e33 << ", " << e44 << ")\n";
        }
    } else if (d.msg_type == 62) {
        p << "Internal Test Message (provider diagnostic use only).";
    } else if (d.msg_type == 63) {
        p << "Null / filler message (transmitted when no other SBAS data is scheduled).";
    } else {
        p << "Reserved / spare SBAS message type (212-bit payload, bits 14..225).";
    }
    d.payload_summary = p.str();
    return d;
}

EmsIndex::EmsIndex(size_t cache_capacity) : cache_(cache_capacity) {}

bool EmsIndex::open_and_index(
    const std::filesystem::path& path,
    const std::function<void(uint64_t, uint64_t)>& progress_cb,
    const std::atomic<bool>* cancel_flag,
    std::string* error_out) {
    entries_.clear();
    stats_ = EmsStats{};
    cache_.clear();

    if (!reader_.open(path, error_out)) {
        return false;
    }

    constexpr size_t kChunkSize = 512 * 1024;
    std::string carry;
    uint64_t carry_offset = 0;
    const uint64_t total_size = reader_.size();
    std::set<uint16_t> prn_set;
    std::string last_ts_str;

    const bool ok = reader_.stream_chunks(
        0,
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
                    if (carry.empty()) carry_offset = chunk_offset + pos;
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
                const size_t full_len = line_view.size();
                pos += seg_len + 1;

                uint16_t prn = 0;
                int64_t ts_ns = 0;
                uint8_t mt = 0;
                std::string ts_str;
                if (parse_ems_line(line_view, prn, ts_ns, mt, &ts_str)) {
                    if (entries_.empty()) {
                        stats_.first_epoch_str = ts_str;
                    }
                    last_ts_str = std::move(ts_str);
                    prn_set.insert(prn);
                    if (mt < 64) ++stats_.mt_counts[mt];

                    entries_.push_back(EmsEntry{
                        .timestamp_ns = ts_ns,
                        .byte_offset = line_offset,
                        .byte_length = static_cast<uint16_t>(full_len),
                        .prn = prn,
                        .msg_type = mt,
                    });
                }
            }
            if (progress_cb) {
                progress_cb(chunk_offset + chunk.size(), total_size);
            }
            return true;
        });

    if (!entries_.empty()) {
        stats_.last_epoch_str = std::move(last_ts_str);
    }
    stats_.prns.assign(prn_set.begin(), prn_set.end());

    // Infer sampling rate (standard SBAS/EMS is 1.0 s) & count missing epochs
    double rate = 0.0;
    if (entries_.size() >= 2) {
        int64_t min_dt_ns = 0;
        const size_t lim = std::min<size_t>(entries_.size(), 200);
        for (size_t i = 1; i < lim; ++i) {
            const int64_t dt = entries_[i].timestamp_ns - entries_[i - 1].timestamp_ns;
            if (dt > 0 && (min_dt_ns == 0 || dt < min_dt_ns)) {
                min_dt_ns = dt;
            }
        }
        if (min_dt_ns > 0) rate = static_cast<double>(min_dt_ns) * 1e-9;
    }
    stats_.sampling_rate_sec = rate;

    if (rate > 0.0 && entries_.size() >= 2) {
        const double rate_ns = rate * 1e9;
        for (size_t i = 1; i < entries_.size(); ++i) {
            const double dt = static_cast<double>(entries_[i].timestamp_ns - entries_[i - 1].timestamp_ns);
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

std::pair<size_t, size_t> EmsIndex::find_time_range(
    int64_t start_ns, int64_t end_ns) const noexcept {
    auto it_b = std::lower_bound(
        entries_.begin(), entries_.end(), start_ns,
        [](const EmsEntry& e, int64_t t) { return e.timestamp_ns < t; });
    auto it_e = std::upper_bound(
        it_b, entries_.end(), end_ns,
        [](int64_t t, const EmsEntry& e) { return t < e.timestamp_ns; });
    return {
        static_cast<size_t>(it_b - entries_.begin()),
        static_cast<size_t>(it_e - entries_.begin()),
    };
}

const ParsedEmsMessage* EmsIndex::read_message(size_t idx) {
    if (idx >= entries_.size()) return nullptr;
    if (auto* cached = cache_.get(idx)) return cached;

    const EmsEntry& e = entries_[idx];
    const std::string raw = reader_.read_string(e.byte_offset, e.byte_length);

    ParsedEmsMessage msg;
    msg.index = idx;
    msg.entry = e;
    uint16_t prn = 0;
    int64_t ts_ns = 0;
    uint8_t mt = 0;
    parse_ems_line(raw, prn, ts_ns, mt, &msg.timestamp_str, &msg.hex64);
    return &cache_.put(idx, std::move(msg));
}

core::HoverInfo EmsIndex::describe_stats() const {
    core::HoverInfo info;
    info.title = "EGNOS / SBAS (.ems) Statistics";
    info.subtitle = std::to_string(entries_.size()) + " SBAS 250-bit messages";
    info.color = (stats_.missing_epochs > 0) ? core::ColorTag::Warning : core::ColorTag::Default;

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3)
        << "First Epoch:    " << stats_.first_epoch_str << "\n"
        << "Last Epoch:     " << stats_.last_epoch_str << "\n"
        << "Sampling Rate:  " << stats_.sampling_rate_sec << " s\n"
        << "Missing Epochs: " << stats_.missing_epochs
        << " (" << stats_.gap_count << " gaps)\n"
        << "GEO PRNs (" << stats_.prns.size() << "): ";
    for (size_t i = 0; i < stats_.prns.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << "S" << stats_.prns[i];
    }
    oss << "\n\nMessage Types:\n";
    for (uint8_t mt = 0; mt < 64; ++mt) {
        if (stats_.mt_counts[mt] > 0) {
            oss << "MT " << std::setw(2) << static_cast<int>(mt)
                << " (" << stats_.mt_counts[mt] << "): "
                << sbas_message_type_name(mt) << "\n";
        }
    }
    info.details = oss.str();
    return info;
}

core::HoverInfo EmsIndex::describe_message_header(size_t idx) const {
    core::HoverInfo info;
    if (idx >= entries_.size()) return info;
    const EmsEntry& e = entries_[idx];
    const auto gpst = rinex::unix_ns_to_gps_time(e.timestamp_ns);

    info.title = "EMS Msg #" + std::to_string(idx + 1) + " / " + std::to_string(entries_.size());
    info.subtitle = "PRN " + std::to_string(e.prn) + " • MT " + std::to_string(e.msg_type)
                  + " (" + std::string(sbas_message_type_name(e.msg_type)) + ")";
    info.color = sbas_message_type_color(e.msg_type);

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1)
        << "GPS Week:    " << gpst.week << "\n"
        << "GPS TOW:     " << gpst.tow_sec << " s\n"
        << "Byte Offset: " << e.byte_offset << " (" << e.byte_length << " bytes)";
    info.details = oss.str();
    return info;
}

core::HoverInfo EmsIndex::describe_hex250(const ParsedEmsMessage& msg) const {
    const DecodedSbas250 d = decode_sbas_hex64(msg.hex64);

    core::HoverInfo info;
    info.title = "MT " + std::to_string(d.msg_type) + " — " + d.mt_name;
    info.subtitle = "PRN " + std::to_string(msg.entry.prn)
                  + " • #" + std::to_string(msg.index + 1)
                  + " (" + msg.timestamp_str + ")";
    info.color = d.crc_valid ? sbas_message_type_color(d.msg_type) : core::ColorTag::Warning;

    std::ostringstream oss;
    oss << std::uppercase << std::hex
        << "Preamble: 0x" << std::setw(2) << std::setfill('0') << static_cast<int>(d.preamble)
        << (d.preamble_valid ? " (OK)" : " (BAD)")
        << std::dec << "  |  MT: " << static_cast<int>(d.msg_type)
        << std::hex << "  |  CRC-24Q: 0x" << std::setw(6) << std::setfill('0') << d.crc24q_rx
        << (d.crc_valid ? " (PASS)" : " (FAIL)") << std::dec << "\n"
        << "─────────────────────────────────────────────────────────\n"
        << d.payload_summary;
    info.details = oss.str();
    return info;
}

} // namespace gnss::ems
