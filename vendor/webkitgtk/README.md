# Fractional font metrics for WebKitGTK on macOS

Haxchafa sends the page as pixels, so changing the terminal's font cannot repair spacing inside a page. WebKitGTK 2.52.4 on Quartz can use whole-pixel glyph advances even when the final snapshot has two device pixels per point. Two adjacent letters can look crowded while another pair looks too far apart.

[The patch](quartz-fractional-metrics.patch) changes `FontRenderOptions::useSubpixelPositioning()` for antialiased Quartz text. WebKit's existing Skia code then enables subpixel positioning and linear metrics and disables grid hinting. This keeps fractional advances at layout time, before the Retina transform. HarfBuzz still handles kerning and the site still chooses its fonts, tracking, ligatures and zoom. The patch leaves Linux, aliased text and the engine's special test mode alone.

## Inputs

- [WebKitGTK 2.52.4](https://webkitgtk.org/releases/webkitgtk-2.52.4.tar.xz) with its SHA-256 pinned in [build-quartz.sh](build-quartz.sh)
- [MacPorts webkit2-gtk](https://github.com/macports/macports-ports/tree/ff5b705edd6852dc17f8d670ce9e56429f982ac9/www/webkit2-gtk) with the port recipe, compatibility patches and stubs pinned by [macports.sha256](macports.sha256)
- The repository's Quartz patch, applied last with no fuzzy matching

The script uses the verified MacPorts post-extraction block and patch order. It skips the legacy SDK workaround for missing kernel headers. WebKit sources, compiled libraries and profiles stay outside Git. The upstream archive contains WebKit's license notices.

## Build on Apple Silicon

The reference environment uses macOS 26, Apple Clang 17, the Command Line Tools SDK and Homebrew in `/opt/homebrew`. This is a local development build. The Linux process sandbox is disabled on Quartz. Use trusted content and keep the engine up to date.

```sh
brew install bison cmake ninja perl pkgconf python ruby tcl-tk xz \
  at-spi2-core cairo enchant fontconfig freetype gettext glib gstreamer gtk+3 \
  harfbuzz icu4c@78 jpeg-turbo jpeg-xl libavif libepoxy libgcrypt libgpg-error \
  libpng libsecret libsoup libtasn1 libxml2 little-cms2 webp woff2
export QUARTZ_PREFIX="$HOME/.local/opt/webkitgtk-quartz-2.52.4-hax1"
vendor/webkitgtk/build-quartz.sh
```

Run from Haxterminal's root. The script builds and signs the helpers for a separate prefix. Keep the prefix in place because WebKit uses its absolute helper paths. Set `JOBS=2` on memory-constrained Macs. The default is three. Rerun the same command to resume a stopped Ninja build.

Use `--prepare-only` to verify and patch the source, or `--configure-only` to also check dependencies and generate Ninja files. `QUARTZ_WORK` defaults to `~/Library/Caches/haxterminal-quartz-2.52.4`. Choose a fresh work directory after changing patches. For an offline build, prepopulate the work directory with the release archive and files named in the checksum manifest.

## Verify and install

Build the [GTK Haxbrowser checkout](../../README.md#optional-haxbrowser-module) alongside Haxterminal and put its tools on PATH. Keep `QUARTZ_PREFIX` exported during these commands.

```sh
export PATH="$(cd ../haxbrowser && pwd):$PATH"
make -j3 app
otool -l build/browser/Haxbrowser.dylib | grep 'path .*webkitgtk'
make test-typography test-inline test-pwa test-sharing test-browser
make install-app
```

The typography test uses a local page and disposable profile. It checks individual Georgia letter widths, Times New Roman pair kerning, resizing and zoom. A stock engine with integer advances should fail the fractional-width assertion. The other tests cover actual Kitty frames, pointer targets, login persistence and profile isolation.

Restart the inline command to load the new engine. An already running WebKit process keeps its original libraries. The standalone Haxbrowser application links its engine separately. To roll Haxterminal back, export the old `QUARTZ_PREFIX` and run `make install-app` again.

## Updating the patch

For another WebKit release, update the archive digest and MacPorts revision together. Review the port's extraction block and patch conditions before updating the manifest. Check the Skia font initialization and HarfBuzz advance paths, apply the patch in a fresh directory and rerun the tests at normal and Retina scale. Use a new install prefix so a failed build leaves the previous engine available.
