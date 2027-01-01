#!/bin/sh
# Hax Suite installer. macOS, Linux and Termux, no GitHub login or jq.
set -eu
export LC_ALL=C

die() { printf 'Hax installer: %s\n' "$*" >&2; exit 1; }

usage() {
    cat <<'HELP'
Usage: sh install.sh [--dry-run] [--tag suite-VERSION] [--with-deps] [suite|hax8|haxbrowser|haxterminal]
  suite (default) and hax8 install all three apps. Hax8 needs both companions.
  Termux defaults to haxterminal only and builds from pinned source.
  --dry-run    Resolve packages without downloading or installing them.
  --tag TAG    Pin a published suite release instead of latest.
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
    sed -i -e "s|/usr/local/bin|$bin|g" -e "s|^Exec=haxterminal$|Exec=\"$bin/haxterminal\"|" "$1"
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

termux_install() {
    revision=49ad4efaa3b5d6dfa6e1c8bcdca275eeb98e7c8b
    digest=78b83537be4cce62fdf35494494997a1c0e00b7082344536787ebf12b16141f9
    base=https://codeload.github.com/kaclark/haxterminal/tar.gz
    printf 'Termux/%s • haxterminal source %s • %s\n' "$(uname -m)" "$revision" "$prefix"
    if [ "$dry" = yes ]; then return; fi
    if [ "$with_deps" = yes ]; then
        pkg install -y x11-repo
        pkg install -y clang make pkg-config gtk3 libepoxy libpng zlib json-glib tar
    fi
    command -v clang >/dev/null && command -v make >/dev/null &&
        pkg-config --exists gtk+-3.0 epoxy libpng zlib json-glib-1.0 ||
        die "Missing Termux build dependencies. Retry with --with-deps."
    fetch "$revision"
    actual=$(sha256sum "$work/$revision")
    [ "${actual%% *}" = "$digest" ] || die "SHA-256 mismatch for Termux source"
    tar -xzf "$work/$revision" -C "$work"
    source_dir="$work/haxterminal-$revision"
    make -s -C "$source_dir" -j2 CC=clang WITH_BROWSER=0 all test
    make -s -C "$source_dir" CC=clang WITH_BROWSER=0 PREFIX="$prefix" DESTDIR="$work/stage" install
    stage="$work/stage$prefix"
    "$stage/bin/haxterminal" --help >/dev/null
    desktop=share/applications/haxterminal.desktop
    configure_launcher "$stage/$desktop"
    for relative in bin/haxterminal "$desktop" share/icons/hicolor/scalable/apps/haxterminal.svg; do
        put "$stage/$relative" "$prefix/$relative"
    done
    printf 'Installed %s/bin/haxterminal. Use Termux:X11 for windows or --headless without a display.\n' "$prefix"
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
                case "$tag" in suite-?*) ;; *) die 'Expected --tag suite-VERSION' ;; esac
                case "$tag" in *[!a-zA-Z0-9._-]*) die "Invalid tag" ;; esac ;;
            suite|hax8) apps="haxbrowser haxterminal hax8" ;;
            haxbrowser|haxterminal) apps=$1 ;;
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
                    [ "${apps:-haxterminal}" = haxterminal ] || die "Termux supports only haxterminal"
                    [ "$tag" = latest ] || die "Termux source builds do not support --tag"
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
    if [ "$os" = termux ]; then termux_install; return; fi
    apps=${apps:-"haxbrowser haxterminal hax8"}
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
    printf 'Installed %s. Commands are in %s/bin.\n' "$apps" "$prefix"
    case ":$PATH:" in *":$prefix/bin:"*) ;; *) printf 'Add %s/bin to your PATH.\n' "$prefix" ;; esac
    case "$apps" in *hax8*) echo 'Hax8 requires a signed-in Codex CLI. Open trusted projects only.' ;; esac
}
main "$@"
