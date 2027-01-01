#!/bin/bash
# Build Haxterminal's WebKitGTK variant separately from the original engine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
version=2.52.4
release=webkitgtk-$version
tarball=$release.tar.xz
sha=cf4076a1ca2a64788edca8c452d8ebb68d5e2965e588fe46a388a016513edce4
macports=ff5b705edd6852dc17f8d670ce9e56429f982ac9
base=https://raw.githubusercontent.com/macports/macports-ports/$macports/www/webkit2-gtk
work=${QUARTZ_WORK:-"$HOME/Library/Caches/haxterminal-quartz-$version"}
prefix=${QUARTZ_PREFIX:-"$HOME/.local/opt/webkitgtk-quartz-$version-hax1"}
patchfile="$here/quartz-fractional-metrics.patch"
case "${1:-}" in
    --prepare-only|--configure-only|"") ;;
    *) echo "Usage: $0 [--prepare-only|--configure-only]" >&2; exit 2 ;;
esac
if [[ $work != /* || $prefix != /* || $work == *" "* || $prefix == *" "* ]]; then
    echo "Use absolute build and install paths without spaces." >&2
    exit 2
fi
mkdir -p "$work/files"
cd "$work"

fetch() {
    if [[ ! -f $2 ]]; then
        curl -fLsS --retry 3 "$1" -o "$2.part" && mv "$2.part" "$2"
    fi
}

fetch "https://webkitgtk.org/releases/$tarball" "$tarball" ||
    fetch "https://distfiles.macports.org/webkit-gtk/$tarball" "$tarball"
echo "$sha  $tarball" | shasum -a 256 -c -
while read -r checksum name; do
    fetch "$base/$name" "$name"
done < "$here/macports.sha256"
shasum -a 256 -c "$here/macports.sha256"

# Never build on top of a partially extracted or differently patched tree.
inputs=$(cat "$patchfile" "$here/macports.sha256" | shasum -a 256)
if [[ ! -d $release ]]; then
    tar -xf "$tarball"
    (
        cd "$release"
        export filespath="$work/files" worksrcpath="$work/$release"
        # Run only the verified port's stub and file preparation block.
        python3 - <<'PY'
from pathlib import Path
import subprocess
body = Path("../Portfile").read_text().split("post-extract {", 1)[1].split("\n}", 1)[0]
paths = "set filespath $env(filespath)\nset worksrcpath $env(worksrcpath)\n"
subprocess.run(["tclsh", "/dev/stdin"], input=paths + body, text=True, check=True)
PY
        # The kern-not-found compatibility patch is for older macOS SDKs.
        awk '$1=="patchfiles-append" && $2!="patch-bmalloc-kern-not-found.diff" {print $2}' ../Portfile |
        while read -r file; do
            patch -f -p0 < "../files/$file"
        done
        patch -f -F 0 -p1 < "$patchfile"
    )
    echo "$inputs" > .prepared
elif [[ ! -f .prepared || $(cat .prepared) != "$inputs" ]]; then
    echo "Incomplete or changed source patch. Set QUARTZ_WORK to a fresh directory." >&2
    exit 1
fi
if [[ ${1:-} == --prepare-only ]]; then exit 0; fi

src=$work/$release
export PATH="/opt/homebrew/opt/gperf/bin:/opt/homebrew/opt/bison/bin:/opt/homebrew/opt/ruby/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export PKG_CONFIG_PATH="/opt/homebrew/opt/icu4c@78/lib/pkgconfig:/opt/homebrew/opt/libxml2/lib/pkgconfig:/opt/homebrew/opt/libsoup/lib/pkgconfig"
export SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"
export CFLAGS="-DOS_UNFAIR_LOCK_INLINE=1 -Wno-unknown-warning-option -Wno-deprecated-declarations -isystem $src/stub-headers"
export CXXFLAGS="$CFLAGS -Wno-missing-template-arg-list-after-template-kw"
cmake -S "$src" -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
 -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG" \
 -DCMAKE_PREFIX_PATH="/opt/homebrew/opt/icu4c@78;/opt/homebrew/opt/libxml2;/opt/homebrew/opt/gettext;/opt/homebrew" \
 -DPORT=GTK -DUSE_GTK4=OFF -DENABLE_QUARTZ_TARGET=ON -DENABLE_X11_TARGET=OFF -DENABLE_WAYLAND_TARGET=OFF \
 -DENABLE_BUBBLEWRAP_SANDBOX=OFF -DENABLE_DOCUMENTATION=OFF -DENABLE_GAMEPAD=OFF -DENABLE_INTROSPECTION=OFF \
 -DENABLE_JOURNALD_LOG=OFF -DENABLE_MINIBROWSER=ON -DENABLE_SPEECH_SYNTHESIS=OFF -DENABLE_WEBGL=OFF \
 -DUSE_FLITE=OFF -DUSE_GBM=OFF -DUSE_GSTREAMER_GL=OFF -DUSE_LIBBACKTRACE=OFF -DUSE_LIBDRM=OFF \
 -DUSE_LIBHYPHEN=OFF -DUSE_SPIEL=OFF -DUSE_SYSTEM_MALLOC=OFF -DUSE_SYSTEM_SYSPROF_CAPTURE=OFF \
 -DUSE_SYSPROF_CAPTURE=OFF -DUSE_APPLE_ICU=OFF -DICU_ROOT=/opt/homebrew/opt/icu4c@78 \
 -DPython_EXECUTABLE="$(command -v python3)" -DRuby_EXECUTABLE="$(command -v ruby)"
grep -q '^#define WTF_PLATFORM_QUARTZ 1' build/cmakeconfig.h
grep -q '^#define USE_SKIA 1' build/cmakeconfig.h
if [[ ${1:-} == --configure-only ]]; then exit 0; fi

export CPATH=/opt/homebrew/opt/libgcrypt/include:/opt/homebrew/opt/libgpg-error/include:/opt/homebrew/opt/libtasn1/include
nice -n 10 ninja -C build -j "${JOBS:-3}"
cmake --install build
for helper in "$prefix"/libexec/webkit2gtk-4.1/*; do
    if ! otool -l "$helper" | grep 'path @executable_path/../../lib' >/dev/null; then
        install_name_tool -add_rpath '@executable_path/../../lib' "$helper"
    fi
    codesign --force --sign - "$helper"
    codesign --verify --strict "$helper"
done
printf 'Installed WebKitGTK at %s\n' "$prefix"
