Native **ARM64 Termux** packages for Android with Termux:X11. The three desktop launchers appear in Xfce4 under System (Haxterminal), Internet (Haxbrowser) and Development (Hax8). Haxterminal includes Haxchafa, the linked browser module and the HTML demo.

### Install in Termux

Download the attached `install.sh`, then run

```sh
sh install.sh --with-deps --tag termux-2027.01.01
```

Alternatively, download the three .deb files and SHA256SUMS into a new directory. From that directory run

```sh
pkg install x11-repo
grep '[.]deb$' SHA256SUMS | sha256sum -c - && apt install ./hax*.deb
```

Use the standard Termux prefix. Start Termux:X11 before launching graphical apps. The packages do not install Android APKs or a desktop environment. Run `haxchafa --html --demo` from Haxterminal. The system `chafa` command stays separate.

Hax8 requires a signed-in Codex CLI. Open trusted projects only. Hax8 can edit files and run commands without further approval.

### Known limitations

The tested Termux WebKitGTK build rounds some glyph advances at 100% zoom. Embedded video buffering can fail when WebKit tries to write to `/var/tmp`. The source bundle contains the pinned project archives and Chafa sources.
