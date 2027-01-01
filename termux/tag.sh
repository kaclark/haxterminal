#!/bin/sh
# Create a tag-only commit with native release assets. Never change the index
# or add binaries to the main branch. Inspect the tag before pushing it.
set -eu
cd "$(dirname "$0")/.."
version=${1:?Usage: sh termux/tag.sh VERSION}
case "$version" in *[!0-9.]*|.*) exit 1 ;; esac
tag=termux-$version
git diff --quiet HEAD -- . || { echo "Commit tracked changes first" >&2; exit 1; }
grep -F -- "--tag $tag" termux/release.md >/dev/null
(cd "build/$tag" && sha256sum -c SHA256SUMS)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export GIT_INDEX_FILE="$tmp/index"
git read-tree HEAD
for file in "build/$tag"/SHA256SUMS "build/$tag"/*.deb "build/$tag"/hax-sources-*.tar.gz; do
    blob=$(git hash-object -w "$file")
    git update-index --add --cacheinfo "100644,$blob,termux/assets/${file##*/}"
done
commit=$(git commit-tree "$(git write-tree)" -p HEAD -m "Stage $tag packages for GitHub Releases")
git tag "$tag" "$commit"
echo "Review with git diff --stat HEAD $tag, then publish with git push origin refs/tags/$tag"
