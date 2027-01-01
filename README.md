# haxterminal

A partial C port of [kitty](https://github.com/kovidgoyal/kitty) for Linux. It adapts kitty 0.32.2's keyboard encoder and implements the window, tab, split, configuration, rendering and process management code in C. It uses a bundled copy of libvterm for VT emulation. The executable runs independently of kitty, Python and Go.

## Build and run

On Ubuntu or Debian, install the build dependencies with

```sh
sudo apt install build-essential pkg-config libgtk-3-dev libepoxy-dev libpng-dev zlib1g-dev libjson-glib-dev
make -j
./haxterminal
```

The default command is your shell. You can pass an executable and its arguments directly. Use `--hold` to keep the first pane open after it exits.

```sh
./haxterminal -d /tmp /bin/bash
./haxterminal -c NONE -o font_size=14 --hold sh -c 'printf "\033[1;34mHello\033[0m\n"'
./haxterminal --software -T Editor -e vim
./haxterminal --help
```

For a per-user installation, run `make install PREFIX="$HOME/.local"`. The binary is installed as `haxterminal`. Existing kitty files are left in place.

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

Hold **Ctrl+Shift** with the keys below.

| Key | Action |
| --- | --- |
| T | Open a tab |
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

- GTK 3 hosts the window. OpenGL 3.3 batches glyphs from a Pango/Cairo texture atlas. Cairo is also available automatically when GL initialization fails or explicitly with `--software`.
- Each pane has an independent PTY with `TERM=xterm-256color` and `COLORTERM=truecolor`. It supports UTF-8, indexed and true color, alternate screens, scrollback, mouse reporting, bracketed paste and focus reporting.
- The kitty keyboard protocol supports flag queries, setting flags and independent main and alternate screen stacks. Key translation depends on the GDK keyboard layout and input method.
- The kitty graphics protocol supports direct transfers, chunking, raw RGB/RGBA, zlib-compressed raw pixels, PNGs, queries, placement and deletion by ID or all images. Try `kitten icat --transfer-mode=stream picture.png` if that external client is installed. Each screen keeps up to 256 images within a 96 MiB decoded cache.
- Features outside this port include the upstream kitty remote control protocol, bundled kittens, shell integration, full layout and config support, cross-cell font ligatures, image animation, multiple placements per image, Unicode image placeholders and file or shared-memory image transfers. Images overlay cells and can move out of alignment when text reflows. The application does not advertise the full `xterm-kitty` terminfo entry.

## Verification

`make test` runs the headless C tests. `make test-agent` uses Python 3's standard library to exercise real PTYs, the control socket, CLI, screenshots and MCP without a display. `make test-gui` additionally requires `xvfb` and `xdotool`. It starts a private X server, launches real shells, types commands and checks PTY dimensions, splits, tab creation, resizing and exit on both rendering paths. The test forces Mesa software GL to avoid requiring a physical GPU.

## Sources and licensing

The port is distributed under GPLv3. See [COPYING](COPYING).

- [kitty v0.32.2 key_encoding.c](https://github.com/kovidgoyal/kitty/blob/v0.32.2/kitty/key_encoding.c), copyright Kovid Goyal, is adapted in `src/key_encoding.c`. Changes include the input structure, GLib UTF-8 handling, bounded serialization and keypad digit handling. `src/key_codes.h` contains the functional key enumeration from [kitty's GLFW header](https://github.com/kovidgoyal/kitty/blob/v0.32.2/glfw/glfw3.h) with its license notice.
- [Neovim's libvterm fork](https://github.com/neovim/libvterm/tree/934bc2fbf21800ac3458a499df8820ca5fb45fd3) is included under its [MIT license](vendor/libvterm/LICENSE). Local changes add keyboard protocol leaders, cursor mode access, image cursor movement, erase and reset notifications, plus parser, UTF-8, repeat and resize bounds checks. Use the bundled sources when building.
