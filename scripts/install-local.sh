#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build"

if [[ ! -d "$BUILD_DIR" ]]; then
  meson setup "$BUILD_DIR" "$ROOT_DIR" --buildtype=release
fi
ninja -C "$BUILD_DIR" tft-linux

mkdir -p "$HOME/.local/bin" \
         "$HOME/.local/share/tft-linux/profiles" \
         "$HOME/.local/share/tft-linux/comps" \
         "$HOME/.local/share/tft-linux/augments" \
         "$HOME/.local/share/applications"

install -m 755 "$BUILD_DIR/tft-linux" "$HOME/.local/bin/tft-linux"
install -m 644 "$ROOT_DIR"/profiles/*.json "$HOME/.local/share/tft-linux/profiles/"
install -m 644 "$ROOT_DIR"/data/comps/*.json "$HOME/.local/share/tft-linux/comps/"
install -m 644 "$ROOT_DIR"/data/augments/*.json "$HOME/.local/share/tft-linux/augments/"
sed "s|^Exec=tft-linux|Exec=$HOME/.local/bin/tft-linux|" \
  "$ROOT_DIR/packaging/tft-linux.desktop" > "$HOME/.local/share/applications/tft-linux.desktop"

echo "Installed tft-linux to $HOME/.local/bin/tft-linux"
echo "Run: tft-linux setup --with-adb   (if you don't have system adb/scrcpy-server yet)"
echo "Run: tft-linux doctor"
echo "Run: tft-linux data update   (overlay: live set + icons from CommunityDragon)"
