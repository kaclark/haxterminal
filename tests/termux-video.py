"""Exercise real Android decoders and verify that frames reach Haxterminal."""
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time

binary = Path(sys.argv[1] if len(sys.argv) > 1 else "haxterminal").resolve()


def ctl(*args):
    return json.loads(sp.check_output([binary, "ctl", "--json", *args], timeout=10))


with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    os.environ.update(XDG_RUNTIME_DIR=work, XDG_CONFIG_HOME=work, XDG_CACHE_HOME=work)
    sp.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=24",
            "-t", "2", "-c:v", "libx264", "clip.mp4"], cwd=root, check=True)
    server = sp.Popen([binary, "--headless", "-c", "NONE", "-d", root, "sh"])
    try:
        for _ in range(200):
            if (root / "haxterminal/default.sock").exists():
                break
            time.sleep(.025)
        for mode in ("", "--software"):
            before = ctl("status")["image_frames"]
            name = "software" if mode else "hardware"
            ctl("run", f"haxvideo {mode} --no-config --no-audio --log-file={name}.log clip.mp4 "
                       f"&& printf '{name}-%s\\n' done")
            ctl("wait", name + "-done", "9000")
            log = (root / f"{name}.log").read_text()
            assert ("Using hardware decoding (mediacodec-copy)" in log) == (not mode), log[-1500:]
            count = ctl("status")["image_frames"] - before
            assert count > 1, count
            print(f"mpv {name} playback delivered {count} Kitty images")
    finally:
        server.terminate()
        server.wait(timeout=8)
    os.environ.update(GST_DEBUG="default:4", GST_DEBUG_FILE=str(root / "gst-%p.log"))
    sp.run([sys.executable, "tests/inline.py", binary, "--termux-video"], check=True, timeout=100)
    assert any("MediaCodec output" in path.read_text(errors="replace") for path in root.glob("gst-*.log"))
    print("WebKit decoded VP8 with MediaCodec and rendered the expected video pixels")
