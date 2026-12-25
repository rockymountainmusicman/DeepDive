#!/bin/bash
# Makes the Linux package after a Release build (a .tar.gz keeps the programs executable, which a plain GitHub download does not):
#   installer/linux/make-tar.sh <Release folder of the build> <file name>
# The Release folder holds VST3/ and Standalone/ (or the programs directly). The package holds them and install.sh.
set -euo pipefail
rel="$1"; file="$2"; here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
work="$(mktemp -d)"; out="$work/$file"; mkdir -p "$out" dist
shopt -s nullglob
vst3=("$rel"/VST3/*.vst3)
[ ${#vst3[@]} -gt 0 ] && { mkdir -p "$out/VST3"; cp -R "${vst3[@]}" "$out/VST3/"; }

# each standalone program gets its own folder. Programs named in HELPERS (for example a scanner) go in with it.
from="$rel/Standalone"; [ -d "$from" ] || from="$rel"
helpers=" ${HELPERS:-} "
for p in "$from"/*; do
    n="$(basename "$p")"
    [ -f "$p" ] && [ -x "$p" ] || continue
    case "$helpers" in *" $n "*) continue;; esac
    mkdir -p "$out/Apps/$n"; cp "$p" "$out/Apps/$n/$n"; strip --strip-unneeded "$out/Apps/$n/$n"
    for h in ${HELPERS:-}; do [ -f "$from/$h" ] && cp "$from/$h" "$out/Apps/$n/$h"; done
    icon="$here/../../icon.png"; [ -f "$icon" ] && cp "$icon" "$out/Apps/$n/icon.png"
done
[ -d "$out/VST3" ] || [ -d "$out/Apps" ] || { echo "Nothing to install was found in $rel" >&2; exit 1; }
find "$out/VST3" -name '*.so' -exec strip --strip-unneeded {} + 2>/dev/null || true
# the uninstaller for all Umberfield Audio products, which install.sh puts in the applications menu
un="$here/../uninstaller"; mkdir -p "$out/Umberfield Uninstaller"
cp "$un/uninstall.sh" "$un/products.txt" "$un/version.txt" "$out/Umberfield Uninstaller/"; cp "$un/linux/Umberfield.png" "$out/Umberfield Uninstaller/icon.png"
cp "$here/install.sh" "$out/"; chmod +x "$out/install.sh"
tar -C "$work" -czf "dist/$file-Linux.tar.gz" "$file"
rm -rf "$work"
echo "Made dist/$file-Linux.tar.gz"
