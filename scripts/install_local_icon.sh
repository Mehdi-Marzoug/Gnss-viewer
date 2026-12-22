#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SVG_SRC="${REPO_DIR}/data/icons/hicolor/scalable/apps/org.gnss.Viewer.svg"
DESKTOP_SRC="${REPO_DIR}/data/org.gnss.Viewer.desktop"
BIN_PATH="${REPO_DIR}/build-linux/gnss-viewer"

ICON_BASE="${HOME}/.local/share/icons/hicolor"
APP_DIR="${HOME}/.local/share/applications"

mkdir -p "${ICON_BASE}/scalable/apps" "${ICON_BASE}/128x128/apps" "${APP_DIR}"

cp "${SVG_SRC}" "${ICON_BASE}/scalable/apps/org.gnss.Viewer.svg"

# Render a 128x128 PNG fallback (WSLg Windows taskbar requires PNG or cached desktop icon)
if command -v rsvg-convert >/dev/null 2>&1; then
    rsvg-convert -w 128 -h 128 "${SVG_SRC}" -o "${ICON_BASE}/128x128/apps/org.gnss.Viewer.png"
elif command -v python3 >/dev/null 2>&1; then
    python3 - "${SVG_SRC}" "${ICON_BASE}/128x128/apps/org.gnss.Viewer.png" <<'PY' || true
import sys
import gi
gi.require_version("GdkPixbuf", "2.0")
from gi.repository import GdkPixbuf
pixbuf = GdkPixbuf.Pixbuf.new_from_file_at_scale(sys.argv[1], 128, 128, True)
pixbuf.savev(sys.argv[2], "png", [], [])
PY
fi

# Install desktop entry pointing to the built binary (and absolute PNG icon for WSLg)
if [ -f "${ICON_BASE}/128x128/apps/org.gnss.Viewer.png" ]; then
    sed -e "s|Exec=gnss-viewer %F|Exec=${BIN_PATH} %F|" \
        -e "s|Icon=org.gnss.Viewer|Icon=${ICON_BASE}/128x128/apps/org.gnss.Viewer.png|" \
        "${DESKTOP_SRC}" > "${APP_DIR}/org.gnss.Viewer.desktop"
else
    sed "s|Exec=gnss-viewer %F|Exec=${BIN_PATH} %F|" "${DESKTOP_SRC}" > "${APP_DIR}/org.gnss.Viewer.desktop"
fi

if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t "${ICON_BASE}" 2>/dev/null || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "${APP_DIR}" 2>/dev/null || true
fi

echo "Installed icons and desktop entry:"
ls -la "${ICON_BASE}/scalable/apps/org.gnss.Viewer.svg" \
       "${ICON_BASE}/128x128/apps/org.gnss.Viewer.png" \
       "${APP_DIR}/org.gnss.Viewer.desktop" 2>&1 || true
