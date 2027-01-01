# Hax Suite release site

[Open the site](https://gethax.piprocess.org/) or run `haxchafa https://gethax.piprocess.org/` in a current Haxterminal. Older builds use `haxchafa --html https://gethax.piprocess.org/`.

## Launch film and demos

Hover over the eye for the 30-second launch film. Click the eye or choose **Watch film** to open the player. The three app previews loop silently while visible. Use the pause button on any preview or enlarge it to watch from the start. Reduced motion and data saver disable automatic playback when the browser reports those preferences. The PWA stores the posters offline. Playback requires a connection.

The clips show Linux builds on an isolated display at 960 × 600. Hax8 runs a scripted exchange that reads and edits a real sample stylesheet. Haxterminal runs `haxchafa --html --demo` and opens its shell drawer with Ctrl+Shift+J to show that file. Haxbrowser uses Vim hints on the release site and toggles agent access with F8.

To regenerate the film from the three MP4 recordings, install FFmpeg with libx264 and libvpx, Cairo, Pango, DejaVu Sans Mono and uv. From the repo root run the following in a temporary working directory. The renderer writes the MP4, WebM and poster to `site/public/`. The Manim chapter lengths and FFmpeg timings assume the current captures.

```sh
render="$PWD/site/film/render.sh"
(cd "$(mktemp -d)" && uv run --no-project --with manim==0.22.1 --with fonttools --with brotli sh "$render")
```

## Appearance and launcher icons

The page follows the system color scheme. Use the moon or sun button to save a preference for this site. The installed PWA uses the red H. Its download shortcuts use the same artwork as each desktop app. Platforms that mask their own icons use a full-bleed red tile.

Run `site/icons.sh` from the Haxterminal root with `rsvg-convert` and sibling checkouts of Scribe and Haxbrowser. Edit the original artwork in `scribe/linux/hax8.svg`, `haxterminal/assets/haxterminal.svg`, `haxbrowser/assets/haxbrowser.svg` or the suite’s `site/public/mark.svg` and `maskable.svg`. Commit the generated web icons with changes to those sources.

## Run on the Linux host

From the Haxterminal checkout, start the service with Docker Compose.

```sh
cd site
docker compose up -d --build
curl -fI http://127.0.0.1:7655/
python3 test.py
```

The current HTTPS endpoint forwards to loopback port 7655. Keep that route in place. On another host use an HTTPS reverse proxy and mount at the domain root. Use `HAX_PORT=7656 docker compose up -d` if you need another local port. The integration test uses a separate container and temporary release directory. The publishing and testing tools use GNU tar, sha256sum, unzip and Python 3 on the host.

The facil.io C service renders the catalog on each request. The ink swatches run [client.c](client.c) compiled to WebAssembly. The [browser bridge](public/bridge.js) connects the canvas and install prompt. A small [service worker](public/sw.js) keeps the guide and artwork available offline. Downloads require a connection. The [service worker registration API](https://developer.mozilla.org/en-US/docs/Web/API/ServiceWorkerContainer/register) requires a secure context. Bump the worker cache version when changing the cached asset list.

## Install from GitHub

On Linux or macOS, run `curl -fsSL https://gethax.piprocess.org/install.sh | sh` for the suite. The short address redirects to the [installer on main](../install.sh). Use `sh install.sh --dry-run` in the checkout to check availability. Run `python3 tests/installer.py` from the repository root on Linux for the offline installer tests.

The [ARM64 Termux guide](https://gethax.piprocess.org/#get-termux) uses the tagged installer command from the [Termux release notes](../termux/release.md). Omitting `--tag` builds from source in Termux. The three Android packages and their checksums come directly from GitHub. When publishing a new Termux release, update the tag and filenames in [index.html](public/index.html), bump the cache version in [sw.js](public/sw.js), run `python3 site/test.py` from the repository root and redeploy the site.

The desktop catalog and GitHub Releases update separately. After uploading and verifying archives, follow the [release handoff](../docs/macbook-release.md#4-upload-to-linux-and-publish-on-github) to update `site/github-release.sha256` and push a fresh `suite-*` tag. Keep one record for each supported app, operating system and CPU. Choose ZIP for macOS installer builds. The website also accepts DMG for manual installation.

## Upload a release

Use SSH access to the Linux machine. The public web server has a read-only mount and no upload endpoint. Run the commands below on the build machine. Replace the SSH host alias and checkout path if yours differ. The public web address only serves HTTPS.

```sh
host=fenchel@YOUR_LINUX_SSH_HOST
site=void/www/git/haxterminal/site
ssh "$host" 'mkdir -p ~/hax-incoming'
```

The publisher accepts `PRODUCT OS CPU VERSION FILE`. Products are `hax8`, `haxterminal` and `haxbrowser`. Use `linux` with a .tar.gz or `macos` with a .zip or .dmg. CPUs are `x86_64` and `arm64`. Start the version with a digit and use letters, digits, dots and hyphens. Use a new version for each replacement.

### Linux

For existing builds, skip the packaging step. To create all three Ubuntu archives, check out [Haxbrowser](https://github.com/kaclark/haxbrowser) and [Scribe](https://github.com/kaclark/scribe) beside Haxterminal. Install the [Linux build dependencies](../docs/linux-port.md#native-build) and the [Hax8 dependencies](https://github.com/kaclark/scribe#hax8-on-linux) plus `file`. Use clean source trees with matching compiled objects. Run the tests in each checkout first.

From the Haxterminal root, package the three apps with installation notes and source. Check the architecture with `uname -m`. Use `arm64` for aarch64. The example assumes x86-64.

```sh
site/package-linux.sh
scp build/releases/*.tar.gz "$host:hax-incoming/"
for app in hax8 haxterminal haxbrowser; do
  ssh "$host" "cd $site && ./publish.sh $app linux x86_64 1.0.0 ~/hax-incoming/$app.tar.gz"
done
```

On the release host itself you can skip SSH and run, for example, `site/publish.sh hax8 linux x86_64 1.0.0 build/releases/hax8.tar.gz` from the checkout root.

### macOS

Build and test on the Mac. The current developer builds use local signing and dependencies. Check the package on another Mac, include the required libraries or installation instructions, and prepare signing and notarization for distribution. Keep the HaxTools helper inside Haxterminal. Include haxmcp and haxctl with Haxbrowser and document installation of the tools in `~/.local/bin`. Check Hax8 with a signed-in Codex CLI. Include license notices and the corresponding source for distributed GPL builds.

| Product | Build from the indicated repository | Bundle |
| --- | --- | --- |
| Hax8 | Scribe, `make haxcodex-mac` | `dist/mac.noindex/Hax8.app` |
| Haxterminal | Haxterminal, `make -j4 app` | `build/apps.noindex/Haxterminal.app` |
| Haxbrowser | Haxbrowser, `make -j4 app` | `build/Haxbrowser.app` |

Stage each tested bundle with its supporting files in a folder named after the product. For example, use `release/hax8/Hax8.app`. Run the following for Apple silicon. For an Intel build replace `arm64` with `x86_64`.

```sh
for app in hax8 haxterminal haxbrowser; do
  ditto -c -k --keepParent "release/$app" "$app.zip" &&
  scp "$app.zip" "$host:hax-incoming/" &&
  ssh "$host" "cd $site && ./publish.sh $app macos arm64 1.0.0 ~/hax-incoming/$app.zip" || break
done
```

### Verify or roll back

The publisher checks the archive structure of ZIP and tar.gz files. Verify disk images on macOS before upload. The script creates a versioned file, its SHA-256 checksum and an atomic `.current` pointer. Refresh the site and open **Get Hax8**, **Get Haxterminal** or **Get Haxbrowser**. No container restart is needed. Compare the public download with the original build.

```sh
name=hax8-macos-arm64-1.0.0.zip
curl -fSLo check.zip "https://gethax.piprocess.org/downloads/$name"
cmp hax8.zip check.zip
```

Keep the host's `site/releases/` directory backed up separately. Git and Docker builds exclude it. To roll back, put the previous published filename alone in the matching pointer on the host. Keep its checksum beside it.

```sh
cd site/releases
old=hax8-macos-arm64-1.0.0.zip
sha256sum -c "$old.sha256" &&
  printf '%s\n' "$old" > .rollback &&
  mv .rollback hax8-macos-arm64.current
```

Moving a pointer hides that version from the catalog. Older URLs remain usable while the corresponding files exist.
