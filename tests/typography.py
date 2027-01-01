"""Measure WebKit's letter advances and kerning through a real Haxchafa PTY."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

terminal = Path(sys.argv[1]).resolve()
page = """<!doctype html><meta charset=utf-8>
<style>
span { display: inline-block; white-space: nowrap; font: 20px "Times New Roman", serif }
#kern { font-kerning: normal }
#plain { font-kerning: none }
#letter { font: 20px Georgia, serif }
</style>
<span id=kern>AVATAR To Wa</span><br><span id=plain>AVATAR To Wa</span>
<br><span id=letter></span>
<script>
function measure() {
    const width = id => document.getElementById(id).getBoundingClientRect().width;
    const letter = document.getElementById('letter');
    const advances = [...'emigrated'].map(c => {
        letter.textContent = c;
        return width('letter');
    });
    document.title = JSON.stringify({
        viewport: window.innerWidth,
        devicePixelRatio: window.devicePixelRatio,
        advances,
        kerning: width('plain') - width('kern')
    });
}
window.addEventListener('resize', measure);
document.fonts.ready.then(measure);
</script>"""


def ctl(*args):
    return json.loads(subprocess.check_output([terminal, "ctl", "--json", *map(str, args)], timeout=15))


def web(method, **args):
    return json.loads(subprocess.check_output(["haxctl", "--profile", "typetest", method,
                                              json.dumps(args)], timeout=15))


def measure(cols, percent):
    ctl("resize", cols, 24)
    web("zoom", percent=percent)
    width = cols * ctl("status")["cell_width"] * 100 / percent
    for _ in range(100):
        tab = web("tabs")["tabs"][0]
        if tab["title"].startswith("{"):
            data = json.loads(tab["title"])
            if abs(data["viewport"] - width) < 2:
                return data
        time.sleep(.05)
    raise AssertionError("WebKit did not resize to the requested viewport")


with tempfile.TemporaryDirectory(dir=None if sys.platform == "android" else "/tmp") as root:
    tmp = Path(root)
    (tmp / "type.html").write_text(page)
    if os.getenv("WAYLAND_DISPLAY") and os.getenv("XDG_RUNTIME_DIR"):
        os.environ["WAYLAND_DISPLAY"] = os.path.join(os.environ["XDG_RUNTIME_DIR"], os.environ["WAYLAND_DISPLAY"])
    os.environ.update(XDG_CONFIG_HOME=root, XDG_CACHE_HOME=root+"/cache", XDG_DATA_HOME=root,
                      XDG_RUNTIME_DIR=root, SHELL="/bin/sh", PS1="$ ")
    server = subprocess.Popen([terminal, "--headless", "-c", "NONE", "-d", root, "/bin/sh"])
    try:
        for _ in range(200):
            if (tmp/"haxterminal/default.sock").exists():
                break
            time.sleep(.025)
        ctl("run", "haxchafa --html --agent typetest type.html")
        ctl("wait", "Agent on", "12000")
        web("wait", text="AVATAR")
        samples = [measure(cols, zoom) for cols, zoom in [(80, 100), (54, 100), (90, 125), (80, 100)]]
        ctl("key", "escape")
        for _ in range(100):
            if not ctl("status")["mouse"]:
                break
            time.sleep(.05)
        assert not ctl("status")["mouse"]
        for sample in samples:
            print(sample)
        assert samples[0]["advances"] == samples[1]["advances"] == samples[3]["advances"]
        assert all(s["kerning"] > .1 for s in samples), "No pair kerning"
        # A zoom transform alone can produce fractions, so check at 100%.
        assert sum(abs(x - round(x)) > .02 for x in samples[0]["advances"]) >= 4, "Rounded glyph advances"
    finally:
        server.terminate()
        server.wait(timeout=8)
