# Linux port and handoff

The Linux build supports Haxbrowser tabs, interactive inline HTML, installed web apps, shared profiles and Kitty images and video. Plain `make` builds the terminal without WebKit or a source download. Use `WITH_BROWSER=1` on both build and install commands to include the web tools.

## Reproduce the Docker run

Run these commands from Haxterminal with Docker BuildKit and a sibling [Haxbrowser](https://github.com/kaclark/haxbrowser) checkout. The adapter is tested against `d438b5e36aed6e48d3498f2dc43f9b23b3f30e03`. Check the revision with `git -C ../haxbrowser rev-parse HEAD`. Use a separate checkout if your working tree is on another version.

```sh
docker build --build-context haxbrowser=../haxbrowser -f linux/Dockerfile -t haxterminal-linux .
docker run --rm --init haxterminal-linux
```

The Ubuntu 24.04 image builds the standalone browser, both terminal variants and the Chafa fork as the unprivileged `ubuntu` user. Its default command runs the tests. No host display, home directory, keyring or privileged container is needed. The first build needs the Ubuntu repositories and the Chafa release server.

To extract the installed files for another Ubuntu system with the same architecture and shared libraries, run

```sh
mkdir -p build
docker run --rm haxterminal-linux tar -C /home/ubuntu/.local -czf - bin lib share > build/haxterminal-linux.tar.gz
```

The archive contains Haxterminal and its module, helper and demo. Install standalone Haxbrowser separately for PWA registration and the browser control tools. Keep the directory layout intact.

## Native build

On Ubuntu 24.04, install the following packages. The last two lines include test tools for X11, Wayland, media and the disposable keyring.

```sh
sudo apt install build-essential pkg-config libgtk-3-dev libepoxy-dev libpng-dev zlib1g-dev \
  libjson-glib-dev libwebkit2gtk-4.1-dev libsqlite3-dev libsoup-3.0-dev libsecret-1-dev \
  libglib2.0-dev librsvg2-dev libfreetype-dev curl ca-certificates xz-utils patch \
  bubblewrap xdg-dbus-proxy gnome-keyring libgl1-mesa-dri fonts-dejavu-core \
  python3 python3-pil dbus-x11 weston xvfb xauth xdotool chafa mpv ffmpeg
make -C ../haxbrowser -j4
make -j4 WITH_BROWSER=1
make WITH_BROWSER=1 install PREFIX="$HOME/.local"
export PATH="$HOME/.local/bin:$(cd ../haxbrowser && pwd):$PATH"
haxterminal --browser
```

For a different source location, set `HAXBROWSER=/path/to/haxbrowser` on each make command. To work offline, put the Chafa 1.18.3 source archive in `build/chafa-1.18.3.tar.xz` before building. The recipe checks the SHA-256 before extraction. Run `make clean` before switching browser revisions.

## Using the port

Press **Ctrl+Shift+B** for Haxbrowser. **Ctrl+Shift+L** opens its address prompt. **Ctrl+Shift+T** creates a shell tab. **Ctrl+Shift+W** closes the current web tab or terminal pane. Press **F8** to pause or enable browser control. Terminal agent access is independent.

Press **Ctrl+Shift+J** in a terminal tab or enter `:shell` in an inline app to open a five-row shell below it. The same shortcut hides the shell while its commands keep running. The desktop groups visible `--session` and `--agent` windows separately under the `haxtools` Wayland app ID or `Haxtools` X11 class.

For browser games, launch the app directly in a new Haxterminal window and press a controller button with the game pane focused. Haxterminal forwards pane focus to the inline WebKit host so its Gamepad API can receive input. Switching to the drawer or another tab moves focus away. Headless sessions and tmux lack the direct pane connection.

In a regular Haxterminal shell, run these one at a time. Use **Esc** to background a page, **Ctrl+Z** to suspend playback or **Ctrl+C** to close it. Press **q** to leave mpv.

Use **Ctrl+Shift+G** in a shell or **:renderer** followed by Enter in an inline app to switch between OpenGL and Cairo across the window. The current renderer is also a button in the inline toolbar at 80 columns or wider (90 with browser agent controls). The switch preserves shared buffers, the live page and its playback position. If OpenGL is unavailable the pane uses Cairo.

```sh
haxchafa -f kitty assets/haxterminal.svg
haxchafa --html --demo
mpv --vo=kitty --vo-kitty-use-shm=no movie.mp4
haxchafa --apps
haxchafa --apps --plain
haxchafa --app wikipedia /wiki/Joseph_Schumpeter
```

`haxchafa --apps` prints installed logos with blue launch keywords. In UTF-8 tmux panes the grid uses Chafa symbols, including when `allow-passthrough` is off. Rerun it after resizing the pane. Use `--plain` for the full app names. Piped output automatically uses the text list.

The Wikipedia example requires that keyword in the selected Haxbrowser catalog. For apps installed in `work`, launch `haxterminal --browser-profile work` and run `haxchafa --apps` in a shell tab. Alternatively, use `haxchafa --app wikipedia --profile work` from a regular shell. See [catalog selection](../README.md#installed-web-apps-in-a-terminal) for persistent defaults.

For video apps, click the preview to load the player. If the player remains paused, click Play inside it. The normal Haxbrowser autoplay policy applies. On Ubuntu, install `gstreamer1.0-plugins-good`, `gstreamer1.0-plugins-bad` and `gstreamer1.0-libav` for common web video formats.

| Desired sign-in | Inline command | Browser command |
| --- | --- | --- |
| Existing inline PWA | `haxchafa --app wikipedia` | `haxchafa --app wikipedia --desktop` |
| Standalone Linux Haxbrowser profile | `haxchafa --app wikipedia --shared` | `haxbrowser --profile default --app wikipedia` |

Each row uses a separate WebKit store. Quit its previous owner first. An embedded tab holds the profile until its Haxterminal process exits. Use `haxterminal --browser-profile default` for a full tab on the standalone Linux profile. The ordinary browser tab uses the separate `haxterminal` profile.

Both PWA modes use the catalog profile and exact origin for saved passwords. On Linux, run a Secret Service provider such as GNOME Keyring in the desktop D-Bus session. Keep control paused when signing in and review the save prompt. No cookies or passwords are transferred across operating systems. See [login behavior](../README.md#share-a-login) for agent restrictions and session expiration.

## Maintenance and verification

- `src/browser_host.c` loads the GTK adapter relative to the executable. The build tree uses `build/lib/haxterminal/Haxbrowser.so`. Installed binaries use `PREFIX/lib/haxterminal/Haxbrowser.so` and `PREFIX/share/haxterminal/signal.html`.
- `browser/build.mk` patches copies of Haxbrowser sources under `build/browser`. Update `browser/host.patch` when the upstream GTK interfaces change. Linux links the module with libsecret. The macOS build uses the same adapter and Keychain.
- `browser/html.c` hosts the Linux inline view in a hidden GTK window so WebKit loads video. Only the child view is mapped. Interactive local playback draws the current WebKit backing store into shared buffers. The direct-stream fallback disables WebKit’s DMA-BUF renderer for offscreen snapshots and uses the Chafa fork in `vendor/chafa` to encode frames. SGR 1016 carries pixel coordinates through libvterm. Use a direct PTY that reports its pixel dimensions.
- `make WITH_BROWSER=1 test-typography` checks fractional advances and kerning across resize and zoom on the system WebKitGTK. For inline pages Haxchafa sets slight hinting in its own process when GTK would use full or medium hinting. Desktop font settings stay unchanged.
- `tests/inline.py` serves a local WebM clip on Linux and checks both playback time and the displayed frame after a color change. This test requires FFmpeg, Pillow and the GStreamer good plugins.
- `linux/test.sh` runs terminal, agent and GUI checks plus browser control, MCP, HTML, PWA, profile locking, password and installed-path tests. The login fixtures use loopback sites and disposable profiles. `tests/autofill.py` saves a test login in standalone Haxbrowser and verifies that both inline modes can fill and submit it.
- `tests/media.py` checks the logo, CSS hover and click on a three-pixel target, shortcuts, video pixels and shell return under Xvfb. It covers Cairo and Mesa software OpenGL. `linux/wayland.sh` repeats browser, inline and session tests under nested Weston.

The verified Docker platform is Ubuntu 24.04 ARM64. Before releasing for another target, repeat the suite on that architecture and check hardware acceleration, fractional scaling, clipboard and keyring prompts in a logged-in desktop session.

## Measure inline playback

Run the following in a desktop session with the browser-enabled build and FFmpeg. Keep the benchmark window visible.

```sh
export PATH="$PWD/build/bin:$PWD/../haxbrowser:$PATH"
python3 tests/frame_rate.py ./haxterminal
python3 tests/frame_rate.py ./haxterminal --software
HAXCHAFA_STREAM=1 python3 tests/frame_rate.py ./haxterminal
```

The first two runs use a private per-pane socket and up to three reusable Linux memfd buffers. The second starts with Cairo. The third uses compressed Kitty packets. New shell processes inherit the channel when Haxterminal starts, so restart the terminal after upgrading from a version without it. On a GPU-enabled desktop WebKit can use its normal compositor and Haxterminal uploads changed pixels to an OpenGL texture. Cairo and headless snapshots can read the same pixels.

For an agent-enabled test pane, compare two `haxterminal ctl --json status` samples. Divide the changes in `image_frames`, `shared_frames` and `drawn_frames` by elapsed seconds. They count accepted images, the shared subset, and draws containing a new image. Headless mode does not draw to a screen. The `renderer` field identifies the terminal renderer. These metrics do not establish which video decoder the browser chose.
