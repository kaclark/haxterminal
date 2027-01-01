"""Linux pixel and input checks on a private X server, including software and GL."""
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time

from PIL import ImageGrab

binary = str(Path(sys.argv[1]).resolve())


def ctl(*args):
    return json.loads(sp.check_output([binary, "ctl", "--json", *args], timeout=12))


def x(*args):
    return sp.check_output(["xdotool", *map(str, args)], timeout=10, text=True).strip()


def wait(predicate):
    for _ in range(160):
        assert server.poll() is None
        if predicate():
            return
        time.sleep(.05)
    raise AssertionError("Timed out at " + str(predicate.__code__.co_firstlineno))


def exercise():
    wait(lambda: (root / "haxterminal/default.sock").exists())
    win = x("search", "--sync", "--onlyvisible", "--name", "^MediaTest$").splitlines()[0]
    x("windowfocus", win)
    x("windowmove", win, 0, 0)
    ctl("run", "haxchafa -f kitty assets/haxterminal.svg")
    wait(lambda: sum(n for n, (r, g, b) in ImageGrab.grab().getcolors(2000000)
                     if g > 180 and b > 130 and r < 165) > 500)
    ctl("run", "clear && haxchafa --html tests/inline.html")
    ctl("wait", "Esc Background", "10000")
    st = ctl("status")
    left = top = st["padding"]
    for width, height in [(538, 308), (934, 632)]:
        x("windowsize", "--sync", win, width, height)
        rows = (height - 2*top) // st["cell_height"]
        wait(lambda: ctl("status")["rows"] == rows)
        bottom = top + (rows - 1) * st["cell_height"]
        wait(lambda: ImageGrab.grab().getpixel((width-40, bottom-3)) == (51, 68, 85))
    target = (left + 303, top + 102)
    wait(lambda: ImageGrab.grab().getpixel(target) == (51, 68, 85))
    x("mousemove", "--window", win, 303+left, top+102)
    wait(lambda: ImageGrab.grab().getpixel(target) == (255, 0, 102))
    x("click", 1)
    wait(lambda: ImageGrab.grab().getpixel((left + 310, top + 110)) == (0, 255, 170))
    x("key", "Escape")
    wait(lambda: not ctl("status")["mouse"])
    assert ctl("list")["panes"][0]["background"] == "web"
    x("key", "ctrl+shift+Left")
    wait(lambda: ctl("status")["mouse"])
    wait(lambda: ImageGrab.grab().getpixel((left + 310, top + 110)) == (0, 255, 170))
    ctl("send", ":sus")
    ctl("wait", ":sus_", "2000")
    x("key", "Escape")
    wait(lambda: ":sus_" not in ctl("read")["text"])
    assert ctl("status")["mouse"]
    # The new tab strip moves the toolbar, so use the new viewport.
    state = ctl("status")
    bottom = top + state["cursor_row"] * state["cell_height"]
    x("mousemove", "--window", win, left + 19*st["cell_width"], bottom + 3)
    x("click", 1)
    wait(lambda: not ctl("status")["mouse"])
    assert ctl("list")["panes"][0]["background"] == "[Suspended] web"
    assert len(ctl("list")["panes"]) == 2
    x("mousemove", "--window", win, 55, height - 12)
    x("click", 1)
    wait(lambda: ctl("status")["mouse"])
    wait(lambda: ImageGrab.grab().getpixel((left + 310, top + 110)) == (0, 255, 170))
    ctl("send", ":q\r")
    wait(lambda: not ctl("status")["mouse"])
    x("key", "ctrl+shift+b")
    wait(lambda: ctl("list").get("browser", {}).get("active"))
    x("key", "F8")
    wait(lambda: ctl("list")["browser"]["paused"])
    x("key", "ctrl+shift+w")
    wait(lambda: "browser" not in ctl("list"))
    ctl("run", "clear && mpv --no-config --no-audio --vo=kitty --vo-kitty-use-shm=no "
        + str(root / "pattern.mp4") + """ && printf 'shell-%s\\n' resumed""")
    st = ctl("status")
    center = (st["cell_width"] * st["cols"] // 2, st["cell_height"] * st["rows"] // 2)
    def red_frame():
        r, g, b = ImageGrab.grab().getpixel(center)
        return r > 200 and g < 55 and b < 55

    wait(red_frame)
    x("key", "q")
    ctl("wait", "shell-resumed", "7000")
    assert ctl("status")["cursor_visible"]


if "--private-x11" not in sys.argv:
    sys.exit(sp.call(["xvfb-run", "-a", sys.executable, __file__, binary, "--private-x11"]))
os.environ.update(GDK_BACKEND="x11", LIBGL_ALWAYS_SOFTWARE="1", SHELL="/bin/sh", PS1="$ ")
for mode in (["--software"], []):
    with tempfile.TemporaryDirectory(dir="/tmp") as tmp:
        root = Path(tmp)
        os.environ.update(XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=tmp+"/config",
                          XDG_DATA_HOME=tmp+"/data", XDG_CACHE_HOME=tmp+"/cache")
        sp.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=red:size=320x180:rate=10",
                "-t", "12", "-c:v", "mpeg4", root / "pattern.mp4"], check=True)
        server = sp.Popen([binary, "--agent", *mode, "-c", "NONE", "-T", "MediaTest", "/bin/sh"])
        try:
            exercise()
        finally:
            server.terminate()
            server.wait(timeout=8)
        print("SVG, pixel hover and click, browser keys and mpv passed", mode or "default")
