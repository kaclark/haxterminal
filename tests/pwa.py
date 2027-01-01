"""Launch a registered loopback PWA in a real PTY. All browser data is disposable."""
import base64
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
        if self.path == "/reader/video.webm":
            clip = (tmp/"video.webm").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "video/webm")
            self.send_header("Content-Length", str(len(clip)))
            self.end_headers()
            self.wfile.write(clip)
            return
        signed_in = "test_session=demo" in self.headers.get("Cookie", "")
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        if self.path == "/reader/embed":
            self.wfile.write(b"""<style>body{margin:0}button{width:150px;height:50px}</style>
              <button onclick="movie.play()">Embedded player</button>
              <video id="movie" muted playsinline src="video.webm"></video>
              <script>
                const movie=document.querySelector('video');
                for (const eventName of ['playing','pause']) movie.addEventListener(eventName,
                  () => parent.postMessage(movie.paused?'embed paused':'embed playing','*'));
              </script>""")
        elif self.path == "/reader/player":
            self.wfile.write(b"""<style>body{margin:0}button,input{width:150px;height:52px}</style>
              <button onclick="clip.play()">Play</button><input oninput="out.textContent=this.value">
              <iframe style="position:absolute;left:0;top:64px;border:0" src="%s"></iframe>
              <p id="out"></p><p id="embedded"></p><video id="clip" muted playsinline src="video.webm"></video>
              <script>
                addEventListener('message',e => document.querySelector('#embedded').textContent=e.data);
                const clip=document.querySelector('video');
                for (const name of ['timeupdate','play','pause']) clip.addEventListener(name,
                  () => document.title=(clip.paused?'paused':'playing')+' '+clip.currentTime);
              </script>""" % embed_url.encode())
        elif signed_in:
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


def test_grid():
    folder = tmp/"haxbrowser/grid/webapps"
    folder.mkdir(parents=True)
    for keyword, name in [("daily", "Amber News"), ("mix", "Music Box"), ("read", "My\nReader")]:
        url = f"{origin}/{keyword}/"
        key = hashlib.sha256(("grid\n"+url).encode()).hexdigest()
        (folder/(key+".json")).write_text(json.dumps(dict(app_id=key, keyword=keyword, name=name,
                                                          start_url=url, scope=url, manifest_id=url)))
        if keyword == "daily":
            # A one-pixel green PNG. The other icons are corrupt or missing.
            (folder/(key+".png")).write_bytes(base64.b64decode(
                "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGPQ2N0FAAJ8AW6e8jbiAAAAAElFTkSuQmCC"))
        if keyword == "mix":
            (folder/(key+".png")).write_bytes(b"broken")
    args = [chafa, "--apps", "--profile", "grid"]
    listing = subprocess.check_output(args, text=True)
    assert listing == subprocess.check_output([*args, "--plain"], text=True)
    assert listing.split() == ["daily", "Amber", "News", "mix", "Music", "Box", "read", "MyReader"]
    for cols, mode, rows in [(80, "", 1), (38, "", 2), (20, "", 3), (80, "--plain", 0)]:
        ctl("resize", str(cols), "30")
        before = ctl("status")["image_frames"]
        ctl("run", rf"printf '\033[2J\033[H'; haxchafa --apps --profile grid {mode} && printf 'grid-%s\n' ok")
        ctl("wait", "grid-ok", "6000")
        state = ctl("status")
        assert state["image_frames"] == before+rows and not state["mouse"]
        labels = ctl("read")["text"]
        assert all(word in labels for word in ("daily", "mix", "read"))
        for name in ("Amber News", "Music Box", "MyReader"):
            assert (name in labels) == (mode == "--plain")
    ctl("resize", "80", "24")
    print("PWA logo grid, width, text labels and plain output passed")


def test_tabs():
    def until(check):
        for _ in range(120):
            if check():
                return
            time.sleep(.05)
        raise AssertionError((check.__code__.co_firstlineno, ctl("list"), web("tabs")))

    def clock():
        title = web("tabs")["tabs"][0]["title"].split()
        return (title[0], float(title[1])) if len(title) == 2 else ("loading", 0)

    def check_hidden(label):
        until(lambda: not ctl("status")["mouse"])
        panes = ctl("list")["panes"]
        assert len(panes) == 2 and panes[0]["background"] == label, panes
        assert panes[1]["active"] and panes[0]["mouse"]
        return panes[0]["image_frames"]

    def resume():
        ctl("--pane", "1", "focus")
        until(lambda: ctl("status")["mouse"] and "background" not in ctl("status"))
        ctl("wait", "Esc Background", "4000")

    subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
                    "testsrc2=size=160x90:rate=10:duration=25", "-c:v", "libvpx",
                    str(tmp/"video.webm")], check=True)
    until(lambda: (tmp/"run/haxterminal/default.sock").exists())
    ctl("run", "haxchafa --app reader --agent pwatest /reader/player")
    ctl("wait", "PWA reader", "10000")
    web("wait", text="Play")
    check_viewport()
    ctl("click", str(210 // ctl("status")["cell_width"]), "1")
    ctl("send", "edit")
    web("wait", text="edit")
    ctl("send", ":test")
    web("wait", text="edit:test")
    ctl("click", "4", "1")
    until(lambda: clock()[1] > .3)
    ctl("click", "4", str(85 // ctl("status")["cell_height"]))
    web("wait", text="embed playing")
    ctl("click", "5", str(ctl("status")["cursor_row"]))
    frames = check_hidden("reader")
    start = clock()[1]
    until(lambda: clock()[1] > start+.5)
    assert ctl("--pane", "1", "status")["image_frames"] == frames
    ctl("run", "printf 'live-%s\\n' shell")
    ctl("wait", "live-shell", "2000")
    resume()
    ctl("send", ":suspend\r")
    check_hidden("[Suspended] reader")
    until(lambda: clock()[0] == "paused")
    web("wait", text="embed paused")
    paused = clock()
    time.sleep(.8)
    assert clock() == paused
    resume()
    until(lambda: clock()[1] > paused[1]+.3)
    web("wait", text="embed playing")
    web("wait", text="edit:test")
    ctl("send", ":bg\r")
    check_hidden("reader")
    ctl("wait", "live-shell", "2000")
    resume()
    ctl("key", "ctrl+c")
    until(lambda: not ctl("status")["mouse"] and not (tmp/"run/haxbrowser/pwatest.sock").exists())
    print("PWA background playback, suspend, shell reuse, command line and resume passed")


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
        test_grid()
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
    if sys.platform.startswith("linux") or sys.platform == "darwin":
        server = subprocess.Popen([term, "--agent", "-c", "NONE", "-d", root, "/bin/sh"])
        try:
            with ThreadingHTTPServer(("127.0.0.1", 0), Site) as child:
                embed_url = f"http://127.0.0.1:{child.server_port}/reader/embed"
                threading.Thread(target=child.serve_forever, daemon=True).start()
                try:
                    test_tabs()
                finally:
                    child.shutdown()
        finally:
            server.terminate()
            server.wait(timeout=8)
print("PWA registration, scope, live resizing, login, persistent cookie and shell return passed")
