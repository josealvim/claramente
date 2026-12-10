#!/usr/bin/env bash
# install.sh — install clearly and optionally set up systemd user service
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BINARY="${SCRIPT_DIR}/claramente"
INSTALL_DIR="$HOME/.local/bin"
SERVICE_SRC="${SCRIPT_DIR}/claramente.service"
SERVICE_DST="$HOME/.config/systemd/user/claramente.service"

# Ensure binary exists
if [ ! -f "$BINARY" ]; then
    echo "claramente: binary not found. Run ./build.sh first."
    exit 1
fi

# Ensure install directory exists
mkdir -p "$INSTALL_DIR"

# Copy binary
cp "$BINARY" "$INSTALL_DIR/claramente"
chmod +x "$INSTALL_DIR/claramente"
echo "claramente: installed to $INSTALL_DIR/claramente"

# Install systemd user service (if service file exists)
if [ -f "$SERVICE_SRC" ]; then
    mkdir -p "$HOME/.config/systemd/user"
    cp "$SERVICE_SRC" "$SERVICE_DST"
    echo "claramente: installed systemd user service to $SERVICE_DST"

    systemctl --user daemon-reload
    echo "claramente: systemd daemon reloaded"

    echo ""
    echo "To start the service:"
    echo "  systemctl --user enable --now claramente"
    echo ""
    echo "To check status:"
    echo "  systemctl --user status claramente"
else
    echo "claramente: no service file found, skipping systemd setup"
fi

echo ""
echo "claramente: installation complete."
echo "To run without systemd, run: $INSTALL_DIR/claramente"