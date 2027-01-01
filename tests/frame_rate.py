"""Measure inline video draw rate in a disposable visible Haxterminal. Requires FFmpeg."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
import threading
import time

term = Path(sys.argv[1]).resolve()
options = sys.argv[2:]
if options not in ([], ["--metal"], ["--software"]):
    sys.exit("Usage: frame_rate.py TERMINAL [--metal | --software]")
page = b"""<body style="margin:0;background:black">
<video style="width:100vw;height:100vh" playsinline muted onclick="this.play()" src="/clip.mp4"></video>
<script>
const video = document.querySelector("video");
setInterval(() => { document.title = String(video.currentTime) }, 200);
</script>"""


class Player(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path not in ("/", "/clip.mp4"):
            return self.send_error(404)
        video = self.path == "/clip.mp4"
        data = self.server.clip if video else page
        # WebKit may stall a progressive MP4 if its byte-range requests are ignored.
        request = self.headers.get("Range")
        first, last = 0, len(data)-1
        if request:
            match = re.fullmatch(r"bytes=(\d{1,12})-(\d{0,12})", request)
            if not match:
                return self.send_error(416)
            first = int(match[1])
            last = min(last, int(match[2] or last))
            if first > last:
                return self.send_error(416)
        self.send_response(206 if request else 200)
        self.send_header("Content-Type", "video/mp4" if video else "text/html")
        self.send_header("Content-Length", str(last-first+1))
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Cache-Control", "no-store")
        if request:
            self.send_header("Content-Range", f"bytes {first}-{last}/{len(data)}")
        self.end_headers()
        try:
            self.wfile.write(data[first:last+1])
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *args):
        pass


def ctl(*args):
    return json.loads(sp.check_output([term, "ctl", "--json", *args], timeout=12))


def media_time():
    reply = sp.check_output(["haxctl", "--profile", "fps", "snapshot"], timeout=10)
    return float(json.loads(reply)["title"])


def measure(rate):
    name = Path(root)/f"{rate}.mp4"
    sp.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
            f"testsrc2=s=960x540:r={rate}:duration=12", "-c:v", "libx264", "-preset", "veryfast",
            "-b:v", "2M", "-movflags", "+faststart", name], check=True)
    server.clip = name.read_bytes()
    ctl("run", f"haxchafa --html --agent fps http://127.0.0.1:{server.server_port}/")
    ctl("wait", "Agent on", "10000")
    sp.check_output(["haxctl", "--profile", "fps", "wait", '{"selector":"video"}'], timeout=12)
    time.sleep(.6)
    ctl("click", "12", "5")
    time.sleep(1.5)
    start_video = media_time()
    a = ctl("status")
    start = time.monotonic()
    time.sleep(4)
    b = ctl("status")
    elapsed = time.monotonic()-start
    advanced = media_time()-start_video
    if advanced < elapsed*.85:
        raise RuntimeError(f"Playback stalled. Media clock advanced {advanced:.2f}s in {elapsed:.2f}s")
    counts = {key: round((b[key]-a[key])/elapsed, 2)
              for key in ("image_frames", "shared_frames", "drawn_frames")}
    if "--metal" in options and not b["renderer"].startswith("Metal"):
        raise RuntimeError(f"Metal unavailable, active renderer is {b['renderer']}")
    print(f"{rate} fps source, {b['cols']*b['cell_width']} x {(b['rows']-1)*b['cell_height']}, "
          f"{b['renderer']}, frames per second {counts}", flush=True)
    ctl("key", "ctrl+c")
    for _ in range(100):
        if not ctl("status")["mouse"] and not (Path(root)/"haxbrowser/fps.sock").exists():
            return
        time.sleep(.05)
    raise RuntimeError("Inline player did not return to shell")


with tempfile.TemporaryDirectory(dir="/tmp") as root, ThreadingHTTPServer(("127.0.0.1", 0), Player) as server:
    if os.getenv("WAYLAND_DISPLAY"):
        os.environ["WAYLAND_DISPLAY"] = os.path.join(os.environ["XDG_RUNTIME_DIR"], os.environ["WAYLAND_DISPLAY"])
    os.environ.update(XDG_CONFIG_HOME=root, XDG_DATA_HOME=root, XDG_RUNTIME_DIR=root,
                      XDG_CACHE_HOME=root+"/cache", SHELL="/bin/sh", PS1="$ ")
    threading.Thread(target=server.serve_forever, daemon=True).start()
    proc = sp.Popen([term, *options, "--agent", "-c", "NONE", "-d", root, "-o", "font_size=15",
                     "-o", "initial_window_width=123c", "-o", "initial_window_height=43c", "/bin/sh"])
    try:
        for _ in range(200):
            if (Path(root)/"haxterminal/default.sock").exists():
                break
            time.sleep(.025)
        for rate in (30, 60):
            measure(rate)
    finally:
        proc.terminate()
        proc.wait(timeout=6)
        server.shutdown()
