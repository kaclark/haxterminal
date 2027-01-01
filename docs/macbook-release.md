# MacBook handoff for Hax Suite releases

Build and test on the Mac. The release host stays on Linux. The installer reads one `SHA256SUMS` file from the latest [GitHub release](https://github.com/kaclark/haxterminal/releases). Each release needs **every supported platform**, including the existing Linux archives. The website's upload directory is the staging area for GitHub Releases.

For first-time individual enrollment, signing certificates and notarization credentials, follow the [Apple Developer setup checklist](apple-developer-setup.md) before preparing public distribution builds.

## 1. Sync the three checkouts

Use a logged-in desktop and sibling checkouts. Preserve local changes, running Hax8 sessions and the installed apps. Start in the Haxterminal checkout.

```sh
for repo in . ../haxbrowser ../scribe; do
  git -C "$repo" status --short
  git -C "$repo" pull --ff-only || break
  git -C "$repo" rev-parse HEAD
done
uname -m
sysctl -n hw.optional.arm64
```

An Apple silicon Mac reports 1 for the last command. Use a native arm64 shell and arm64 dependencies there. Publish an x86_64 build only after checking the Intel binaries, linked libraries and execution on Intel. Never relabel an arm64 build. The [Haxterminal adapter](../README.md#optional-haxbrowser-module) currently targets Haxbrowser `b529829`. Check any newer revisions for patch compatibility.

## 2. Build and exercise the workspace

Read the [Mac setup and Finder checklist](../AGENTS.md), the [Quartz engine guide](../vendor/webkitgtk/README.md) and [Scribe launcher guide](https://github.com/kaclark/scribe/blob/main/macos/README.md). Use Xcode tools, Homebrew libraries, Go 1.26 or newer and the patched Quartz WebKitGTK 4.1 engine. The following commands build development copies. The Hax8 Mac test needs installed companion apps, haxmcp and Python 3. Run the installation and Finder checks on a test Mac or separate account.

```sh
brew install pkgconf gtk+3 libepoxy libpng json-glib librsvg libsoup glib json-c ffmpeg
make -C ../haxbrowser -j4 app
make -C ../haxbrowser test
make -j4 app
export PATH="$PWD/build/apps.noindex/Haxterminal.app/Contents/MacOS:$PWD/../haxbrowser:$PATH"
make test test-agent test-gui test-browser test-inline test-metal test-pwa test-sharing
make -C ../scribe haxcodex-mac
make -C ../scribe test-haxcodex
```

Verify `haxchafa https://gethax.piprocess.org/`, the shell drawer, and the Hax8 link to pane 1 and a browser tab. Keep the nested HaxTools app intact. If packaging a new engine, rerun [Metal playback checks](macos-metal.md#verification). Test with another user account for dependencies on the build user's home directory.

## 3. Prepare the signed ZIP files

The project builds use local ad-hoc signatures and external libraries. For distribution, check `otool -L` and runtime paths for the apps, browser module, WebKit processes and helpers. Resolve build-machine-only paths. Include dependencies or document the tested runtime setup. Prepare Developer ID signing, notarization and stapling before distributing to other Macs. Check the app with `codesign --verify --deep --strict` and `spctl --assess --type execute`. Preserve the original app signatures when archiving. Include source and license notices for the builds you distribute.

Use a fresh staging directory. The installer expects these exact paths below the ZIP root.

| ZIP | Required contents |
| --- | --- |
| Hax8 | `hax8/Hax8.app`, including `Contents/MacOS/Hax8Launcher` and `Contents/MacOS/hax8` |
| Haxterminal | `haxterminal/Haxterminal.app`, including `Contents/Helpers/HaxTools.app`, `Contents/Frameworks/Haxbrowser.dylib` and `Contents/MacOS/haxchafa` |
| Haxbrowser | `haxbrowser/Haxbrowser.app`, `haxbrowser/bin/haxctl` and `haxbrowser/bin/haxmcp` |

From Haxterminal, copy the tested distribution builds into staging. Adjust the source paths if signed output lives elsewhere.

```sh
stage=$(mktemp -d)
mkdir -p "$stage/hax8" "$stage/haxterminal" "$stage/haxbrowser/bin"
ditto ../scribe/dist/mac.noindex/Hax8.app "$stage/hax8/Hax8.app"
ditto build/apps.noindex/Haxterminal.app "$stage/haxterminal/Haxterminal.app"
ditto ../haxbrowser/build/Haxbrowser.app "$stage/haxbrowser/Haxbrowser.app"
cp -p ../haxbrowser/haxctl ../haxbrowser/haxmcp "$stage/haxbrowser/bin/"
```

Add the corresponding sources, notices and runtime instructions to each product directory. Check the main binaries and both helpers, and inspect any bundled libraries for matching architecture slices. Set a fresh version and run from the same shell.

```sh
arch=arm64
version=1.0.0
(
  set -eu
  cd "$stage"
  for app in */*.app; do codesign --verify --deep --strict "$app"; done
  for f in */*.app/Contents/MacOS/* haxbrowser/bin/* haxterminal/*.app/Contents/Frameworks/Haxbrowser.dylib haxterminal/*.app/Contents/Helpers/HaxTools.app/Contents/MacOS/haxterminal; do
    lipo "$f" -verify_arch "$arch"
  done
  for product in hax8 haxbrowser haxterminal; do
    archive="$product-macos-$arch-$version.zip"
    ditto -c -k --keepParent "$product" "$archive"
    shasum -a 256 "$archive" >> mac.sha256
  done
)
```

## 4. Upload to Linux and publish on GitHub

Use the SSH alias for the Linux host. Its SSH address can differ from the public HTTPS domain. Set `repo` to the checkout path relative to the SSH user's home. Each upload updates the website immediately. The GitHub release changes only when you push the suite tag.

```sh
host=YOUR_LINUX_SSH_ALIAS
repo=void/www/git/haxterminal
ssh "$host" 'mkdir -p ~/hax-incoming'
scp "$stage"/*.zip "$stage/mac.sha256" "$host:hax-incoming/"
ssh "$host" "cd ~/hax-incoming && sha256sum -c mac.sha256" &&
for product in hax8 haxbrowser haxterminal; do
  ssh "$host" "cd $repo/site && ./publish.sh $product macos $arch $version ~/hax-incoming/$product-macos-$arch-$version.zip" || break
done
```

Confirm all three uploads succeeded. In the **Mac checkout**, refresh only the entries for this architecture. Check that the other architectures and Linux rows remain intact. Choose a fresh tag for each publication.

```sh
git pull --ff-only
manifest=site/github-release.sha256
grep -v -- "-macos-$arch-" "$manifest" > "$stage/next"
cat "$stage/mac.sha256" >> "$stage/next"
cp "$stage/next" "$manifest"
git diff -- "$manifest"
```

After reviewing the hashes, push the commit and tag.

```sh
tag="suite-$version-macos-$arch"
git add site/github-release.sha256
git commit -m "Include macOS $arch builds in Hax Suite $version" &&
git push origin main &&
git tag "$tag" &&
git push origin "refs/tags/$tag"
```

The [release workflow](../.github/workflows/suite-release.yml) downloads every listed archive from gethax.piprocess.org, checks the committed digests and attaches all builds plus `SHA256SUMS` to the tagged GitHub release. Watch [Actions](https://github.com/kaclark/haxterminal/actions/workflows/suite-release.yml) for completion. A checksum mismatch stops publication. Keep older files available while manifests reference them.

## 5. Verify on a clean Mac

```sh
sh install.sh --dry-run --tag "$tag"
sh install.sh --tag "$tag"
sh install.sh --dry-run
```

Expect Haxterminal and Haxbrowser in `/Applications`, Hax8 in `~/Applications` and tools under `~/.local/bin`. Verify normal Finder launch, HaxTools isolation, Hax8 project selection, inline rendering and the app catalog. Ask the Linux host to run `sh install.sh --dry-run` as well. Record the OS, CPU, revisions and any dependencies still required. A rollback can use `sh install.sh --tag PREVIOUS_SUITE_TAG` for a previous release supporting the same CPU.
