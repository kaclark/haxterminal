#!/bin/sh
# Keep the web catalog and installed shortcuts in sync with native artwork.
set -eu
cd "$(dirname "$0")/public"
cp ../../assets/haxterminal.svg haxterminal.svg
cp ../../../haxbrowser/assets/haxbrowser.svg haxbrowser.svg
cp ../../../scribe/linux/hax8.svg hax8.svg
for app in hax8 haxterminal haxbrowser; do
    rsvg-convert -w 192 "$app.svg" -o "$app-192.png"
done
for size in 192 512; do
    rsvg-convert -w "$size" mark.svg -o "icon-$size.png"
done
# OS masks supply the outside shape, so use the full-bleed red tile.
rsvg-convert -w 512 maskable.svg -o maskable-512.png
rsvg-convert -w 180 maskable.svg -o icon-180.png
