"""Launch a registered loopback PWA in a real PTY. All browser data is disposable."""
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time


class Site(BaseHTTPRequestHandler):
    def do_GET(self):
        signed_in = "test_session=demo" in self.headers.get("Cookie", "")
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        if signed_in:
            self.wfile.write(b"<h1>Welcome back</h1>")
        else:
            self.wfile.write(b"""<form method=post><input name=user autofocus>
                <input name=pass type=password><button>Sign in</button></form>""")

    def do_POST(self):
        if self.rfile.read(int(self.headers["Content-Length"])) != b"user=demo&pass=example":
            self.send_error(400)
            return
        self.send_response(303)
        self.send_header("Location", "/reader/home")
        self.send_header("Set-Cookie", "test_session=demo; Path=/; Max-Age=3600; HttpOnly; SameSite=Lax")
        self.end_headers()


def ctl(*args):
    return json.loads(subprocess.check_output([term, "ctl", "--json", *args], timeout=12))


def web(method, **kw):
    return json.loads(subprocess.check_output(["haxctl", "--profile", "pwatest", method,
                                               json.dumps(kw)], timeout=20))


def check_viewport():
    for _ in range(60):
        state = ctl("status")
        bottom = state["rows"] - 1
        tab = web("tabs")["tabs"][0]
        actual = tab["width"], tab["height"], state["cursor_row"]
        desired = state["cols"] * state["cell_width"], bottom * state["cell_height"], bottom
        if actual == desired:
            return
        time.sleep(.04)
    raise AssertionError((actual, desired))


def launch(path=""):
    ctl("run", "haxchafa --app reader --agent pwatest " + path)
    for _ in range(200):
        if (tmp/"run/haxbrowser/pwatest.sock").exists():
            break
        time.sleep(.04)
    ctl("wait", "PWA reader", "10000")
    web("wait", text="Welcome back" if not path else "Sign in")
    tab = web("tabs")["tabs"][0]
    assert tab["in_scope"] and tab["keyword"] == "reader" and tab["app_id"] == appid
    assert tab["url"] == origin + (path or "/reader/")
    check_viewport()


def leave():
    ctl("key", "escape")
    for _ in range(100):
        if not ctl("status")["mouse"] and not (tmp/"run/haxbrowser/pwatest.sock").exists():
            return
        time.sleep(.04)
    raise AssertionError("Did not return to shell")


term = Path(sys.argv[1]).resolve()
chafa = term.with_name("haxchafa") if sys.platform == "darwin" else "haxchafa"
with tempfile.TemporaryDirectory(dir="/tmp") as root, ThreadingHTTPServer(("127.0.0.1", 0), Site) as http:
    tmp = Path(root)
    os.environ.update(XDG_CONFIG_HOME=root, XDG_CACHE_HOME=root+"/cache", XDG_DATA_HOME=root,
                      XDG_RUNTIME_DIR=root+"/run", SHELL="/bin/sh", PS1="$ ")
    os.environ.pop("HAXCHAFA_PROFILE", None)
    threading.Thread(target=http.serve_forever, daemon=True).start()
    origin = f"http://127.0.0.1:{http.server_port}"
    start = origin + "/reader/"
    profile = "quartz" if sys.platform == "darwin" else "default"
    appid = hashlib.sha256((profile+"\n"+start).encode()).hexdigest()
    record = tmp/"haxbrowser"/profile/"webapps"/(appid+".json")
    record.parent.mkdir(parents=True)
    metadata = json.dumps(dict(app_id=appid, name="Reader", keyword="reader", start_url=start,
                               scope=start, manifest_id=start))
    record.write_text(metadata)
    assert "reader" in subprocess.check_output([chafa, "--apps"], text=True)
    for target in ("/other", "https://example.org/reader/", "//example.org/reader/"):
        run = subprocess.run([chafa, "--app", "reader", target], capture_output=True, text=True)
        assert run.returncode == 2 and "outside" in run.stderr, run
    server = subprocess.Popen([term, "--headless", "-c", "NONE", "-d", root, "/bin/sh"])
    try:
        for _ in range(200):
            if (tmp/"run/haxterminal/default.sock").exists():
                break
            time.sleep(.02)
        launch("/reader/login")
        ctl("send", "demo")
        # Rapid changes should preserve the running page, form and focus.
        for cols, rows in [(100, 34), (36, 9), (18, 3), (150, 50)] * 5:
            ctl("resize", str(cols), str(rows))
        check_viewport()
        ctl("key", "tab")
        ctl("paste", "example")
        ctl("key", "enter")
        web("wait", text="Welcome back")
        leave()
        launch()
        for cols, rows in [(80, 48), (80, 16), (24, 8), (20, 2), (120, 35)]:
            ctl("resize", str(cols), str(rows))
            check_viewport()
            if cols == 24:
                ctl("wait", "Esc|<|>|R", "3000")
        web("wait", text="Welcome back")
        leave()
        assert record.read_text() == metadata
        assert list((tmp/"haxbrowser"/profile).iterdir()) == [record.parent]
        assert not (tmp/"haxbrowser/pwatest").exists(), "Agent settings must stay temporary"
    finally:
        server.terminate()
        server.wait(timeout=8)
print("PWA registration, scope, live resizing, login, persistent cookie and shell return passed")
