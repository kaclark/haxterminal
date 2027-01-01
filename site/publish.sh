#!/bin/sh
# Run on the release host, alongside compose.yml.
set -eu
export LC_ALL=C
die() { echo "$*" >&2; exit 1; }
[ "$#" = 5 ] || die "Usage: $0 PRODUCT linux|macos x86_64|arm64 VERSION FILE"
case "$1" in hax8|haxterminal|haxbrowser) ;; *) die "Unknown app" ;; esac
case "$3" in x86_64|arm64) ;; *) die "Unknown CPU" ;; esac
case "$4" in ''|[!0-9]*|*[!a-zA-Z0-9.-]*|*..*) die "Invalid version" ;; esac
[ "${#4}" -le 48 ] || die "Version too long"
[ -f "$5" ] && [ -s "$5" ] || die "Missing or empty file"
case "$2:$5" in
    linux:*.tar.gz) ext=tar.gz; tar -tzf "$5" >/dev/null ;;
    macos:*.zip) ext=zip; unzip -tq "$5" >/dev/null ;;
    macos:*.dmg) ext=dmg ;;
    *) die "Use Linux .tar.gz or macOS .zip/.dmg" ;;
esac
key=$1-$2-$3
name=$key-$4.$ext
dir="$(dirname "$0")/releases"
mkdir -p "$dir"
tmp=$(mktemp -d "$dir/.upload.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
cp -- "$5" "$tmp/$name"
(cd "$tmp" && sha256sum "$name" > "$name.sha256")
printf '%s\n' "$name" > "$tmp/current"
chmod 644 "$tmp"/*
# Link with no replacement so an existing download URL never changes.
ln "$tmp/$name" "$dir/$name" || die "Use a new version"
ln "$tmp/$name.sha256" "$dir/$name.sha256"
mv -f "$tmp/current" "$dir/$key.current"
printf 'Published /downloads/%s\n' "$name"
