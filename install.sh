#!/usr/bin/env bash
set -euo pipefail

REPO="https://github.com/ianmcman/VIAL-TUI.git"
BIN_NAME="kb-macro"
INSTALL_DIR="$HOME/.local/bin"
UDEV_RULE='SUBSYSTEM=="hidraw", ATTRS{idVendor}=="d010", ATTRS{idProduct}=="1601", MODE="0660", GROUP="plugdev"'
UDEV_PATH="/etc/udev/rules.d/99-doio-kb16.rules"

info()  { printf '\033[1;34m=>\033[0m %s\n' "$*"; }
ok()    { printf '\033[1;32m✓\033[0m %s\n' "$*"; }
warn()  { printf '\033[1;33m!\033[0m %s\n' "$*"; }
die()   { printf '\033[1;31mError:\033[0m %s\n' "$*" >&2; exit 1; }

# --- dependencies ---
install_deps() {
    if command -v pacman &>/dev/null; then
        info "Installing dependencies via pacman..."
        sudo pacman -S --needed --noconfirm hidapi ncurses gcc git
    elif command -v apt-get &>/dev/null; then
        info "Installing dependencies via apt..."
        sudo apt-get install -y libhidapi-dev libncurses-dev gcc git
    else
        die "Unsupported package manager. Install hidapi, ncurses, gcc, and git manually, then re-run."
    fi
}

missing_deps=0
for cmd in gcc git; do
    command -v "$cmd" &>/dev/null || missing_deps=1
done
# check for hidapi header as a proxy for the lib being present
if ! pkg-config --exists hidapi-hidraw 2>/dev/null && \
   ! find /usr/include /usr/local/include -name 'hidapi.h' 2>/dev/null | grep -q .; then
    missing_deps=1
fi

if [[ $missing_deps -eq 1 ]]; then
    install_deps
else
    ok "Dependencies already present"
fi

# --- clone & build ---
TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

info "Cloning $REPO..."
git clone --depth=1 "$REPO" "$TMPDIR/kb-macro"

info "Building..."
gcc -o "$TMPDIR/kb-macro/$BIN_NAME" "$TMPDIR/kb-macro/kb-macro.c" -lhidapi-hidraw -lncurses

# --- install binary ---
mkdir -p "$INSTALL_DIR"
cp "$TMPDIR/kb-macro/$BIN_NAME" "$INSTALL_DIR/$BIN_NAME"
ok "Installed to $INSTALL_DIR/$BIN_NAME"

# warn if not in PATH
if ! echo "$PATH" | tr ':' '\n' | grep -qx "$INSTALL_DIR"; then
    warn "$INSTALL_DIR is not in your PATH."
    warn "Add this to your shell config:  export PATH=\"\$HOME/.local/bin:\$PATH\""
fi

# --- udev rule (optional) ---
echo
read -r -p "Set up udev rule so keyboard is accessible without sudo? [Y/n] " reply
reply="${reply:-Y}"
if [[ "$reply" =~ ^[Yy]$ ]]; then
    echo "$UDEV_RULE" | sudo tee "$UDEV_PATH" >/dev/null
    sudo udevadm control --reload
    sudo udevadm trigger
    ok "udev rule installed at $UDEV_PATH"
    if ! groups "$USER" | grep -qw plugdev; then
        sudo usermod -aG plugdev "$USER"
        warn "Added $USER to the plugdev group — log out and back in for it to take effect."
    fi
else
    warn "Skipped udev rule. You may need to run kb-macro with sudo."
fi

echo
ok "Done! Run: kb-macro"
