"""Drive the inline browser through a real PTY. Inspect JS state independently."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time

binary = str(Path(sys.argv[1]).resolve())
html = Path(__file__).with_suffix(".html").read_text()


class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        self.wfile.write(html.encode())


def ctl(*args):
    return json.loads(subprocess.check_output([binary, "ctl", "--json", *map(str, args)], timeout=10))


def web(method, **kwargs):
    return json.loads(subprocess.check_output(["haxctl", "--profile", "inline", method,
                                              json.dumps(kwargs)], timeout=20))


def until(check):
    for _ in range(150):
        if check():
            return
        time.sleep(.04)
    raise AssertionError(ctl("read")["text"])


def screenshot():
    ctl("screenshot", tmp / "page.png")
    return (tmp / "page.png").read_bytes()


def run_page(target):
    ctl("run", f"haxchafa --html --rows 12 --agent inline {target}")
    ctl("wait", "Agent on", 12000)
    web("wait", text="Ready")
    state = ctl("status")
    assert not state["alternate"] and state["mouse"] and not state["cursor_visible"]
    return state


with tempfile.TemporaryDirectory(dir="/tmp") as root, ThreadingHTTPServer(("127.0.0.1", 0), Page) as http:
    tmp = Path(root)
    os.environ.update(XDG_CONFIG_HOME=root, XDG_CACHE_HOME=root+"/cache", XDG_DATA_HOME=root,
                      XDG_RUNTIME_DIR=root, SHELL="/bin/sh", PS1="$ ")
    threading.Thread(target=http.serve_forever, daemon=True).start()
    (tmp / "page.html").write_text(html)
    server = subprocess.Popen([binary, "--headless", "-c", "NONE", "-d", root, "/bin/sh"])
    try:
        until(lambda: (tmp/"haxterminal/default.sock").exists())
        state = run_page("page.html")
        top = state["cursor_row"] - 12
        y = top * state["cell_height"] + 21
        time.sleep(.3)
        before = screenshot()
        ctl("send", f"\033[<35;50;{y}M")
        web("wait", text="Hover")
        until(lambda: screenshot() != before)
        ctl("click", 5, top+1)
        web("wait", text="Clicked")
        ctl("click", 20, top+1)
        ctl("send", "hello")
        web("wait", text="hello")
        ctl("paste", " 世界")
        web("wait", text="hello 世界")
        ctl("send", f"\033[<65;160;{y}M")
        until(lambda: web("snapshot")["scrollY"] > 0)
        for rows in (27, 7, 35):
            ctl("resize", 99, rows)
            until(lambda: web("tabs")["tabs"][0]["height"] == min(12, rows-1)*state["cell_height"])
        assert web("tabs")["tabs"][0]["width"] == 99*state["cell_width"]
        ctl("key", "escape")
        until(lambda: not ctl("status")["mouse"])
        assert ctl("status")["cursor_visible"]
        ctl("run", "printf 'back-%s\\n' at-shell")
        ctl("wait", "back-at-shell")
        state = run_page(f"http://127.0.0.1:{http.server_port}/")
        assert web("tabs")["tabs"][0]["url"].startswith("http://127.0.0.1:")
        ctl("click", 3, state["cursor_row"])
        until(lambda: not ctl("status")["mouse"])
        ctl("run", """haxchafa --html --rows 8 --print page.html && printf 'print-%s\\n' ok""")
        ctl("wait", "print-ok", 12000)
        assert ctl("status")["cursor_visible"] and not ctl("status")["mouse"]
        ctl("run", "haxchafa --html --rows 8 --print --demo && printf 'demo-%s\\n' ok")
        ctl("wait", "demo-ok", 12000)
    finally:
        server.terminate()
        server.wait(timeout=8)
print("Inline HTML, HTTP, hover, click, keyboard, Unicode paste, scroll, resize and shell return passed")
