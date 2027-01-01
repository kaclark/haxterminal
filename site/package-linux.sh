#!/bin/sh
# Stage builds separately from the live release directory. Run on Linux.
set -eu
cd "$(dirname "$0")/.."
out=$PWD/build/releases
mkdir -p "$out"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for project in . ../haxbrowser ../scribe; do
    git -C "$project" diff --quiet HEAD -- . ':(exclude)site' || {
        echo "Commit tracked changes in $project first" >&2
        exit 1
    }
done
make -C ../haxbrowser -j4
make -j4 WITH_BROWSER=1
make -C ../scribe hax8

source_tree() {
    git -C "$1" archive --prefix="source/$2/" HEAD -- . ':(exclude)site' | tar xf - -C "$root"
    git -C "$1" rev-parse HEAD > "$root/source/$2.commit"
}
for app in hax8 haxbrowser haxterminal; do
    root=$tmp/$app
    mkdir -p "$root"
    case "$app" in
        hax8)
            make -C ../scribe install-hax8 DESTDIR="$root" HAX8_PREFIX=/usr/local
            cp ../scribe/LICENSE "$root"
            mkdir "$root/source"
            git -C ../scribe archive --prefix=scribe/ HEAD hax8 linux Makefile LICENSE README.md tests/hax8-desktop.sh tests/haxcodex.py hax9-go/hax9/codex.schema.json hax9-go/hax9/codex.txt | tar xf - -C "$root/source"
            git -C ../scribe rev-parse HEAD > "$root/source/scribe.commit"
            ;;
        haxbrowser)
            make -C ../haxbrowser install PREFIX=/usr/local DESTDIR="$root"
            source_tree ../haxbrowser haxbrowser
            ;;
        haxterminal)
            make WITH_BROWSER=1 install PREFIX=/usr/local DESTDIR="$root"
            source_tree . haxterminal
            source_tree ../haxbrowser haxbrowser
            mkdir -p "$root/source/haxterminal/build"
            cp build/chafa-1.18.3.tar.xz "$root/source/haxterminal/build/"
            ;;
    esac
    cat > "$root/README.txt" <<END
$app for $(. /etc/os-release; echo "$PRETTY_NAME") on $(uname -m)

Verify the archive checksum before extracting. From this directory review
the files under usr/local, back up any existing installation, then run

    sudo cp -R usr/local/. /usr/local/

On Ubuntu 24.04 the suite uses libgtk-3-0t64, libwebkit2gtk-4.1-0,
libjson-glib-1.0-0, libsecret-1-0, libepoxy0, libjson-c5, librsvg2-2,
libfreetype6, bubblewrap and xdg-dbus-proxy. Install zenity for the
Hax8 folder picker and mpv for external playback.

Install Haxbrowser and Haxterminal before Hax8. Hax8 requires the Codex
CLI and a ChatGPT login. Run hax8-desktop in a trusted project only.
The agent can edit files and run commands. It sends prompts and tool
results to Codex. See the included source trees for instructions,
dependencies, licenses and the revisions used to build this archive.
END
    find "$root/usr/local" -type f \( -name '*.so' -o -executable \) -exec sh -c '
        for bin do
            if file "$bin" | grep -q ELF; then strip --strip-debug "$bin"; fi
        done' sh {} +
    tar -C "$tmp" -czf "$out/$app.tar.gz" "$app"
    echo "$out/$app.tar.gz"
done
