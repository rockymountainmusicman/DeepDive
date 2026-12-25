#!/bin/bash
# Makes the Mac installer (run on a Mac, after a Release build):
#   installer/mac/make-pkg.sh <Release folder of the build> <file name> <"Product Name"> <version>
# The Release folder holds VST3/, AU/ and Standalone/ (or the .app files directly). What is there goes into the installer:
#   VST3        /Library/Audio/Plug-Ins/VST3/Umberfield Audio/
#   Audio Unit  /Library/Audio/Plug-Ins/Components/        (macOS only finds Audio Units directly in this folder)
#   app         /Applications/Umberfield Audio/                   (with a Desktop shortcut you can untick)
#   uninstaller /Applications/Umberfield Audio/Umberfield Uninstaller.app, one for all Umberfield Audio products (an older one never replaces a newer one)
# Older copies are removed: a VST3 directly in the VST3 folder, and everything of this product in the uFx Audio folders from before the new name.
set -euo pipefail
rel="$1"; file="$2"; product="$3"; version="$4"
id="com.ufxaudio.$(printf '%s' "$file" | tr '[:upper:]' '[:lower:]' | tr -cd 'a-z0-9')"
here="$(cd "$(dirname "$0")" && pwd)"
work="$(mktemp -d)"; pkgs="$work/pkgs"; mkdir -p "$pkgs" dist
choices=""; lines=""

add_choice() {   # key, title, description, package file
    lines="$lines<line choice=\"$1\"/>"
    choices="$choices<choice id=\"$1\" title=\"$2\" description=\"$3\"><pkg-ref id=\"$id.$1\"/></choice><pkg-ref id=\"$id.$1\" version=\"$version\">$4</pkg-ref>"
}

make_part() {    # key, install folder, scripts folder or "", bundles...
    local key="$1" where="$2" scripts="$3"; shift 3
    local root="$work/root-$key"; mkdir -p "$root"
    for b in "$@"; do
        ditto "$b" "$root/$(basename "$b")"
        codesign --force --deep --sign - "$root/$(basename "$b")"     # ad-hoc: Apple Silicon only runs signed code
        codesign --verify --deep --strict "$root/$(basename "$b")"
    done
    # install where we say, not wherever macOS last saw a copy of the same bundle
    pkgbuild --analyze --root "$root" "$work/$key.plist" >/dev/null
    local i=0
    while /usr/libexec/PlistBuddy -c "Print :$i" "$work/$key.plist" >/dev/null 2>&1; do
        /usr/libexec/PlistBuddy -c "Set :$i:BundleIsRelocatable false" "$work/$key.plist" 2>/dev/null \
            || /usr/libexec/PlistBuddy -c "Add :$i:BundleIsRelocatable bool false" "$work/$key.plist"
        i=$((i + 1))
    done
    local args=(--root "$root" --component-plist "$work/$key.plist" --identifier "$id.$key" --version "$version" --install-location "$where")
    [ -n "$scripts" ] && args+=(--scripts "$scripts")
    pkgbuild "${args[@]}" "$pkgs/$key.pkg"
}

prune_old() {    # script lines: the old folders go when nothing is left in them
    echo 'for d in "/Library/Audio/Plug-Ins/VST3/uFx Audio" "/Applications/uFx Audio"; do'
    echo '    [ -d "$d" ] || continue; [ "$(ls -A "$d")" = .DS_Store ] && rm -f "$d/.DS_Store"; rmdir "$d" 2>/dev/null'
    echo 'done'
}

shopt -s nullglob
vst3=("$rel"/VST3/*.vst3); au=("$rel"/AU/*.component); apps=("$rel"/Standalone/*.app "$rel"/*.app)

if [ ${#vst3[@]} -gt 0 ]; then
    s="$work/scripts-vst3"; mkdir -p "$s"
    { echo '#!/bin/bash'; for v in "${vst3[@]}"; do echo "rm -rf \"/Library/Audio/Plug-Ins/VST3/$(basename "$v")\" \"/Library/Audio/Plug-Ins/VST3/uFx Audio/$(basename "$v")\""; done; prune_old; echo 'exit 0'; } > "$s/preinstall"
    chmod +x "$s/preinstall"
    make_part vst3 "/Library/Audio/Plug-Ins/VST3/Umberfield Audio" "$s" "${vst3[@]}"
    add_choice vst3 "VST3 plugin" "For Cubase, Reaper, Ableton Live, Studio One and other VST3 programs." vst3.pkg
fi
if [ ${#au[@]} -gt 0 ]; then
    make_part au "/Library/Audio/Plug-Ins/Components" "" "${au[@]}"
    add_choice au "Audio Unit plugin" "For Logic Pro, GarageBand and MainStage." au.pkg
fi
if [ ${#apps[@]} -gt 0 ]; then
    s="$work/scripts-app"; mkdir -p "$s"
    { echo '#!/bin/bash'
      echo 'user="$(stat -f %Su /dev/console)"; home=""'
      echo '[ -z "$user" ] || [ "$user" = root ] || home="$(dscl . -read "/Users/$user" NFSHomeDirectory | sed "s/^NFSHomeDirectory: //")"'
      for a in "${apps[@]}"; do n="$(basename "$a" .app)"
          echo "rm -rf \"/Applications/uFx Audio/$n.app\""
          # a Desktop shortcut to the old place now leads to the new one
          echo "[ -n \"\$home\" ] && [ \"\$(readlink \"\$home/Desktop/$n\")\" = \"/Applications/uFx Audio/$n.app\" ] && sudo -u \"\$user\" ln -sfn \"/Applications/Umberfield Audio/$n.app\" \"\$home/Desktop/$n\""; done
      prune_old; echo 'exit 0'; } > "$s/preinstall"
    chmod +x "$s/preinstall"
    make_part app "/Applications/Umberfield Audio" "$s" "${apps[@]}"
    add_choice app "Standalone app" "Runs without a DAW. Installed in Applications, in the Umberfield Audio folder." app.pkg

    s="$work/scripts-desktop"; mkdir -p "$s"
    { echo '#!/bin/bash'
      echo 'user="$(stat -f %Su /dev/console)"; [ -z "$user" ] || [ "$user" = root ] && exit 0'
      echo 'home="$(dscl . -read "/Users/$user" NFSHomeDirectory | sed "s/^NFSHomeDirectory: //")"'
      for a in "${apps[@]}"; do n="$(basename "$a" .app)"
          echo "[ -d \"/Applications/Umberfield Audio/$n.app\" ] && sudo -u \"\$user\" ln -sfn \"/Applications/Umberfield Audio/$n.app\" \"\$home/Desktop/$n\""; done
      echo 'exit 0'; } > "$s/postinstall"
    chmod +x "$s/postinstall"
    pkgbuild --nopayload --scripts "$s" --identifier "$id.desktop" --version "$version" "$pkgs/desktop.pkg"
    add_choice desktop "Desktop shortcut" "Puts a shortcut to the standalone app on your Desktop." desktop.pkg
fi
[ -n "$lines" ] || { echo "Nothing to install was found in $rel" >&2; exit 1; }

bash "$here/../uninstaller/mac/make-app.sh" "$work/uninstaller"
uv="$(cat "$here/../uninstaller/version.txt")"
s="$work/scripts-uninstaller"; mkdir -p "$s"      # the new one also finds products in the old folders
{ echo '#!/bin/bash'; echo 'rm -rf "/Applications/uFx Audio/uFx Uninstaller.app"'; prune_old; echo 'exit 0'; } > "$s/preinstall"; chmod +x "$s/preinstall"
( id=com.ufxaudio; version="$uv"; make_part uninstaller "/Applications/Umberfield Audio" "$s" "$work/uninstaller/Umberfield Uninstaller.app" )
lines="$lines<line choice=\"uninstaller\"/>"
choices="$choices<choice id=\"uninstaller\" title=\"Umberfield Uninstaller\" description=\"Removes any or all Umberfield Audio products later. In Applications, in the Umberfield Audio folder.\" enabled=\"false\" selected=\"true\"><pkg-ref id=\"com.ufxaudio.uninstaller\"/></choice><pkg-ref id=\"com.ufxaudio.uninstaller\" version=\"$uv\">uninstaller.pkg</pkg-ref>"

# the Umberfield Audio picture in the corner of the installer window
mkdir -p "$work/resources"; cp "$here/Umberfield.png" "$work/resources/"

cat > "$work/distribution.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
  <title>$product</title>
  <background file="Umberfield.png" mime-type="image/png" alignment="bottomleft" scaling="none"/>
  <background-darkAqua file="Umberfield.png" mime-type="image/png" alignment="bottomleft" scaling="none"/>
  <options customize="always" require-scripts="false" hostArchitectures="arm64,x86_64"/>
  <domains enable_localSystem="true" enable_anywhere="false" enable_currentUserHome="false"/>
  <volume-check><allowed-os-versions><os-version min="11.0"/></allowed-os-versions></volume-check>
  <choices-outline>$lines</choices-outline>
  $choices
</installer-gui-script>
XML
productbuild --distribution "$work/distribution.xml" --package-path "$pkgs" --resources "$work/resources" "dist/$file-Mac.pkg"
rm -rf "$work"
echo "Made dist/$file-Mac.pkg"
