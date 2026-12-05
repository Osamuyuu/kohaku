#!/bin/bash
# Kohaku installer for macOS: copies the plug-ins into your user plug-in folders (no admin password needed).
cd "$(dirname "$0")" || exit 1
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"

if [ ! -d "Kohaku.vst3" ] || [ ! -d "Kohaku.component" ]; then
    echo "[FAIL] Kohaku.vst3 / Kohaku.component not found next to this script."
    read -n 1 -s -r -p "Press any key to close"; echo
    exit 1
fi

mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/Kohaku.vst3" "$AU_DIR/Kohaku.component"
cp -R "Kohaku.vst3" "$VST3_DIR/" && cp -R "Kohaku.component" "$AU_DIR/"

# Files downloaded from the internet are quarantined by macOS (the plug-ins are not notarized).
xattr -dr com.apple.quarantine "$VST3_DIR/Kohaku.vst3" "$AU_DIR/Kohaku.component" 2>/dev/null
# Let macOS re-read the list of Audio Units.
killall -9 AudioComponentRegistrar 2>/dev/null

if [ -d "$VST3_DIR/Kohaku.vst3" ] && [ -d "$AU_DIR/Kohaku.component" ]; then
    echo "[OK] Installed:"
    echo "  $VST3_DIR/Kohaku.vst3"
    echo "  $AU_DIR/Kohaku.component"
    echo "Restart Studio One / Logic. Look for Kohaku (vendor: Osamuyuu)."
else
    echo "[FAIL] Copy failed."
fi
read -n 1 -s -r -p "Press any key to close"; echo
