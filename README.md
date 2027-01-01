# haxterminal

A partial C port of [kitty](https://github.com/kovidgoyal/kitty) for Linux, macOS and [Termux on Android](#termux-on-android). It adapts kitty 0.32.2's keyboard encoder and uses a bundled copy of libvterm for VT emulation. The terminal runs independently of kitty, Python and Go.

Visit [Hax Suite](https://gethax.piprocess.org/) for desktop downloads and the install guide. The [release site documentation](site/README.md) covers running the container, packaging Linux builds and uploading Linux and macOS releases.

## Install Hax Suite

Download the [installer](install.sh) and run it as your regular user. On desktop Linux and macOS it installs Haxbrowser, browser-enabled Haxterminal and Hax8 together. Hax8 also needs a signed-in Codex CLI.

```sh
curl -fsSL https://gethax.piprocess.org/install.sh -o install.sh && sh install.sh
```

Run `sh install.sh --dry-run` to list matching [GitHub release assets](https://github.com/kaclark/haxterminal/releases). Pass `haxterminal` or `haxbrowser` for just that app. Use `--tag suite-VERSION` to pin a release. The installer checks every selected SHA-256 digest before copying any files. Existing files are backed up under `~/.local/share/hax/backups.noindex/`.

- Linux builds target Ubuntu 24.04. Use `sh install.sh --with-deps` to install the runtime libraries with apt. Commands go in `~/.local/bin` by default. Add it to your PATH if needed.
- On macOS, Haxterminal and Haxbrowser go in `/Applications`, Hax8 in `~/Applications` and CLI tools in `~/.local/bin`. The installer selects Apple silicon even from a Rosetta shell. See the [MacBook release handoff](docs/macbook-release.md) for preparing Mac packages.

The installer stops if the selected release lacks a matching build for your OS and CPU. Check availability before installing.

## Build and run

### Termux on Android

For **ARM64 Termux with Xfce4**, download `install.sh` from the [Termux release](https://github.com/kaclark/haxterminal/releases/tag/termux-2027.01.01.1) and run `sh install.sh --with-deps --tag termux-2027.01.01.1`. This verifies three native `.deb` packages and installs them with APT. The Haxterminal package includes Haxchafa and `haxvideo`. The desktop release remains separate.

To build from source, run the following in native Termux. The installer enables the X11 package repository with `--with-deps`, installs build dependencies, verifies pinned GitHub source archives, then stages Haxbrowser, Haxterminal with a linked browser tab, Haxchafa and Hax8 before installing into `$PREFIX`.

```sh
curl -fsSL https://gethax.piprocess.org/install.sh -o install.sh &&
  sh install.sh --with-deps suite
```

For a window, start [Termux:X11](https://github.com/termux/termux-x11) and run `DISPLAY=:1 haxterminal` if the server uses display 1. For a session without a display, run `haxterminal --headless` and use `haxterminal ctl list` from another Termux shell.

With Codex signed in, run `hax8-desktop ~/project` for a trusted project. Hax8 can run commands and edit files without further approval. Pass `haxterminal` or `haxbrowser` for just that app. Run `sh install.sh --dry-run` to see source revisions and the destination. Desktop release tags do not apply on Termux.

In an existing Xfce4 session, the default install adds **Haxterminal** under System, **Haxbrowser** under Internet and **Hax8** under Development. Run Haxchafa inside Haxterminal. To add it separately, run `sh install.sh --with-deps haxchafa`. This installs the CLI, `haxvideo`, browser module and demo without replacing `chafa`.

```sh
haxchafa --html --demo
haxchafa --apps --plain
```

The Termux WebKitGTK build tested here rounds glyph widths at 100% zoom and can fail to buffer web video when it tries to write to `/var/tmp`.

To build from trusted local companion checkouts, pass their repository roots. The installer copies build inputs into temporary directories, including uncommitted changes.

```sh
HAXBROWSER_SRC="$HOME/haxbrowser" SCRIBE_SRC="$HOME/scribe" sh install.sh suite
```

To build the current checkout directly, run

```sh
pkg install x11-repo
pkg install clang make pkg-config gtk3 libepoxy libpng zlib json-glib
make -j2
make test
```

For additional checks, install `python xorg-server-xvfb xdotool` with `pkg` and run `make test-agent test-gui`.

#### Experimental Android hardware video decoding

The Termux suite and Haxterminal package include `haxvideo` starting with 2027.01.01.1. Run `haxterminal --software -e haxvideo movie.mp4` from a Termux shell to play a file. To build just the playback tools from this checkout, run

```sh
pkg install clang make pkg-config mpv ffmpeg gst-plugins-base gst-plugins-good gst-plugins-bad
make install-termux-video
```

On the tested Pixel 6a, the Cairo terminal renderer played video reliably while the llvmpipe OpenGL renderer sometimes stalled. The `--software` flag on **Haxterminal** selects Cairo. Android MediaCodec still decodes the video. To use the current window, press Ctrl+Shift+G to switch renderers if needed, then run one of these commands.

```sh
haxvideo movie.mp4
haxvideo --html https://example.org/
haxvideo --app reader
haxvideo --software movie.mp4
```

The launcher requests mpv's `mediacodec-copy` decoder with Kitty output for files. For inline HTML and web apps it enables a private GStreamer decoder for H.264, VP8 and VP9 profile 0 and redirects WebKit's temporary video files into Termux storage. The decoder copies frames into CPU memory for display. Large terminal windows can still limit playback speed. Device and codec support vary. Use `haxvideo --software` before the file or `--html` to disable the experimental decoder while retaining the temporary file fix. Other mpv and browser sessions are unaffected.

Run `make test-termux-video` with a working X display, Python, Pillow, Haxchafa and `haxctl` available. The test verifies mpv hardware selection, software playback, inline video pixels and shared frames.

### macOS

With Xcode Command Line Tools and Homebrew installed, run

```sh
brew install pkgconf gtk+3 libepoxy libpng json-glib librsvg
make -j
open build/apps.noindex/Haxterminal.app
```

Run `make install-app` to install or update **Haxterminal** in Finder’s Applications folder. For a per-user installation, run `make install-app APPLICATIONS_DIR="$HOME/Applications"`. The installed copy survives `make clean`.

The app starts a login shell in your home directory. Visible `--session` and `--agent` windows run as HaxTools so opening Haxterminal in Finder keeps your shell separate from Hax8 and HaxCodex. The bundle is signed locally and uses the Homebrew libraries on this Mac. Keep those dependencies installed. No XQuartz server is required.

Use `./haxterminal` to start in the current working directory or to run the CLI and MCP commands below.

#### Optional Haxbrowser module

The Mac build includes an interactive browser when it finds a local Haxbrowser GTK checkout at `../haxbrowser` and WebKitGTK 4.1 at `~/.local/opt/webkitgtk-quartz-*`. Install the browser's build dependencies, including `libsoup`, and build its Quartz version first. You can pass `HAXBROWSER=/path/to/haxbrowser QUARTZ_PREFIX=/path/to/engine` to make. Use `make clean` when switching variants and `make HAXBROWSER= install-app` for a terminal-only build.

For the Mac build with fractional letter spacing, follow the [Quartz engine build and rollback instructions](vendor/webkitgtk/README.md). Use `make test-typography` to check font metrics, kerning and zoom in a live inline page.

The module uses Haxbrowser's GTK interface, WebKit view and control server. The adapter in `browser` patches build copies of the GTK sources, tested with Haxbrowser revision `b529829`. Other revisions may require updating the patch. Keep the Quartz engine installed. This local WebKitGTK build lacks the Linux process sandbox, so use care when opening untrusted sites.

With the module enabled, the first build also fetches the pinned Chafa 1.18.3 source release, verifies its SHA-256, and builds the local fork in `build/chafa-1.18.3`. For an offline build, put the release archive at `build/chafa-1.18.3.tar.xz` first. The app adds its own tools to the shell PATH. The fork is called `haxchafa` and leaves any existing `chafa` installation alone.

**Haxterminal.app uses Metal by default** for inline images and video. Toggle **View → Use Metal for Inline Images and Video** during playback, or start a Cairo window with `open -n /Applications/Haxterminal.app --args --software`. The standalone development CLI uses Cairo unless you pass `--metal`. See [Metal playback and benchmarks](docs/macos-metal.md).

### Linux

Use `make WITH_BROWSER=1` to include the GTK Haxbrowser tab, Haxchafa and installed web apps. The [Linux port handoff](docs/linux-port.md) covers dependencies, installation and testing. With the matching Haxbrowser checkout at `../haxbrowser`, build and test in Docker with

```sh
docker build --build-context haxbrowser=../haxbrowser -f linux/Dockerfile -t haxterminal-linux .
docker run --rm --init haxterminal-linux
```

Linux starts with OpenGL when available. Press **Ctrl+Shift+G** in a terminal pane to switch the whole window between OpenGL and Cairo without restarting the shell or reloading a page. In an inline app, type `:renderer` and press Enter, or click the current **OpenGL** or **Cairo** label on a wide toolbar. Use `--software` to start in Cairo. New windows use their own settings.

For the terminal alone on Ubuntu or Debian, run

```sh
sudo apt install build-essential pkg-config libgtk-3-dev libepoxy-dev libpng-dev zlib1g-dev libjson-glib-dev
make -j
./haxterminal
```

### Command line

The default command is your shell. You can pass an executable and its arguments directly. Use `--hold` to keep the first pane open after it exits.

```sh
./haxterminal -d /tmp /bin/bash
./haxterminal -c NONE -o font_size=14 --hold sh -c 'printf "\033[1;34mHello\033[0m\n"'
./haxterminal --software -T Editor -e vim
./haxterminal --help
```

For a per-user Linux installation, run `make install PREFIX="$HOME/.local"`. Include `WITH_BROWSER=1` to install the web tools too. Search for **Haxterminal** in Activities or run `haxterminal` in a shell. The launcher uses the desktop session’s PATH, so include `$HOME/.local/bin` there. Existing kitty files are left in place.

## Images and video

Run these in a Haxterminal shell. Chafa and mpv are optional external programs.

```sh
chafa assets/haxterminal.svg
chafa -f kitty picture.png
mpv --vo=kitty --vo-kitty-use-shm=no movie.mp4
```

New shells expose Haxterminal's PID as `KITTY_PID` so Chafa can detect inline graphics. Use `-f symbols` for character art. For mpv, check that `mpv --vo=help` lists `kitty`. Space toggles pause and `q` returns to the shell. Playback sends individual RGB frames through the PTY. Large windows can limit frame rate.

## Inline HTML

In a new browser-enabled Haxterminal shell, try

```sh
haxchafa https://gethax.piprocess.org/
haxchafa --html --demo
haxchafa --html ./report.html
haxchafa --html --rows 18 http://localhost:3000/
haxchafa --html --print ./report.html
```

The demo runs locally. Hover over a preset, drag the density slider or move over the canvas. Click the plot to hold it. Use `--print` to return after one viewport snapshot at page load. Apps that fetch data after load may need interactive mode.

Inline pages and PWAs fill the pane down to a one-row toolbar. Resize the window or drag a split divider to reflow the live page. Use `--rows N` to cap the page height. The page shrinks to fit smaller panes and grows back up to that limit.

### Run commands while watching a video

Press **Ctrl+Shift+J** to open a five-row shell beneath the current tab. On macOS, **⌘J** or **Shell → Toggle Shell Drawer** also works. In an inline page, type `:shell` and press **Enter**. The video stays visible and keeps playing above the prompt.

Press the shortcut again to hide the drawer and restore the previous pane's focus and space. Reopening it brings back the same shell, including any running commands. Use `exit` in the drawer to end that shell. Each terminal tab has its own drawer.

### Switch between an inline page and the shell

In a new Haxterminal window, look for **Esc Background** and **Suspend**. Both leave the page running in its original tab and switch to a shell tab. Haxterminal reuses that shell when available. **Click the app tab at the bottom to return**, or use **Ctrl+Shift+Left** for the previous tab. Suspended tabs are marked **[Suspended]** and resume when selected.

| Toolbar | Key | Command | Effect |
| --- | --- | --- | --- |
| Background | Esc | `:bg` or `:background` | Keep playback running and stop sending hidden frames |
| Suspend | Ctrl+Z | `:suspend` or `:sus` | Mute the view, pause accessible media and stop drawing until you return |
| < / > | | `:back` / `:forward` | Navigate the page history |
| Reload | | `:reload` | Reload the page |
| Close | Ctrl+C | `:q` or `:close` | End the inline session and return to its original shell |

Type **:** outside a text field or click **:** to open the command line. **Ctrl+O** also opens it while editing a form. Press **Enter** to run, **Ctrl+U** to clear or **Esc** to cancel. Narrow panes abbreviate Background as **BG**, Suspend as **Z** at the smallest widths and Close as **X**.

Suspension preserves the document and asks each embedded frame to pause its own audio and video. Only media that was playing is asked to resume. Scripts and network activity can continue. Custom players may advance while muted, and some sites require another click to play. Both modes retain the app's profile lock. To release it, return to the tab and close the app.

If the toolbar says **Esc Shell**, Esc still exits. This applies to older windows, headless sessions and other terminals without a direct Haxterminal tab connection.

### Rendering and input

This is a foreground command. A private Haxbrowser WebKit view runs the page and its JavaScript offscreen. On macOS and Linux, Haxterminal and Haxchafa exchange reusable shared buffers and update one image placement. macOS supports Metal and Cairo. Linux reuses an OpenGL texture when available. Other terminals and one-shot output use the Kitty image stream. Set `HAXCHAFA_STREAM=1` to force that fallback. Pixel mouse reporting (SGR 1016) carries motion, drag, click and scroll events back to WebKit. Type into focused controls or paste with **⌘V** on macOS or **Ctrl+Shift+V** on Linux. The bottom strip has back, forward and reload controls. Resize the pane to change the viewport. Use a direct PTY with an interactive stdin and stdout.

Use HTTP(S) for SPAs that need an origin, module imports or a development server. On macOS only open trusted content with the local Quartz engine. The inline view uses temporary browser data, suppresses downloads and permission prompts, and supports one foreground page. The final image stays visible in terminal history until cleared or evicted. It does not retain a running browser. For a persistent browser session and native browser UI use **⌘B** or **Ctrl+Shift+B**.

To share a live page with an agent, see [inline controls](docs/agent.md#inline-html). The HTML command requires the bundled Haxbrowser module. Ordinary image conversion still works with `haxchafa -f kitty picture.png`.

## Installed web apps in a terminal

Run `haxchafa --apps` to print a grid of installed Haxbrowser apps in the current pane. Each logo has a blue launch keyword underneath. Direct Haxterminal and Kitty sessions show full-resolution images. Inside UTF-8 tmux panes, Chafa draws colored symbols so the logos survive pane switches without passthrough. Missing icons use the app’s initial. Rerun it after resizing to fit the new width. Use `--apps --plain` for a text list with full app names. Pipes, redirected output and terminals without supported graphics use text automatically.

On macOS, standalone Haxbrowser, the embedded browser and haxchafa use the `quartz` app catalog by default. Installs, updates and removals in either browser affect the same list and Finder launchers. Rerun `haxchafa --apps` or reopen `:apps` to see changes. The embedded browser keeps its own cookies, passwords and agent permissions.

Use a keyword with `--app` and optionally provide an in-scope path or URL. In a window launched with `haxterminal --browser-profile work`, the embedded browser, shell tabs and splits use the `work` catalog.

```sh
haxchafa --apps
haxchafa --app wikipedia
haxchafa --app wikipedia /wiki/Joseph_Schumpeter
haxchafa --apps --profile work
```

For both commands, `--profile NAME` overrides the shell’s `HAXCHAFA_PROFILE`. Haxterminal sets this variable when you use `--browser-profile`. If the variable is unset or empty, haxchafa reads a single profile name from `$XDG_CONFIG_HOME/haxterminal/app-profile` (normally `~/.config/haxterminal/app-profile`). Without a preference the default is `quartz` on macOS and `default` on Linux. Selecting a catalog also selects the saved login profile. Inline site data stays separate unless you use `--shared`.

Haxbrowser checks the app identity and launches the PWA in the terminal pane. With no path, the app starts at its registered start URL. The toolbar shows the PWA keyword while the current page is within scope. The desktop installation stays unchanged.

### Share a login

Choose the pair that matches where you first signed in. Close one view before opening the other. Each WebKit store has one owner at a time.

| Where you signed in | Terminal command | Desktop command |
| --- | --- | --- |
| Inline PWA | `haxchafa --app wikipedia` | `haxchafa --app wikipedia --desktop` |
| Regular Haxbrowser profile | `haxchafa --app wikipedia --shared` | `haxbrowser --profile quartz --app wikipedia` |

The paired desktop window runs the bundled Haxbrowser UI. Both views of the inline PWA use `$XDG_DATA_HOME/haxterminal/webapps/APP_ID` (normally under `~/.local/share`). The `--shared` option opens the original Haxbrowser profile directly. It does not import or merge data. Use `--profile NAME` to select another profile. For Linux, replace `quartz` with `default` in the table. To use the standalone profile in a full browser tab, run `haxterminal --browser-profile default` on Linux or `open -n /Applications/Haxterminal.app --args --browser-profile quartz` on macOS. Quit that terminal process to release its profile.

**Saved passwords** use the catalog profile and exact origin through Haxbrowser’s macOS Keychain or Linux Secret Service integration. Focus a compatible login field to fill and submit the form yourself. Review any macOS access prompt and Haxbrowser’s Save or Update dialog. Persistent cookies and local storage survive relaunch subject to the site’s expiration rules. Session-only cookies can expire at exit.

Use a regular terminal without agent control to sign in. Interactive PWAs clear their image on exit. Use **Ctrl+C** to exit or [switch to a shell tab](#switch-between-an-inline-page-and-the-shell) to keep the app open. A one-shot `--print` keeps its snapshot. Saved logins are disabled for inline agent sessions and one-shot output. An enabled agent can still see signed-in site content. Shared and desktop modes reject `--agent`, `--print` and terminals marked as agent-controlled.

## Browser tab

On Linux, **Ctrl+Shift+B** opens Haxbrowser, **Ctrl+Shift+L** opens its address prompt and **Ctrl+Shift+W** closes a web tab. You can also launch with `haxterminal --browser`.

On macOS, press **⌘B** or choose **Shell → Open Haxbrowser** to open or focus the browser. The bottom tab bar switches between the browser and shells. The browser's own tabs are at the top. Use **⌘L** to enter a URL or search, **Ctrl+T** for a web tab, **⌘T** for a terminal tab, and **⌘W** to close the current tab. The last web tab closes the browser view. Haxbrowser's modal controls work here too. Its `:quit` closes browser windows and `:restart` is unavailable in the embedded view.

Regular launches use the separate `haxterminal` profile with browser control paused. Press **F8** to enable or pause it. Agent-enabled windows use a session-specific browser profile with control initially enabled. The browser and shell have separate control interfaces. See the [agent guide](docs/agent.md#embedded-haxbrowser) for discovery and automation.

## Agent control

Run `./haxterminal mcp --spawn` as an MCP stdio server for a fresh headless session, or start a window with `./haxterminal --agent` to share it with a trusted local client. A regular launch leaves control disabled.

```sh
# In one terminal
./haxterminal --headless --session demo -c NONE /bin/sh

# In another terminal
./haxterminal ctl --session demo list
./haxterminal ctl --session demo --pane 1 run 'printf "agent-%s\n" ready'
./haxterminal ctl --session demo --pane 1 wait agent-ready
./haxterminal ctl --session demo --pane 1 screenshot demo.png
./haxterminal ctl --session demo --pane 1 close
```

**Any process running as your user can control an enabled session**, including reading output and running commands. Use a dedicated session for trusted agents. See the [agent guide](docs/agent.md) for MCP configuration, job management, PNG capture, the JSON socket protocol and safety considerations.

## Controls

On macOS the menu bar provides these shortcuts.

| Shortcut | Action |
| --- | --- |
| ⌘B | Open or focus Haxbrowser when bundled |
| ⌘T / ⌘W | Open a tab / close the active pane |
| ⌘D / ⇧⌘D | Split right / down |
| ⌘[ / ⌘] | Previous / next pane |
| ⇧⌘[ / ⇧⌘] | Previous / next tab |
| ⌘C / ⌘V | Copy selection / paste clipboard |
| ⌘+ / ⌘− / ⌘0 | Increase / decrease / reset font size |
| ⌘Q | Quit and close all panes |

The following shortcuts work on both platforms.
Hold **Ctrl+Shift** with the keys below.

| Key | Action |
| --- | --- |
| B | Open or focus Haxbrowser in a browser-enabled build |
| T | Open a shell tab |
| Left / Right | Previous / next tab |
| Enter | Split side by side |
| S | Split top and bottom |
| [ / ] | Previous / next pane |
| W | Close the active pane and hang up its PTY |
| C / V | Copy selection / paste clipboard |
| + / - / 0 | Increase / decrease / reset font size |
| Up / Down | Scroll one line |
| Page Up / Page Down | Scroll one page |
| Home / End | Oldest history / live output |

Click a pane to focus it, drag a divider to resize it, or drag a tab to reorder it. Drag over text to select, double-click for a word, or triple-click for a line. Middle-click or Shift+Insert pastes the primary selection. Hold Shift to select text when the application captures mouse events.

## Configuration

The first readable file wins. The search order is `$XDG_CONFIG_HOME/haxterminal/kitty.conf` followed by `$XDG_CONFIG_HOME/kitty/kitty.conf`. The default configuration directory is `~/.config`. Use `-c FILE` to select a file, `-c NONE` for built-in defaults, and repeated `-o name=value` options for overrides.

```conf
font_family monospace
font_size 13
foreground #e1e6ef
background #161b22
background_opacity 0.95
window_padding_width 8
cursor #8ec6ff
cursor_shape beam
selection_foreground #161b22
selection_background #bbd8ff
color4 #6aa8ff
scrollback_lines 10000
initial_window_width 100c
initial_window_height 30c
```

These settings and `color0` through `color15` are supported. Cursor shapes are `block`, `beam`, and `underline`. Initial sizes use cells with a `c` suffix. Padding uses a single value in logical pixels. Opacity depends on the display compositor. Unsupported file entries, including mappings and includes, are ignored.

## Compatibility

- GTK 3 hosts the window. On macOS the Quartz backend uses Cairo with Retina-scale glyphs, Metal image presentation and AppKit menus. On Linux OpenGL 3.3 batches glyphs from a Pango/Cairo texture atlas, with Cairo available automatically when GL initialization fails or explicitly with `--software`.
- Each pane has an independent PTY with `TERM=xterm-256color` and `COLORTERM=truecolor`. It supports UTF-8, indexed and true color, alternate screens, scrollback, mouse reporting, bracketed paste and focus reporting.
- The kitty keyboard protocol supports flag queries, setting flags and independent main and alternate screen stacks. Key translation depends on the GDK keyboard layout and input method.
- The kitty graphics protocol supports direct transfers, chunking, raw RGB/RGBA, zlib-compressed raw pixels, PNGs, queries, placement and deletion by ID or all images. Try `kitten icat --transfer-mode=stream picture.png` if that external client is installed. Each screen keeps up to 256 images within a 96 MiB decoded cache.
- Features outside this port include the upstream kitty remote control protocol, bundled kittens, shell integration, full layout and config support, cross-cell font ligatures, image animation, multiple placements per image, Unicode image placeholders and Kitty file or shared-memory transfers by name. The private Haxchafa channel uses inherited descriptors. Images overlay cells and can move out of alignment when text reflows. The application does not advertise the full `xterm-kitty` terminfo entry.

## Verification

`make test` runs the headless C tests. `make test-agent` uses Python 3's standard library to exercise real PTYs, the control socket, CLI, screenshots and MCP without a display.

`make test-gui` on macOS verifies the bundle signature and briefly opens a test window in a logged-in desktop session. It checks rendered pixels, keyboard input, splits, tabs, zoom and quit. Key events stay inside the test process.

`make test-chafa` checks the rendered SVG in the Mac window. `make test-browser` exercises the embedded browser, both agent interfaces and a local test page. It requires the browser module, Python 3, `haxctl` and `haxmcp` on PATH.

`make test-inline` uses a three-pixel target in a Quartz pane to check CSS hover and clicks. A separate PTY test checks a local file, a loopback web app, keyboard input, paste, scroll, resize, snapshots and prompt restoration. It needs the same browser dependencies and `haxctl`.

`make WITH_BROWSER=1 test-typography` on Linux checks fractional letter spacing, kerning, resizing and zoom in an inline page. It uses the installed WebKitGTK and local font fallbacks.

`make test-metal` on macOS checks the Metal layer, live renderer switching, resizing and input with shared frames and the Kitty stream.

`make test-pwa` checks the app grid at several pane widths and verifies plain text output. It uses temporary app registrations and a loopback login form to verify app identity, deep links, scope validation, login and cookie persistence across launches. It needs FFmpeg with libvpx for background playback, suspend and resume tests. Linux also uses Pillow to check logo and fallback pixels.

`make test-sharing` checks both storage modes and lock conflicts with disposable profiles. It requires `haxbrowser` on PATH. On macOS it also runs the sibling project’s disposable Keychain tests.

On Linux, pass `WITH_BROWSER=1` for the web tests. The Docker suite also tests the Linux keyring, installed binaries, Wayland, pixel input and mpv. On Linux, `make test-gui` requires `xvfb` and `xdotool`. It starts a private X server, launches real shells, types commands and checks PTY dimensions, splits, tab creation, resizing and exit on both rendering paths. The test forces Mesa software GL to avoid requiring a physical GPU.

## Sources and licensing

The port is distributed under GPLv3. See [COPYING](COPYING).

- [kitty v0.32.2 key_encoding.c](https://github.com/kovidgoyal/kitty/blob/v0.32.2/kitty/key_encoding.c), copyright Kovid Goyal, is adapted in `src/key_encoding.c`. Changes include the input structure, GLib UTF-8 handling, bounded serialization and keypad digit handling. `src/key_codes.h` contains the functional key enumeration from [kitty's GLFW header](https://github.com/kovidgoyal/kitty/blob/v0.32.2/glfw/glfw3.h) with its license notice.
- [Neovim's libvterm fork](https://github.com/neovim/libvterm/tree/934bc2fbf21800ac3458a499df8820ca5fb45fd3) is included under its [MIT license](vendor/libvterm/LICENSE). Local changes add SGR pixel mouse coordinates, keyboard protocol leaders, cursor mode access, image cursor movement, erase and reset notifications, plus parser, UTF-8, repeat and resize bounds checks. Use the bundled sources when building.
- [Chafa 1.18.3](https://github.com/hpjansson/chafa/tree/1.18.3), copyright Hans Petter Jansson and contributors. The source fork in [vendor/chafa](vendor/chafa) patches the CLI and extends its Kitty canvas encoder. The release archive includes the upstream licenses and third-party notices.
