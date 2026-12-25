#!/bin/bash
# The Umberfield Uninstaller for Linux, and the part of the Mac uninstaller that finds and removes files. Written for bash 3.2 (the Mac's).
#   uninstall.sh                      asks what to remove (in windows if zenity is there, else in the terminal)
#   uninstall.sh list                 the Umberfield Audio products found here: id|name
#   uninstall.sh show CLASS ID...     what is there. CLASS: programs system settings library sessions
#   uninstall.sh zip FILE CLASS,.. ID...   saves library and/or sessions in a new zip, and checks it
#   uninstall.sh remove CLASS ID...   removes it; library and sessions go to the Trash. "system" (Mac) needs root
#   uninstall.sh finish               removes the empty Umberfield folders, and this uninstaller once no product is left
# The maker was called uFx Audio before: what is still in the old uFx folders is found and removed as well.
# It only touches the places in products.txt and the ones built below. It never follows a link out of them.
set -uo pipefail
export LC_ALL="${LC_ALL:-${LANG:-C.UTF-8}}"

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
list="$here/products.txt"
mac=""; [ "$(uname -s)" = Darwin ] && mac=1
home="${HOME:-}"; [ -n "$home" ] || [ -z "$mac" ] || [ "$(id -u)" != 0 ] || home=/var/root; home="${home%/}"
case "$home" in /?*) ;; *) echo "No home folder" >&2; exit 1;; esac

xdg_dir() {   # the user's own Documents or Desktop folder, wherever they put it
    local d; d="$(xdg-user-dir "$1" 2>/dev/null || true)"; d="${d%/}"
    if [ -n "$d" ] && [ "$d" != "$home" ]; then printf '%s' "$d"; else printf '%s' "$home/$2"; fi
}
if [ -n "$mac" ]; then
    appdata="$home/Library"; docs="$home/Documents"; desk="$home/Desktop"
    vst3="/Library/Audio/Plug-Ins/VST3"; au="/Library/Audio/Plug-Ins/Components"; apps="/Applications/Umberfield Audio"; oldapps="/Applications/uFx Audio"; menu=""
else
    data="${XDG_DATA_HOME:-$home/.local/share}"; data="${data%/}"
    appdata="$home/.config"; docs="$(xdg_dir DOCUMENTS Documents)"; desk="$(xdg_dir DESKTOP Desktop)"
    vst3="$home/.vst3"; au=""; apps="$data/Umberfield Audio"; oldapps="$data/uFx Audio"; menu="$data/applications"
fi
self_name="Umberfield Uninstaller"; old_name="uFx Uninstaller"
vendors='Umberfield Audio|uFx|uFx Audio|SparkAudio|(OctaveFuzz|GoldDrive|TheHorseman|TheKing|TheSculptor|TheSteward|TheWorkshop|uF76) Audio'

# ---- the products
P_ID=""; P_NAME=""; P_FILE=""; P_SET=""; P_LIB=""; P_SES=""
ids() { local id rest; while IFS='|' read -r id rest; do case "$id" in ""|\#*) ;; *) echo "$id";; esac; done < "$list"; }
load() {      # sets P_* for one id; fails for an id that is not in the list
    local id name file appid set lib ses
    while IFS='|' read -r id name file appid set lib ses; do
        [ "$id" = "$1" ] || continue
        P_ID="$id"; P_NAME="$name"; P_FILE="$file"; P_SET="$set"; P_LIB="$lib"; P_SES="${ses%$'\r'}"
        [ -n "$name" ] && [ -n "$file" ]; return
    done < "$list"
    echo "Unknown product: $1" >&2; return 1
}
low() { printf '%s' "$1" | tr '[:upper:]' '[:lower:]'; }
desktop_id() { printf 'ufxaudio-%s.desktop' "$(printf '%s' "$1" | tr '[:upper:] ' '[:lower:]-' | tr -cd 'a-z0-9-')"; }

there() { [ -e "$1" ] || [ -L "$1" ]; }
emit() { local p; for p in "$@"; do there "$p" && printf '%s\n' "$p"; done; return 0; }
bundle_id() { /usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$1/Contents/Info.plist" 2>/dev/null; }
ours() {      # a plugin outside our own folders is only ours if it says so itself
    if [ -n "$mac" ]; then case "$(bundle_id "$1")" in com.ufxaudio.*) return 0;; esac; return 1; fi
    grep -qE "\"Vendor\": *\"($vendors)\"" "$1/Contents/Resources/moduleinfo.json" 2>/dev/null
}
emit_ours() { local p; for p in "$@"; do there "$p" && [ ! -L "$p" ] && ours "$p" && printf '%s\n' "$p"; done; return 0; }
expand() {    # "a:x;d:y" -> the paths that are there
    local rest="$1;" part p
    while [ -n "$rest" ]; do
        part="${rest%%;*}"; rest="${rest#*;}"
        case "$part" in a:?*) p="$appdata/${part#a:}";; d:?*) p="$docs/${part#d:}";; *) continue;; esac
        emit "$p"
    done
}

paths() {     # CLASS: what the loaded product has, one path on each line
    local f="$P_FILE" n="$P_NAME" b; b="com.ufxaudio.$(low "$P_ID")"
    case "$1" in
    programs)                                  # what the user can remove without a password
        if [ -n "$mac" ]; then
            if [ -L "$desk/$f" ]; then case "$(readlink "$desk/$f")" in "$apps/"*|"$oldapps/"*) echo "$desk/$f";; esac; fi
            emit_ours "$home/Library/Audio/Plug-Ins/VST3/$f.vst3" "$home/Library/Audio/Plug-Ins/VST3/Umberfield Audio/$f.vst3" \
                      "$home/Library/Audio/Plug-Ins/VST3/uFx Audio/$f.vst3" \
                      "$home/Library/Audio/Plug-Ins/Components/$f.component"
        else
            emit "$vst3/Umberfield Audio/$f.vst3" "$vst3/uFx Audio/$f.vst3"; emit_ours "$vst3/$f.vst3"
            emit "$apps/$f" "$oldapps/$f" "$menu/$(desktop_id "$f")" "$desk/$(desktop_id "$f")"
        fi;;
    system)                                    # Mac: what the installer put there as administrator
        [ -n "$mac" ] || return 0
        emit "$vst3/Umberfield Audio/$f.vst3" "$vst3/uFx Audio/$f.vst3" "$apps/$f.app" "$oldapps/$f.app"; emit_ours "$vst3/$f.vst3" "$au/$f.component";;
    settings)
        expand "$P_SET"
        if [ -n "$mac" ]; then
            emit "$appdata/Application Support/$f/$f.settings" "$appdata/Preferences/$b.plist" "$appdata/Caches/$b" \
                 "$appdata/HTTPStorages/$b" "$appdata/Saved Application State/$b.savedState" "$appdata/WebKit/$b"
        else emit "$appdata/$f.settings"; fi;;
    library)
        for b in "Umberfield Presets" "uFx Presets"; do emit "$docs/$b/$n"; [ "$n" = "$f" ] || emit "$docs/$b/$f"; done
        expand "$P_LIB";;
    sessions) expand "$P_SES";;
    *) echo "Unknown class: $1" >&2; return 1;;
    esac
}
receipts() { pkgutil --pkgs 2>/dev/null | grep -E "^com\.ufxaudio\.$(low "$P_ID")\.(vst3|au|app|desktop)$"; }
installed() { [ -n "$(paths programs; paths system)" ]; }
found() { local id; for id in $(ids); do load "$id" || continue
              [ -n "$(paths programs; paths system; paths settings; paths library; paths sessions)" ] && printf '%s|%s\n' "$id" "$P_NAME"; done; return 0; }

# ---- removing
allowed() {   # the last check before anything goes: a full path, strictly inside one of the places we use
    case "/$1/" in */../*|*/./*|*//?*//*) return 1;; esac
    local base
    for base in "$appdata" "$docs" "$desk" "$vst3" "$apps" "$oldapps" "$menu" "$au" "$home/Library/Audio/Plug-Ins"; do
        [ -n "$base" ] || continue
        case "$1" in "$base/"?*) [ "$1" != "$vst3/Umberfield Audio" ] && [ "$1" != "$vst3/uFx Audio" ] && return 0;; esac
    done
    return 1
}
failed=0
wipe() {
    allowed "$1" || { echo "Left alone: $1" >&2; failed=1; return; }
    if rm -rf -- "$1" 2>/dev/null && ! there "$1"; then echo "Removed $1"; else echo "Could not remove $1" >&2; failed=1; fi
}
urlencode() { local LC_ALL=C s="$1" i c; for ((i = 0; i < ${#s}; i++)); do c="${s:i:1}"
                  case "$c" in [a-zA-Z0-9/._~-]) printf '%s' "$c";; *) printf '%%%02X' "$(( $(printf '%d' "'$c") & 255 ))";; esac; done; }
trash() {
    allowed "$1" || { echo "Left alone: $1" >&2; failed=1; return; }
    if [ -n "$mac" ]; then
        osascript -l JavaScript -e 'function run(a) { ObjC.import("Foundation");
            if (!$.NSFileManager.defaultManager.trashItemAtURLResultingItemURLError($.NSURL.fileURLWithPath(a[0]), null, null)) throw new Error("no"); }' "$1" >/dev/null 2>&1
    else
        local t="$data/Trash" n k; n="$(basename "$1")"; k="$n"; local i=2
        mkdir -p "$t/files" "$t/info" || { failed=1; return; }
        while there "$t/files/$k" || there "$t/info/$k.trashinfo"; do k="$n $i"; i=$((i + 1)); done
        printf '[Trash Info]\nPath=%s\nDeletionDate=%s\n' "$(urlencode "$1")" "$(date +%Y-%m-%dT%H:%M:%S)" > "$t/info/$k.trashinfo" \
            && mv -- "$1" "$t/files/$k" 2>/dev/null || rm -f "$t/info/$k.trashinfo"
    fi
    if there "$1"; then echo "Could not move to the Trash: $1" >&2; failed=1; else echo "Moved to the Trash: $1"; fi
}
prune() { [ -d "$1" ] && [ ! -L "$1" ] || return 0; [ -n "$mac" ] && [ "$(ls -A "$1")" = .DS_Store ] && rm -f "$1/.DS_Store"; rmdir "$1" 2>/dev/null; return 0; }
each_line() { local p; while IFS= read -r p; do [ -n "$p" ] && "$1" "$p"; done; }

remove() {    # CLASS ID...
    local class="$1" id r x; shift
    for id in "$@"; do
        load "$id" || { failed=1; continue; }
        case "$class" in
            library|sessions) each_line trash < <(paths "$class");;
            system) each_line wipe < <(paths system)
                    [ -n "$mac" ] && for r in $(receipts); do pkgutil --forget "$r" >/dev/null 2>&1; done;;
            settings) each_line wipe < <(paths settings)
                    [ -n "$mac" ] && defaults delete "com.ufxaudio.$(low "$P_ID")" >/dev/null 2>&1;;
            programs) [ -n "$mac" ] && tccutil reset All "com.ufxaudio.$(low "$P_ID")" >/dev/null 2>&1   # its microphone permission
                    each_line wipe < <(paths programs);;
            *) echo "Unknown class: $class" >&2; failed=1; return;;
        esac
        for x in "$appdata/$P_FILE" "$appdata/Application Support/$P_FILE" "$docs/Umberfield Presets" "$docs/uFx Presets"; do prune "$x"; done
    done
    for x in "$appdata/uFx" "$appdata/uFx Audio" "$appdata/Umberfield Audio"; do prune "$x"; done
}

any_installed() { local id; for id in $(ids); do load "$id" && installed && return 0; done
                  # something newer than this list may live in our folders too
                  local p; for p in "$vst3/Umberfield Audio"/*.vst3 "$vst3/uFx Audio"/*.vst3 "$apps"/* "$oldapps"/*; do there "$p" || continue
                      case "$(basename "$p")" in "$self_name"|"$self_name.app"|"$old_name"|"$old_name.app") ;; *) return 0;; esac; done; return 1; }
finish() {
    if ! any_installed; then
        if [ -n "$mac" ]; then
            [ "$(id -u)" = 0 ] && { wipe "$apps/$self_name.app"; there "$oldapps/$old_name.app" && wipe "$oldapps/$old_name.app"; pkgutil --forget com.ufxaudio.uninstaller >/dev/null 2>&1; }
        else
            local p; for p in "$apps/$self_name" "$oldapps/$old_name" "$menu/ufxaudio-uninstaller.desktop"; do there "$p" && wipe "$p"; done
        fi
    fi
    prune "$vst3/Umberfield Audio"; prune "$vst3/uFx Audio"; prune "$apps"; prune "$oldapps"
}

# ---- saving in a zip
save_zip() {  # FILE CLASSES ID...
    local out="$1" classes="$2" id c p stage n m; shift 2
    there "$out" && { echo "$out is there already" >&2; return 1; }
    stage="$(mktemp -d)" || return 1
    mkdir "$stage/z"
    for id in "$@"; do load "$id" || { rm -rf "$stage"; return 1; }
        for c in library sessions; do case ",$classes," in *",$c,"*) ;; *) continue;; esac
            while IFS= read -r p; do
                case "$p" in "$docs/"*) n="Documents/${p#"$docs/"}";; "$appdata/"*) n="App data/${p#"$appdata/"}";; *) rm -rf "$stage"; return 1;; esac
                [ -L "$stage/z/$n" ] && continue
                mkdir -p "$(dirname "$stage/z/$n")" && ln -s "$p" "$stage/z/$n" || { rm -rf "$stage"; return 1; }
            done < <(paths "$c")
        done
    done
    cat > "$stage/z/HOW TO RESTORE.txt" <<TXT
Your Umberfield Audio files, saved by the Umberfield Uninstaller on $(date +%Y-%m-%d).

To put them back, copy what is inside each folder of this zip to:
  Documents   $docs
  App data    $appdata

Presets are in "Documents/Umberfield Presets" (older ones in "Documents/uFx Presets"), The Workshop's rigs in "Documents/The Workshop" and its NAMs, IRs and
patches in "App data/The Workshop". Modular DAW sessions, with their recordings, are in "Documents/Modular DAW".
TXT
    n="$(find -L "$stage/z" -type f | wc -l | tr -d ' ')"
    # the links in the stage stand for the real files, so nothing is copied twice
    if [ -z "$mac" ] && command -v python3 >/dev/null; then    # not on a Mac: there it may only be a question to install Xcode
        m="$(python3 -I - "$stage/z" "$stage/out.zip" <<'PY'
import os, sys, zipfile
top, out = sys.argv[1:]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=1, strict_timestamps=False) as z:
    for d, _, fs in os.walk(top, followlinks=True, onerror=lambda e: sys.exit(str(e))):
        for f in fs: z.write(os.path.join(d, f), os.path.relpath(os.path.join(d, f), top))
with zipfile.ZipFile(out) as z:
    if z.testzip(): sys.exit("damaged")
    print(len(z.namelist()))
PY
)"
    elif command -v zip >/dev/null && command -v unzip >/dev/null; then
        ( cd "$stage/z" && zip -q -r -1 "$stage/out.zip" . ) && unzip -tqq "$stage/out.zip" >/dev/null 2>&1 \
            && m="$(unzip -Z1 "$stage/out.zip" | grep -vc '/$')"
    else echo "The zip or python3 program is needed to make a zip" >&2; fi
    if [ "${m:-none}" = "$n" ] && mv "$stage/out.zip" "$out"; then rm -rf "$stage"; echo "Saved $((n - 1)) files in $out"; return 0; fi
    rm -rf "$stage"; echo "The zip could not be made (is the disk full, or a file in use?)" >&2; return 1
}
zip_name() { local n; n="$desk/Umberfield Audio backup $(date +%Y-%m-%d)"; [ -d "$desk" ] || n="$home/Umberfield Audio backup $(date +%Y-%m-%d)"
             local f="$n.zip" i=2; while there "$f"; do f="$n ($i).zip"; i=$((i + 1)); done; printf '%s\n' "$f"; }
size_of() {   # CLASS ID... -> "12 files, 3.4M", or nothing
    local class="$1" id p n=0 k=0 a; shift
    for id in "$@"; do load "$id" || continue
        while IFS= read -r p; do a="$(find -L "$p" -type f 2>/dev/null | wc -l)"; n=$((n + a)); a="$(du -skL "$p" 2>/dev/null | cut -f1)"; k=$((k + ${a:-0})); done < <(paths "$class"); done
    [ "$n" -gt 0 ] || return 0
    if [ "$k" -ge 1048576 ]; then a="$((k / 1048576)).$(( (k % 1048576) * 10 / 1048576 )) GB"; elif [ "$k" -ge 1024 ]; then a="$((k / 1024)) MB"; else a="$k KB"; fi
    if [ "$n" = 1 ]; then echo "1 file, $a"; else echo "$n files, $a"; fi
}

# ---- asking (Linux)
gui=""
say() { if [ -n "$gui" ]; then zenity --info --no-markup --width=460 --title="$self_name" --text="$1" 2>/dev/null; else printf '\n%s\n' "$1"; fi; }
choose_products() {
    local rows=() id name all i=0 line pick
    if [ -n "$gui" ]; then
        rows=(FALSE all "Everything")
        while IFS='|' read -r id name; do rows+=(FALSE "$id" "$name"); done < <(found)
        zenity --list --checklist --title="$self_name" --width=460 --height=560 --text="Tick what you want to remove. Close your DAW first." \
            --column="" --column=id --column="Umberfield Audio product" --hide-column=2 --print-column=2 --separator=$'\n' "${rows[@]}" 2>/dev/null
        return
    fi
    { echo; echo "Umberfield Audio products on this computer (close your DAW first):"; echo; } >&2
    while IFS='|' read -r id name; do i=$((i + 1)); rows+=("$id"); printf '  %2d  %s\n' "$i" "$name" >&2; done < <(found)
    printf '\nNumbers to remove (for example 1 4 7), "all", or Enter to stop: ' >&2
    read -r line || return 1
    [ -n "$line" ] || return 1
    [ "$line" = all ] && { echo all; return 0; }
    for pick in ${line//,/ }; do
        case "$pick" in *[!0-9]*) echo "Not a number: $pick" >&2; return 1;; esac
        pick=$((10#$pick))
        [ "$pick" -ge 1 ] && [ "$pick" -le "$i" ] || { echo "Not in the list: $pick" >&2; return 1; }
        echo "${rows[$((pick - 1))]}"
    done
}
choose_files() {   # title, size -> keep | zip | remove; fails if the user stops
    local a
    if [ -n "$gui" ]; then
        a="$(zenity --list --radiolist --title="$self_name" --width=500 --height=300 --text="$1 ($2)" --column="" --column=id --column="" --hide-column=2 --print-column=2 \
            TRUE keep "Keep them where they are" FALSE zip "Save them in a zip on the Desktop, then remove them" FALSE remove "Remove them without saving" 2>/dev/null)" || return 1
        [ -n "$a" ] || return 1; echo "$a"; return 0
    fi
    printf '\n%s (%s)\n  k  keep them where they are\n  z  save them in a zip on the Desktop, then remove them\n  r  remove them without saving\nYour choice [k]: ' "$1" "$2" >&2
    read -r a || return 1
    case "$a" in ""|k|K) echo keep;; z|Z) echo zip;; r|R) echo remove;; *) echo "Not one of the choices: $a" >&2; return 1;; esac
}
ask() {
    if { [ -n "${DISPLAY:-}" ] || [ -n "${WAYLAND_DISPLAY:-}" ]; } && command -v zenity >/dev/null && [ ! -t 0 ]; then gui=1; fi
    if [ -z "$gui" ] && [ ! -t 0 ] && [ -z "${UFX_TERMINAL:-}" ]; then      # started from the menu: open a terminal
        local t; export UFX_TERMINAL=1
        for t in x-terminal-emulator konsole xfce4-terminal mate-terminal xterm; do command -v "$t" >/dev/null && exec "$t" -e bash "$here/uninstall.sh"; done
        command -v gnome-terminal >/dev/null && exec gnome-terminal -- bash "$here/uninstall.sh"
        echo "Run this in a terminal: $here/uninstall.sh" >&2; exit 1
    fi
    [ -n "$(found)" ] || { say "No Umberfield Audio products were found for this user."; return 0; }
    local picked lib=keep ses=keep s zipc="" out="" sum id todo="" p
    picked="$(choose_products)" || return 0
    [ -n "$picked" ] || return 0
    case "$picked" in all|all$'\n'*) picked="$(found | cut -d'|' -f1)";; esac
    # shellcheck disable=SC2086   # ids have no spaces
    set -- $picked
    s="$(size_of library "$@")";  [ -z "$s" ] || lib="$(choose_files "Presets, rigs, NAMs and IRs" "$s")" || return 0
    s="$(size_of sessions "$@")"; [ -z "$s" ] || ses="$(choose_files "Modular DAW sessions and recordings" "$s")" || return 0
    for id in "$@"; do load "$id"; todo="$todo
$P_NAME"; p="$(paths programs; paths settings; [ $lib = keep ] || paths library; [ $ses = keep ] || paths sessions)"
        [ -z "$p" ] || todo="$todo
$(printf '%s\n' "$p" | sed 's/^/    /')"; done
    [ $lib = zip ] && zipc=library; [ $ses = zip ] && zipc="$zipc,sessions"
    [ -z "$zipc" ] || out="$(zip_name)"
    sum="These will be removed:
$todo
${out:+
Saved first in: $out
}"
    if [ -n "$gui" ]; then
        printf '%s\n' "$sum" | zenity --text-info --title="$self_name" --width=640 --height=520 --ok-label="Remove" --cancel-label="Cancel" 2>/dev/null || return 0
    else
        printf '\n%s\nType yes to remove them: ' "$sum"; read -r p || return 0; [ "$p" = yes ] || { echo "Nothing was removed."; return 0; }
    fi
    local log; log="$(mktemp)"
    if [ -n "$out" ] && ! save_zip "$out" "$zipc" "$@" 2>&1 | tee "$log"; then say "$(cat "$log")

Nothing was removed."; rm -f "$log"; return 1; fi
    { remove programs "$@"; remove settings "$@"
      [ $lib = keep ] || remove library "$@"
      [ $ses = keep ] || remove sessions "$@"
      finish; } > "$log" 2>&1
    [ -n "$gui" ] || cat "$log"
    if [ "$failed" = 0 ]; then s="Done. The Umberfield Audio products you picked are gone."; else s="Some things could not be removed. Close your DAW and any Umberfield app, then try again:
$(grep -E '^(Could not|Left alone)' "$log")"; fi
    [ -z "$out" ] || s="$s

Your files are saved in:
$out"
    { [ $lib = remove ] || [ $ses = remove ] || [ -n "$out" ]; } && s="$s

What you removed of your own files is in the Trash until you empty it."
    say "$s"; rm -f "$log"
}

main() {
    [ -f "$list" ] || { echo "products.txt is missing next to uninstall.sh" >&2; return 1; }
    [ -n "$mac" ] || [ "$(id -u)" != 0 ] || [ -n "${UFX_ALLOW_ROOT:-}" ] || { echo "Run this as yourself, not as root: Umberfield Audio products are installed for one user." >&2; return 1; }
    local cmd="${1:-}"; [ $# -gt 0 ] && shift
    case "$cmd" in
        "") [ -z "$mac" ] || { echo "On a Mac, open Umberfield Uninstaller in Applications / Umberfield Audio." >&2; return 1; }; ask;;
        list) found;;
        show) local c="${1:?}" id; shift; for id in "$@"; do load "$id" && paths "$c"; done;;
        size) size_of "$@";;
        zipname) zip_name;;
        zip) save_zip "$@";;
        remove) remove "$@";;
        installed) if any_installed; then echo yes; else echo no; fi;;
        finish) finish;;
        *) sed -n '2,10p' "$here/uninstall.sh"; return 1;;
    esac && return "$failed"
}
main "$@"; exit
