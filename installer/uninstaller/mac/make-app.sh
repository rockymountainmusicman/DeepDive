#!/bin/bash
# Makes "Umberfield Uninstaller.app" (run on a Mac): make-app.sh <folder to put it in>
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; app="$1/Umberfield Uninstaller.app"; version="$(cat "$here/../version.txt")"
mkdir -p "$1"; rm -rf "$app"
osacompile -o "$app" "$here/main.applescript"
cp "$here/../uninstall.sh" "$here/../products.txt" "$app/Contents/Resources/"
cp "$here/Umberfield.icns" "$app/Contents/Resources/applet.icns"; rm -f "$app/Contents/Resources/Assets.car"
p="$app/Contents/Info.plist"
put() { /usr/libexec/PlistBuddy -c "Set :$1 $3" "$p" 2>/dev/null || /usr/libexec/PlistBuddy -c "Add :$1 $2 $3" "$p"; }
put CFBundleIdentifier string com.ufxaudio.uninstaller
put CFBundleShortVersionString string "$version"
put CFBundleVersion string "$version"
put CFBundleIconFile string applet
/usr/libexec/PlistBuddy -c "Delete :CFBundleIconName" "$p" 2>/dev/null || true
for f in Documents Desktop; do put "NS${f}FolderUsageDescription" string "To find, save and remove the Umberfield Audio files you choose."; done
echo "Made $app"
