#!/bin/sh
# Hax Suite installer. macOS, Linux and Termux, no GitHub login or jq.
set -eu
export LC_ALL=C

die() { printf 'Hax installer: %s\n' "$*" >&2; exit 1; }

usage() {
    cat <<'HELP'
Usage: sh install.sh [--dry-run] [--tag TAG] [--with-deps] [suite|hax8|haxbrowser|haxterminal|haxchafa]
  suite (default) and hax8 install all three apps. Hax8 needs both companions.
  haxchafa installs the CLI, haxvideo, browser module and demo on Termux.
  Termux builds pinned sources. HAXBROWSER_SRC and SCRIBE_SRC select trusted local trees.
  --dry-run    Resolve packages without downloading or installing them.
  --tag TAG    Select suite-VERSION on desktop or termux-VERSION for native .deb packages.
  --with-deps  Install Ubuntu 24.04 runtime libraries or Termux build dependencies.
  HAX_PREFIX   Install directory on Linux ($HOME/.local) or Termux ($PREFIX).
HELP
}

fetch() {
    curl -q --fail --silent --show-error --location --retry 3 --connect-timeout 20 \
        --proto '=https' --proto-redir '=https' "$base/$1" -o "$work/$1" ||
        die "Download failed for $base/$1"
}

# The published manifest contains exactly one file per app, OS and CPU.
resolve() {
    pattern="^$1-$os-$arch-[0-9][A-Za-z0-9.-]*[.]$extension$"
    if [ "$os" = termux ]; then pattern="^${1}_[0-9][A-Za-z0-9.+~-]*_${arch}[.]deb$"; fi
    awk -v pattern="$pattern" '
        NF == 2 && $2 ~ pattern && length($1) == 64 && $1 ~ /^[0-9a-f]+$/ {
            print $1, $2
            found++
        }
        END { if (found != 1) exit 1 }
    ' "$work/SHA256SUMS" > "$work/$1.selected" ||
        die "Expected one $1 build for $os/$arch in $tag. Check https://github.com/kaclark/haxterminal/releases"
    read -r hash file < "$work/$1.selected"
    printf '  %s\n' "$file"
}

unpack() {
    read -r hash file < "$work/$1.selected"
    fetch "$file"
    if [ "$os" = macos ]; then
        actual=$(shasum -a 256 "$work/$file")
    else
        actual=$(sha256sum "$work/$file")
    fi
    [ "${actual%% *}" = "$hash" ] || die "SHA-256 mismatch for $file"
    mkdir "$work/$1.stage"
    if [ "$os" = macos ]; then
        ditto -x -k "$work/$file" "$work/$1.stage"
    else
        tar -xzf "$work/$file" -C "$work/$1.stage" --no-same-owner --no-same-permissions "$1/usr/local"
    fi
}

# Only install the documented payload. Stage replacements on the destination
# filesystem so processes using the old executables can finish normally.
put() {
    src=$1 dest=$2
    mkdir -p "$(dirname "$dest")"
    if [ -e "$dest" ] || [ -L "$dest" ]; then
        if [ ! -d "$backup" ]; then
            mkdir -p "$backup"
            printf 'Previous files saved under %s\n' "$backup"
        fi
        mkdir -p "$backup$(dirname "$dest")"
        cp -a "$dest" "$backup$dest"
    fi
    next=$(mktemp -d "$(dirname "$dest")/.hax.XXXXXXXX")
    if [ -L "$src" ]; then
        ln -s "$(readlink "$src")" "$next/new"
    elif [ -d "$src" ]; then
        ditto "$src" "$next/new"
    else
        cp -p "$src" "$next/new"
    fi
    if [ -d "$dest" ] && [ ! -L "$dest" ]; then
        if [ ! -d "$src" ] || [ ! -f "$dest/Contents/Info.plist" ]; then die "Unexpected directory at $dest"; fi
        mv "$dest" "$next/previous"
    fi
    if ! mv -f "$next/new" "$dest"; then
        if [ -d "$next/previous" ]; then mv "$next/previous" "$dest"; fi
        die "Could not install $dest"
    fi
    rm -rf "$next"
}

configure_launcher() {
    # Desktop launchers do not necessarily inherit the user's shell PATH.
    bin=$(printf '%s' "$prefix/bin" | sed 's/[\\&|]/\\&/g')
    sed -i.bak -e "s|/usr/local/bin|$bin|g" -e "s|^Exec=haxterminal$|Exec=\"$bin/haxterminal\"|" "$1"
}

linux_payload() {
    root="$work/$1.stage/$1/usr/local"
    case "$1" in
        haxbrowser) files="bin/haxbrowser bin/haxmcp bin/haxctl" ;;
        haxterminal) files="bin/haxterminal bin/haxchafa lib/haxterminal/Haxbrowser.so share/haxterminal/signal.html" ;;
        hax8) files="bin/hax8 bin/hax8-desktop" ;;
    esac
    desktop="share/applications/$1.desktop"
    files="$files $desktop share/icons/hicolor/scalable/apps/$1.svg"
    for relative in $files; do
        path="$root/$relative"
        if [ "$2" = install ]; then
            put "$path" "$prefix/$relative"
            continue
        fi
        if [ ! -s "$path" ] || [ ! -f "$path" ] || [ -L "$path" ]; then die "Invalid file: $relative"; fi
        case "$relative" in
            bin/*) [ -x "$path" ] || die "Missing executable bit on $relative" ;;
        esac
        case "$relative" in
            bin/hax8-desktop) continue ;;
            bin/*|*.so)
                deps=$(ldd "$path" 2>&1) || die "Incompatible binary $relative: $deps"
                case "$deps" in *"not found"*) printf '%s\n' "$deps" | grep 'not found' >&2
                    die "Missing runtime libraries for $relative. Ubuntu 24.04 users can retry with --with-deps." ;;
                esac ;;
        esac
    done
    if [ "$2" = check ]; then
        configure_launcher "$root/$desktop"
    fi
}

mac_payload() {
    root="$work/$1.stage/$1"
    case "$1" in
        haxbrowser) name=Haxbrowser; tools="haxbrowser"; helpers="haxctl haxmcp" ;;
        haxterminal) name=Haxterminal; tools="haxterminal haxchafa"; helpers="" ;;
        hax8) name=Hax8; tools="hax8"; helpers="" ;;
    esac
    bundle="$root/$name.app"
    target="/Applications/$name.app"
    if [ "$1" = hax8 ]; then target="$HOME/Applications/Hax8.app"; fi
    if [ "$2" = check ]; then
        codesign --verify --deep --strict "$bundle" || die "Invalid signature on $name"
        executable=$(plutil -extract CFBundleExecutable raw "$bundle/Contents/Info.plist")
        for tool in $executable $tools; do
            [ -x "$bundle/Contents/MacOS/$tool" ] || die "Missing $tool in $name"
        done
        if [ "$1" = haxterminal ]; then
            if [ ! -f "$bundle/Contents/Frameworks/Haxbrowser.dylib" ] ||
                [ ! -d "$bundle/Contents/Helpers/HaxTools.app" ]; then die "Incomplete Haxterminal bundle"; fi
        fi
        for tool in $helpers; do
            [ -x "$root/bin/$tool" ] || die "Missing Haxbrowser helper $tool"
        done
        return
    fi
    put "$bundle" "$target"
    for tool in $tools; do
        ln -s "$target/Contents/MacOS/$tool" "$work/$tool.link"
        put "$work/$tool.link" "$prefix/bin/$tool"
    done
    for tool in $helpers; do put "$root/bin/$tool" "$prefix/bin/$tool"; done
}

dependencies() {
    if [ "$os" != linux ] || [ ! -r /etc/os-release ] ||
        ! grep -Eq '^ID="?ubuntu"?$' /etc/os-release ||
        ! grep -Eq '^VERSION_ID="?24\.04"?$' /etc/os-release; then
        die "--with-deps supports Ubuntu 24.04 only"
    fi
    set -- apt-get install -y libgtk-3-0t64 libwebkit2gtk-4.1-0 libjson-glib-1.0-0 \
        libsecret-1-0 libepoxy0 libjson-c5 librsvg2-2 libfreetype6 bubblewrap xdg-dbus-proxy zenity
    if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi
}

# Copy only build inputs from explicitly selected, trusted checkouts.
# Never build in the user's working tree or reuse its compiled objects.
termux_source() {
    repo=$1 revision=$2 digest=$3 checkout=$4
    shift 4
    printf '  %s source %s\n' "$repo" "${checkout:-$revision}"
    if [ -n "$checkout" ]; then
        for input in Makefile "$@"; do
            [ -e "$checkout/$input" ] || die "Missing $checkout/$input"
        done
        if [ "$dry" = yes ]; then return; fi
        mkdir "$work/$repo"
        for input in Makefile "$@"; do cp -R "$checkout/$input" "$work/$repo/"; done
    elif [ "$dry" != yes ]; then
        base=https://codeload.github.com/kaclark/$repo/tar.gz
        fetch "$revision"
        actual=$(sha256sum "$work/$revision")
        [ "${actual%% *}" = "$digest" ] || die "SHA-256 mismatch for $repo source"
        tar -xzf "$work/$revision" -C "$work"
        mv "$work/$repo-$revision" "$work/$repo"
    fi
}

termux_install() {
    printf 'Termux/%s • %s • %s\n' "$(uname -m)" "$apps" "$prefix"
    packages="clang make pkg-config gtk3 json-glib tar"
    modules="gtk+-3.0 json-glib-1.0"
    files=
    case " $apps " in
        *" haxbrowser "*|*" haxchafa "*)
            termux_source haxbrowser 4abf79304d7a14514cc5438e29c3eaa0972330e2 \
                1e3653c8c11af2d70b2d803b834bf418614a2a7c03bd93753198e00c9e60c8b5 \
                "${HAXBROWSER_SRC:-}" src assets
            packages="$packages glib libsecret libsqlite libsoup3 webkit2gtk-4.1"
            modules="$modules sqlite3 libsecret-1 webkit2gtk-4.1" ;;
    esac
    case " $apps " in
        *" haxterminal "*|*" haxchafa "*)
            termux_source haxterminal 80fef66316bd295ca54f22b0389f8f979299194b \
                042c71c770504d49be33059ff25d29af3647e9d828884af5e0b23d1e769e7ea2 ""
            packages="$packages libepoxy libpng zlib"
            modules="$modules epoxy libpng zlib" ;;
    esac
    for app in $apps; do
        if [ "$app" != haxchafa ]; then
            files="$files share/applications/$app.desktop share/icons/hicolor/scalable/apps/$app.svg"
        fi
        case "$app" in
            haxbrowser) files="$files bin/haxbrowser bin/haxctl bin/haxmcp" ;;
            haxterminal) files="$files bin/haxterminal" ;;
            haxchafa)
                packages="$packages patch xz-utils freetype librsvg mpv ffmpeg gst-plugins-base gst-plugins-good gst-plugins-bad termux-tools"
                modules="$modules freetype2 librsvg-2.0 mpv gstreamer-video-1.0 libavcodec libavutil"
                files="$files bin/haxvideo lib/haxterminal/mpv-binder.so lib/haxterminal/gstreamer/libgsthax.so"
                files="$files bin/haxchafa lib/haxterminal/Haxbrowser.so share/haxterminal/signal.html" ;;
            hax8)
                termux_source scribe 43b070924301be775217376ef871941e018cb97c \
                    07b272d34ad5543e0fda7a37e1512e06a6f1fa7aca361fdfebe5f5707b15fa58 \
                    "${SCRIBE_SRC:-}" hax8 linux
                packages="$packages json-c xxd zenity"
                modules="$modules json-c"
                files="$files bin/hax8 bin/hax8-desktop" ;;
        esac
    done
    if [ "$dry" = yes ]; then return; fi
    if [ "$with_deps" = yes ]; then
        pkg install -y x11-repo
        pkg install -y $packages
    fi
    command -v clang >/dev/null && command -v make >/dev/null &&
        pkg-config --exists $modules || die "Missing Termux build dependencies. Retry with --with-deps."
    stage="$work/stage$prefix"
    for app in $apps; do
        set -- -s -j2 CC=clang PREFIX="$prefix" DESTDIR="$work/stage"
        case "$app" in
            haxbrowser)
                make -C "$work/haxbrowser" "$@" install
                "$stage/bin/haxbrowser" --version ;;
            haxterminal)
                make -C "$work/haxterminal" "$@" WITH_BROWSER=0 all test install
                "$stage/bin/haxterminal" --help >/dev/null
                configure_launcher "$stage/share/applications/haxterminal.desktop" ;;
            haxchafa)
                make -C "$work/haxterminal" "$@" WITH_BROWSER=1 HAXBROWSER="$work/haxbrowser" install-haxchafa install-termux-video
                "$stage/bin/haxvideo" --help >/dev/null
                "$stage/bin/haxchafa" -f kitty -s 8x4 "$work/haxterminal/assets/haxterminal.svg" > "$work/image"
                [ -s "$work/image" ] || die "Haxchafa SVG conversion failed"
                XDG_DATA_HOME="$work/data" "$stage/bin/haxchafa" --apps --plain >/dev/null ;;
            hax8)
                make -B -C "$work/scribe" "$@" HAX8_PREFIX="$prefix" install-hax8
                termux-fix-shebang "$stage/bin/hax8-desktop" ;;
        esac
    done
    for relative in $files; do
        path="$stage/$relative"
        [ -f "$path" ] && [ -s "$path" ] && [ ! -L "$path" ] || die "Invalid file: $relative"
        case "$relative" in bin/*) [ -x "$path" ] || die "Missing executable bit on $relative" ;; esac
    done
    for relative in $files; do put "$stage/$relative" "$prefix/$relative"; done
}

termux_debs() {
    [ "$prefix" = /data/data/com.termux/files/usr ] && [ "$prefix" = "$PREFIX" ] ||
        die "Termux packages require the standard Termux prefix"
    [ -z "${HAXBROWSER_SRC:-}${SCRIBE_SRC:-}" ] || die "Local sources require a source build without --tag"
    arch=$(dpkg --print-architecture)
    [ "$arch" = aarch64 ] || die "Termux packages currently support aarch64 only"
    if [ "$apps" = haxchafa ]; then apps=haxterminal; fi
    base=https://github.com/kaclark/haxterminal/releases/download/$tag
    extension=deb
    fetch SHA256SUMS
    for app in $apps; do resolve "$app"; done
    if [ "$dry" = yes ]; then return; fi
    set --
    for app in $apps; do
        read -r hash file < "$work/$app.selected"
        fetch "$file"
        actual=$(sha256sum "$work/$file")
        [ "${actual%% *}" = "$hash" ] || die "SHA-256 mismatch for $file"
        [ "$(dpkg-deb -f "$work/$file" Package)" = "$app" ] &&
            [ "$(dpkg-deb -f "$work/$file" Architecture)" = "$arch" ] ||
            die "Unexpected package metadata for $file"
        set -- "$@" "$work/$file"
    done
    if [ "$with_deps" = yes ]; then pkg install -y x11-repo; fi
    apt-get install -y --no-remove "$@"
}

desktop_install() {
    case "$(uname -m)" in
        x86_64|amd64) arch=x86_64 ;;
        aarch64|arm64) arch=arm64 ;;
        *) die "Unsupported CPU $(uname -m)" ;;
    esac
    if [ "$os" = macos ] && [ "$(sysctl -n hw.optional.arm64 2>/dev/null || true)" = 1 ]; then
        arch=arm64
    fi
    base=https://github.com/kaclark/haxterminal/releases
    if [ "$tag" = latest ]; then base=$base/latest/download; else base=$base/download/$tag; fi
    printf 'Hax Suite • %s/%s • %s\n' "$os" "$arch" "$tag"
    fetch SHA256SUMS
    for app in $apps; do resolve "$app"; done
    if [ "$dry" = yes ]; then return; fi
    if [ "$os" = macos ] && [ ! -w /Applications ]; then
        die "This account needs write access to /Applications for Haxterminal and Haxbrowser."
    fi
    for app in $apps; do unpack "$app"; done
    if [ "$with_deps" = yes ]; then dependencies; fi
    for phase in check install; do
        for app in $apps; do
            if [ "$os" = macos ]; then mac_payload "$app" "$phase"; else linux_payload "$app" "$phase"; fi
        done
    done
}

main() {
    dry=no with_deps=no tag=latest
    apps=
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --help|-h) usage; return ;;
            --dry-run) dry=yes ;;
            --with-deps) with_deps=yes ;;
            --tag) shift; tag=${1:-}
                case "$tag" in suite-?*|termux-?*) ;; *) die 'Expected --tag suite-VERSION or termux-VERSION' ;; esac
                case "$tag" in *[!a-zA-Z0-9._-]*) die "Invalid tag" ;; esac ;;
            suite|hax8) apps="haxbrowser haxterminal hax8" ;;
            haxbrowser|haxterminal|haxchafa) apps=$1 ;;
            *) die "Unknown option $1. Try --help." ;;
        esac
        shift
    done
    prefix=$HOME/.local
    case "$(uname -s)" in
        Linux)
            os=linux; extension='tar[.]gz'; prefix=${HAX_PREFIX:-$prefix}
            case "${TERMUX_VERSION:-}:${PREFIX:-}" in
                ?*:*|*:/data/data/com.termux/files/usr|*:/data/user/*/com.termux/files/usr)
                    os=termux
                    export TMPDIR=${TMPDIR:-${PREFIX:?Missing Termux PREFIX}/tmp}
                    prefix=${HAX_PREFIX:-${PREFIX:?Missing Termux PREFIX}}
                    case "$tag" in latest|termux-*) ;; *) die "Use --tag termux-VERSION on Termux" ;; esac
                    ;;
            esac ;;
        Darwin) os=macos; extension=zip ;;
        *) die "Supported systems are Linux and macOS" ;;
    esac
    case "$prefix" in /*) ;; *) die "Use an absolute install prefix" ;; esac
    work=$(mktemp -d "${TMPDIR:-/tmp}/hax-install.XXXXXXXX")
    trap 'rm -rf "$work"' EXIT
    trap 'exit 1' INT TERM HUP
    backup="$HOME/.local/share/hax/backups.noindex/${work##*/}"
    apps=${apps:-"haxbrowser haxterminal hax8"}
    if [ "$os" = termux ]; then
        if [ "$tag" = latest ]; then
            case "$apps" in *hax8*) apps="haxbrowser haxterminal haxchafa hax8" ;; esac
            termux_install
        else
            termux_debs
        fi
        if [ "$dry" = yes ]; then return; fi
    else
        case "$tag" in termux-*) die "Termux packages require native Termux" ;; esac
        [ "$apps" != haxchafa ] || die "On desktop, install haxterminal to include Haxchafa"
        desktop_install
        if [ "$dry" = yes ]; then return; fi
    fi
    printf 'Installed %s. Commands are in %s/bin.\n' "$apps" "$prefix"
    case ":$PATH:" in *":$prefix/bin:"*) ;; *) printf 'Add %s/bin to your PATH.\n' "$prefix" ;; esac
    case "$apps" in *hax8*) echo 'Hax8 requires a signed-in Codex CLI. Open trusted projects only.' ;; esac
}
main "$@"
