#pragma once

namespace gnss::ui {

/// Flat, sharp, rustic industrial stylesheet:
/// 0px corners, zero gradients, zero drop-shadows, hairline dividers, muted mineral palette.
inline constexpr const char* kAppCss = R"CSS(
/* Strictly flat controls globally */
window,
headerbar,
button,
togglebutton,
entry,
dropdown,
dropdown > button,
popover > contents,
progressbar,
progressbar > trough,
progressbar > trough > progress,
scrollbar,
scrollbar slider {
    border-radius: 0px;
    background-image: none;
    box-shadow: none;
}

headerbar {
    min-height: 34px;
    padding: 0 8px;
    border-bottom: 1px solid alpha(@borders, 0.85);
    background-color: @window_bg_color;
}

button,
togglebutton,
entry,
dropdown > button {
    min-height: 26px;
    padding: 2px 8px;
    font-family: monospace;
    font-size: 12px;
    border: 1px solid alpha(@borders, 0.75);
    background-color: alpha(@window_fg_color, 0.03);
}

button:hover,
togglebutton:hover,
dropdown > button:hover {
    background-color: alpha(@window_fg_color, 0.08);
    border-color: alpha(@window_fg_color, 0.35);
}

togglebutton:checked {
    background-color: alpha(#458588, 0.25);
    border-color: #458588;
}

button.suggested-action {
    background-color: #5c4632;
    color: #efeae2;
    border: 1px solid #463525;
}

button.suggested-action:hover {
    background-color: #6e543c;
}

.timeframe-bar {
    padding: 4px 8px;
    border-bottom: 1px solid alpha(@borders, 0.85);
    background-color: @window_bg_color;
}

.stats-bar {
    padding: 3px 8px;
    border-bottom: 1px solid alpha(@borders, 0.85);
    background-color: alpha(@window_fg_color, 0.035);
    font-family: monospace;
    font-size: 11.5px;
}

.stats-item {
    font-family: monospace;
    font-size: 11.5px;
    padding: 1px 6px;
    border-right: 1px solid alpha(@borders, 0.55);
}

.stats-warning {
    background-color: alpha(#cc241d, 0.22);
    font-weight: 700;
}

.epoch-card {
    padding: 5px 8px;
    border-bottom: 1px solid alpha(@borders, 0.5);
}

.epoch-card.epoch-highlighted {
    background-color: alpha(#b57614, 0.12);
    border-left: 3px solid #b57614;
}

.epoch-header {
    font-family: monospace;
    font-weight: 700;
    font-size: 12px;
    padding: 2px 6px;
    border-left: 2px solid alpha(@window_fg_color, 0.35);
    background-color: alpha(@window_fg_color, 0.045);
}

.epoch-header:hover {
    border-left-color: #b57614;
    background-color: alpha(#b57614, 0.14);
}

.epoch-header.flag-warning {
    background-color: alpha(#9d3c2e, 0.22);
    border-left-color: #cc241d;
    color: #d65d4a;
}

.sat-row {
    margin-top: 2px;
}

.sat-badge {
    font-family: monospace;
    font-weight: 700;
    font-size: 12px;
    padding: 1px 5px;
    min-width: 36px;
}

/* Flat muted mineral palette for constellations */
.sat-gps     { background-color: alpha(#458588, 0.22); }
.sat-glonass { background-color: alpha(#af3a03, 0.22); }
.sat-galileo { background-color: alpha(#8f3f71, 0.22); }
.sat-beidou  { background-color: alpha(#9d0006, 0.22); }
.sat-other   { background-color: alpha(#665c54, 0.24); }

.obs-cell {
    font-family: monospace;
    font-size: 12px;
    padding: 1px 5px;
    margin-left: 2px;
    border-bottom: 1px solid transparent;
}

.obs-cell:hover {
    border-bottom-color: #b57614;
    background-color: alpha(#b57614, 0.15);
}

/* Flat observable-family tints */
.colors-enabled .obs-pseudorange { background-color: alpha(#458588, 0.13); }
.colors-enabled .obs-phase       { background-color: alpha(#79740e, 0.14); }
.colors-enabled .obs-doppler     { background-color: alpha(#8f3f71, 0.13); }
.colors-enabled .obs-snr         { background-color: alpha(#b57614, 0.14); }
.colors-enabled .obs-warning     { background-color: alpha(#cc241d, 0.24); font-weight: 700; }
.colors-enabled .obs-muted       { opacity: 0.4; }

.ems-hex {
    font-family: monospace;
    font-size: 11.5px;
    padding: 1px 5px;
    margin-left: 4px;
    border-bottom: 1px solid transparent;
}

.ems-hex:hover {
    border-bottom-color: #b57614;
    background-color: alpha(#b57614, 0.14);
}

/* Flat inline drop-down drawer below an expanded EMS row */
.ems-dropdown {
    margin-top: 4px;
    padding: 7px 10px;
    border-left: 3px solid #b57614;
    background-color: alpha(@window_fg_color, 0.045);
    font-family: monospace;
    font-size: 12px;
}

.ems-dropdown-title {
    font-family: monospace;
    font-weight: 700;
    font-size: 12px;
    margin-bottom: 4px;
}

.ems-dropdown-body {
    font-family: monospace;
    font-size: 11.5px;
}

/* Flat rustic tooltip window */
tooltip,
tooltip.background {
    border-radius: 0px;
    border: 1px solid #7c6f64;
    background-color: #1c1917;
    color: #ebdbb2;
    box-shadow: none;
    padding: 6px 8px;
    font-family: monospace;
    font-size: 12px;
}

tooltip > box {
    padding: 0;
}

/* Flat Right-Hand Inspector Side Panel (resizable via GtkPaned) */
paned > separator {
    min-width: 3px;
    background-color: alpha(@borders, 0.9);
}

paned > separator:hover {
    background-color: #b57614;
}

.inspector-pane {
    background-color: alpha(@window_fg_color, 0.025);
    padding: 8px 10px;
}

.inspector-header {
    font-family: monospace;
    font-weight: 700;
    font-size: 11.5px;
    padding-bottom: 4px;
    border-bottom: 1px solid alpha(@borders, 0.7);
}

.inspector-title {
    font-family: monospace;
    font-weight: 700;
    font-size: 12px;
    margin-top: 6px;
}

.inspector-subtitle {
    font-family: monospace;
    font-size: 11px;
    opacity: 0.78;
    margin-top: 2px;
}

.inspector-details {
    font-family: monospace;
    font-size: 11.5px;
    margin-top: 6px;
    padding: 6px 8px;
    border-left: 2px solid alpha(@borders, 0.85);
    background-color: alpha(@window_fg_color, 0.035);
}

/* Flat Rustic Home / Operator Launcher Page */
.home-card {
    padding: 20px 24px;
    border: 1px solid alpha(@borders, 0.9);
    background-color: alpha(@window_fg_color, 0.025);
    min-width: 560px;
}

.home-title {
    font-family: monospace;
    font-weight: 700;
    font-size: 16px;
}

.home-subtitle {
    font-family: monospace;
    font-size: 11.5px;
    opacity: 0.72;
    margin-bottom: 10px;
}

.home-section {
    font-family: monospace;
    font-weight: 700;
    font-size: 11px;
    opacity: 0.75;
    margin-top: 10px;
    margin-bottom: 2px;
    border-bottom: 1px solid alpha(@borders, 0.55);
    padding-bottom: 2px;
}

.home-label {
    font-family: monospace;
    font-size: 11.5px;
    min-width: 110px;
}

/* Flat Column Header Strip & Tabular / HDF5 / KDiff Cells */
.col-header-bar {
    padding: 4px 8px;
    border-bottom: 1px solid alpha(@borders, 0.9);
    background-color: alpha(@window_fg_color, 0.06);
}

.col-header-cell {
    font-family: monospace;
    font-weight: 700;
    font-size: 11.5px;
    padding: 1px 6px;
    min-width: 110px;
    border-right: 1px solid alpha(@borders, 0.55);
}

.tab-row-num {
    font-family: monospace;
    font-weight: 700;
    font-size: 11.5px;
    padding: 1px 6px;
    min-width: 58px;
    opacity: 0.7;
    border-right: 1px solid alpha(@borders, 0.55);
}

.tab-cell {
    font-family: monospace;
    font-size: 12px;
    padding: 1px 6px;
    min-width: 110px;
    margin-left: 2px;
    border-bottom: 1px solid transparent;
}

.tab-cell:hover {
    border-bottom-color: #b57614;
    background-color: alpha(#b57614, 0.14);
}

.colors-enabled .col-tint-0 { background-color: alpha(#458588, 0.08); }
.colors-enabled .col-tint-1 { background-color: alpha(#79740e, 0.08); }
.colors-enabled .col-tint-2 { background-color: alpha(#8f3f71, 0.08); }
.colors-enabled .col-tint-3 { background-color: alpha(#b57614, 0.08); }

.colors-enabled .diff-same     { background-color: alpha(#689d6a, 0.12); }
.colors-enabled .diff-modified { background-color: alpha(#cc241d, 0.26); font-weight: 700; }
.colors-enabled .diff-missing  { background-color: alpha(#d79921, 0.26); font-weight: 700; }
.diff-unpaired                 { opacity: 0.48; }

.diff-divider {
    min-width: 2px;
    margin: 0 8px;
    background-color: #7c6f64;
}

.col-header-btn {
    font-family: monospace;
    font-weight: 700;
    font-size: 11px;
    padding: 1px 6px;
    min-width: 96px;
    border: 1px solid alpha(@borders, 0.55);
    background-color: alpha(@window_fg_color, 0.04);
}

.col-header-btn:hover {
    border-color: #b57614;
    background-color: alpha(#b57614, 0.14);
}

.col-header-btn.col-header-paired {
    border-bottom: 2px solid #458588;
    background-color: alpha(#458588, 0.16);
}

.col-header-btn.col-header-pending {
    border: 1px solid #d79921;
    background-color: alpha(#d79921, 0.28);
}

.tab-cell-sbs {
    font-family: monospace;
    font-size: 11.5px;
    padding: 1px 6px;
    min-width: 96px;
    margin-left: 2px;
    border-bottom: 1px solid transparent;
}

.tab-cell-sbs:hover {
    border-bottom-color: #b57614;
    background-color: alpha(#b57614, 0.14);
}
)CSS";

} // namespace gnss::ui
