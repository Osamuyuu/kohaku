#!/bin/bash
# Kohaku for macOS: download the latest release and install it for the current user (no admin password).
#   curl -fsSL https://raw.githubusercontent.com/Osamuyuu/kohaku/main/install-mac.sh | bash
# Files downloaded with curl are not quarantined by macOS, so Gatekeeper does not block the plug-ins.
set -e
URL="https://github.com/Osamuyuu/kohaku/releases/latest/download/Kohaku-mac.zip"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "Downloading Kohaku..."
curl -fsSL "$URL" -o "$TMP/Kohaku-mac.zip"
ditto -x -k "$TMP/Kohaku-mac.zip" "$TMP"

mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/Kohaku.vst3" "$AU_DIR/Kohaku.component"
cp -R "$TMP/Kohaku-mac/Kohaku.vst3" "$VST3_DIR/"
cp -R "$TMP/Kohaku-mac/Kohaku.component" "$AU_DIR/"
xattr -dr com.apple.quarantine "$VST3_DIR/Kohaku.vst3" "$AU_DIR/Kohaku.component" 2>/dev/null || true
killall -9 AudioComponentRegistrar 2>/dev/null || true

echo "[OK] Kohaku installed:"
echo "  $VST3_DIR/Kohaku.vst3"
echo "  $AU_DIR/Kohaku.component"
for f in /Library/Audio/Plug-Ins/VST3/Kohaku.vst3 /Library/Audio/Plug-Ins/Components/Kohaku.component; do
    if [ -e "$f" ]; then
        echo "Note: an older copy is also in $f - remove it with:  sudo rm -rf \"$f\""
    fi
done
echo "Restart Studio One / Logic."
