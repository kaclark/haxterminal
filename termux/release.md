Native **ARM64 Termux** packages for Android with Termux:X11. The three desktop launchers appear in Xfce4 under System (Haxterminal), Internet (Haxbrowser) and Development (Hax8). Haxterminal includes Haxchafa, the linked browser module and the HTML demo.

### New in this update

Haxterminal now includes `haxvideo`, the mpv Binder plugin and a private GStreamer plugin. Use `haxterminal --software -e haxvideo movie.mp4` to play a file with Android MediaCodec decoding and Cairo display. Inside Haxterminal, use `haxvideo --html URL` to play inline web video. To disable MediaCodec, pass `--software` to `haxvideo`.

### Install or upgrade in Termux

Download the attached `install.sh`, then run

```sh
sh install.sh --with-deps --tag termux-2027.01.01.1
```

Alternatively, download the three .deb files and SHA256SUMS into a new directory. From that directory run

```sh
pkg install x11-repo
grep '[.]deb$' SHA256SUMS | sha256sum -c - && apt install ./hax*.deb
```

Use the standard Termux prefix. Start Termux:X11 before launching graphical apps. The packages do not install Android APKs or a desktop environment. Run `haxchafa --html --demo` from Haxterminal. The system `chafa` command stays separate.

Hax8 requires a signed-in Codex CLI. Open trusted projects only. Hax8 can edit files and run commands without further approval.

### Known limitations

The tested Termux WebKitGTK build rounds some glyph advances at 100% zoom. The llvmpipe renderer sometimes stalled on a Pixel 6a. Use Cairo as shown above. Hardware decoding depends on the device and codec. For web playback, `haxvideo` redirects WebKit’s video cache to Termux storage. The source bundle contains the pinned project archives and Chafa sources.
