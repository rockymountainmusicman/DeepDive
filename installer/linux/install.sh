#!/bin/bash
# Installs this uFx Audio product for the current user (no root needed):
#   VST3   ~/.vst3/uFx Audio/
#   app    ~/.local/share/uFx Audio/<name>/   with an entry in the applications menu
#   and "uFx Uninstaller" in the applications menu, which removes any or all uFx Audio products
# ./install.sh              install (asks about a Desktop shortcut if there is a standalone app)
# ./install.sh --desktop    install with a Desktop shortcut, without asking    (--no-desktop: without one)
# ./install.sh --uninstall  remove it again (your presets, rigs and sessions stay)
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
mode="${1:-}"
case "$mode" in ""|--desktop|--no-desktop|--uninstall) ;; *) sed -n '2,9p' install.sh; exit 1;; esac

data="${XDG_DATA_HOME:-$HOME/.local/share}"
vst3="$HOME/.vst3"; apps="$data/uFx Audio"; menu="$data/applications"
desk="$(xdg-user-dir DESKTOP 2>/dev/null || true)"; [ -n "$desk" ] && [ "$desk" != "$HOME" ] || desk="$HOME/Desktop"

id_of() { printf 'ufxaudio-%s.desktop' "$(printf '%s' "$1" | tr '[:upper:] ' '[:lower:]-' | tr -cd 'a-z0-9-')"; }

shopt -s nullglob
for p in VST3/*.vst3; do
    n="$(basename "$p")"
    rm -rf "${vst3:?}/uFx Audio/$n" "${vst3:?}/$n"            # "$vst3/$n": a copy from before the uFx Audio folder
    [ "$mode" = --uninstall ] && { echo "Removed $n"; continue; }
    mkdir -p "$vst3/uFx Audio"; cp -R "$p" "$vst3/uFx Audio/"
    echo "Installed $vst3/uFx Audio/$n"
done

for d in Apps/*/; do
    n="$(basename "$d")"; f="$(id_of "$n")"
    rm -rf "${apps:?}/$n" "${menu:?}/$f"
    [ "$mode" = --uninstall ] && { rm -f "$desk/$f"; echo "Removed $n"; continue; }
    mkdir -p "$apps" "$menu"; cp -R "$d" "$apps/$n"; chmod +x "$apps/$n/$n"
    icon=""; [ -f "$apps/$n/icon.png" ] && icon="Icon=$apps/$n/icon.png"
    printf '[Desktop Entry]\nType=Application\nName=%s\nComment=uFx Audio\nExec="%s"\n%s\nTerminal=false\nCategories=AudioVideo;Audio;\n' \
        "$n" "$apps/$n/$n" "$icon" | sed '/^$/d' > "${menu:?}/$f"
    chmod +x "${menu:?}/$f"
    echo "Installed $apps/$n (also in the applications menu)"
    want=n
    if [ "$mode" = --desktop ]; then want=y
    elif [ -z "$mode" ] && [ -t 0 ]; then read -r -p "Put a $n shortcut on the Desktop? [y/N] " want; fi
    case "$want" in [yY]*) mkdir -p "$desk"; cp "$menu/$f" "$desk/$f"; chmod +x "$desk/$f"
        gio set "$desk/$f" metadata::trusted true 2>/dev/null || true; echo "Put a shortcut on the Desktop";; esac
done

# the uninstaller is shared by all uFx Audio products: the newest one stays, and it goes when the last product goes
un="$apps/uFx Uninstaller"
if [ "$mode" = --uninstall ]; then
    [ ! -f "$un/uninstall.sh" ] || bash "$un/uninstall.sh" finish || true
    rmdir "$vst3/uFx Audio" "$apps" 2>/dev/null || true
elif [ -d "uFx Uninstaller" ]; then
    new="$(cat "uFx Uninstaller/version.txt")"; have="$(cat "$un/version.txt" 2>/dev/null || echo 0)"
    if [ "$(printf '%s\n%s\n' "$have" "$new" | sort -V | tail -n 1)" = "$new" ]; then
        rm -rf "${un:?}"; mkdir -p "$apps" "$menu"; cp -R "uFx Uninstaller" "$un"; chmod +x "$un/uninstall.sh"
        printf '[Desktop Entry]\nType=Application\nName=uFx Uninstaller\nComment=Remove uFx Audio products\nExec=bash "%s"\nIcon=%s\nTerminal=false\nCategories=AudioVideo;Audio;\n' \
            "$un/uninstall.sh" "$un/icon.png" > "$menu/ufxaudio-uninstaller.desktop"
        chmod +x "$menu/ufxaudio-uninstaller.desktop"
    fi
    echo "To remove uFx Audio products later, open uFx Uninstaller in the applications menu"
fi
