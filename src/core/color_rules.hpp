#pragma once

#include <cstdint>
#include <string>

namespace gnss::core {

/// Semantic color tags mapped to GNOME Light/Dark-aware palettes in the UI layer.
enum class ColorTag : uint8_t {
    Default = 0,
    // GNSS Observable Families
    ObsPseudorange,   // Cxx (e.g., blue)
    ObsCarrierPhase,  // Lxx (e.g., green)
    ObsDoppler,       // Dxx (e.g., purple)
    ObsSnr,           // Sxx (e.g., teal/amber)
    // GNSS Constellations
    ConstellationGps,     // G
    ConstellationGlonass, // R
    ConstellationGalileo, // E
    ConstellationBeidou,  // C
    ConstellationOther,   // J, S, I
    // Status / Warnings
    Warning,          // Non-zero LLI, low SNR, abnormal epoch flag
    Error,            // NaN, Inf, missing/corrupt value
    Muted,            // Empty slot or secondary metadata
    // Generic Tabular Column Tints (rotating palette)
    ColTint0,
    ColTint1,
    ColTint2,
    ColTint3,
};

struct HoverInfo {
    std::string title;       // e.g. "C1C — GPS L1 C/A Pseudorange"
    std::string subtitle;    // e.g. "Satellite G12 • Epoch #1,204 (2026-01-15 12:00:00.000)"
    std::string details;     // Multi-line key/value details (units, LLI, SSI, byte offset)
    ColorTag color = ColorTag::Default;
};

} // namespace gnss::core
