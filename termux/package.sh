#!/bin/sh
# Run in native Termux. Package only the three documented desktop payloads.
set -eu
cd "$(dirname "$0")/.."
version=${1:?Usage: sh termux/package.sh VERSION [tested suite staging prefix]}
case "$version" in *[!0-9.]*|.*) echo "Expected a numeric release version" >&2; exit 1 ;; esac
arch=$(dpkg --print-architecture)
[ "$PREFIX" = /data/data/com.termux/files/usr ] && [ "$arch" = aarch64 ] ||
    { echo "Expected the standard aarch64 Termux prefix" >&2; exit 1; }
out="$PWD/build/termux-$version"
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
unset HAXBROWSER_SRC SCRIBE_SRC HAX_PREFIX
stage=${2:-$work/suite}
if [ "$#" = 1 ]; then HAX_PREFIX="$stage" sh install.sh suite; fi
case "$stage" in /*) ;; *) stage="$PWD/$stage" ;; esac
[ "$stage" != "$PREFIX" ] || exit 1

# Include the exact upstream sources alongside the binaries.
mkdir "$work/source"
sh install.sh --dry-run suite > "$work/plan"
for repo in haxterminal haxbrowser scribe; do
    rev=$(awk -v repo="$repo" '$1==repo && $2=="source" {print $3}' "$work/plan")
    hash=$(awk -v rev="$rev" '$3==rev && $1=="termux_source" {getline; print $1}' install.sh)
    file="$work/source/$repo-$rev.tar.gz"
    curl -fsSL --retry 3 "https://codeload.github.com/kaclark/$repo/tar.gz/$rev" -o "$file"
    echo "$hash  $file" | sha256sum -c -
    tar -xzf "$file" -C "$work" && mv "$work/$repo-$rev" "$work/$repo"
done
chafa=$(sed -n 's/^CHAFA_SRC := build\///p' "$work/haxterminal/vendor/chafa/build.mk")
hash=$(awk '$1=="CHAFA_SHA256" {print $3}' "$work/haxterminal/vendor/chafa/build.mk")
file="$work/source/$chafa.tar.xz"
curl -fsSL --retry 3 "https://hpjansson.org/chafa/releases/$chafa.tar.xz" -o "$file"
echo "$hash  $file" | sha256sum -c -
tar -xf "$file" -C "$work"
cp install.sh "$work/source/"
tar -C "$work" -czf "$out/hax-sources-$version.tar.gz" source

# Optional Chafa codecs vary with the build host. Resolve every direct
# dynamic dependency to its owning Termux package, excluding Bionic.
dependencies() {
    readelf -d "$1" | awk '/NEEDED/ {gsub(/[][]/, "", $NF); print $NF}' > "$work/needed"
    test -s "$work/needed"
    while read -r lib; do
        case "$lib" in libc.so|libm.so|libdl.so|liblog.so) continue ;; esac
        owner=$(dpkg-query -S "$PREFIX/lib/$lib")
        echo "${owner%%:*}"
    done < "$work/needed"
}

for app in haxterminal haxbrowser hax8; do
    root="$work/pkg-$app"
    dest="$root$PREFIX"
    doc="$dest/share/doc/$app"
    mkdir -p "$root/DEBIAN" "$doc"
    pkgver=$version
    case "$app" in
        haxterminal)
            bins="bin/haxterminal bin/haxchafa lib/haxterminal/Haxbrowser.so"
            bins="$bins lib/haxterminal/mpv-binder.so lib/haxterminal/gstreamer/libgsthax.so"
            install -Dm755 "$stage/bin/haxvideo" "$dest/bin/haxvideo"
            desc="GTK terminal with Haxchafa, Haxvideo and an embedded WebKit browser"
            install -Dm644 "$stage/share/haxterminal/signal.html" "$dest/share/haxterminal/signal.html"
            cp "$work/haxterminal/COPYING" "$doc/copyright"
            cp "$work/haxterminal/vendor/libvterm/LICENSE" "$doc/libvterm-LICENSE"
            cp "$work/haxbrowser/LICENSE" "$doc/haxbrowser-LICENSE"
            for notice in COPYING COPYING.LESSER AUTHORS libnsgif/COPYING lodepng/LICENSE chafa/internal/smolscale/COPYING; do
                install -Dm644 "$work/$chafa/$notice" "$doc/chafa/$notice"
            done ;;
        haxbrowser)
            bins="bin/haxbrowser bin/haxmcp bin/haxctl"
            desc="Keyboard-driven WebKitGTK browser with CLI and MCP clients"
            pkgver=$("$stage/bin/haxbrowser" --version | awk '{print $2}')-$version
            cp "$work/haxbrowser/LICENSE" "$doc/copyright" ;;
        hax8)
            bins="bin/hax8"
            desc="Coding agent for Haxterminal and Haxbrowser using the Codex CLI"
            cp "$work/scribe/LICENSE" "$doc/copyright"
            install -Dm755 "$stage/bin/hax8-desktop" "$dest/bin/hax8-desktop" ;;
    esac
    : > "$work/deps"
    for bin in $bins; do
        install -Dm755 "$stage/$bin" "$dest/$bin"
        strip --strip-debug "$dest/$bin"
        dependencies "$dest/$bin" >> "$work/deps"
    done
    deps=$(sort -u "$work/deps" | paste -sd, -)
    # The launcher invokes mpv and GStreamer discovers codecs at runtime.
    if [ "$app" = haxterminal ]; then deps="$deps, mpv, gst-plugins-good, gst-plugins-bad"; fi
    if [ "$app" = hax8 ]; then deps="$deps, zenity, haxbrowser, haxterminal (>= $version)"; fi
    icon="share/icons/hicolor/scalable/apps/$app.svg"
    install -Dm644 "$stage/$icon" "$dest/$icon"
    desktop="share/applications/$app.desktop"
    install -Dm644 "$stage/$desktop" "$dest/$desktop"
    sed -i "s|^Exec=\".*/bin/|Exec=\"$PREFIX/bin/|" "$dest/$desktop"
    grep -F "Exec=\"$PREFIX/bin/$app" "$dest/$desktop" >/dev/null
    desktop-file-validate "$dest/$desktop"
    chmod -R a+rX "$root"
    cat > "$root/DEBIAN/control" <<CONTROL
Package: $app
Version: $pkgver
Architecture: $arch
Maintainer: Hax Suite contributors
Depends: $deps
Description: $desc
CONTROL
    chmod 644 "$root/DEBIAN/control"
    dpkg-deb --root-owner-group -Zxz --build "$root" "$out/${app}_${pkgver}_$arch.deb"
done
cd "$out"
sha256sum *.deb *.tar.gz > SHA256SUMS
sha256sum -c SHA256SUMS
