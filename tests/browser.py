"""Exercise both agent interfaces against a local page in an isolated browser profile."""
import base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import threading
import time


class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        if self.path == "/catalog.webmanifest":
            self.send_header("Content-Type", "application/manifest+json")
            self.end_headers()
            self.wfile.write(b'{"id":"/catalog","name":"Test Notes","start_url":"/catalog","scope":"/"}')
            return
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        if self.path == "/catalog":
            self.wfile.write(b'<link rel="manifest" href="/catalog.webmanifest"><h1>Catalog test</h1>')
            return
        self.wfile.write(b"""<title>Canvas test</title><h1>Ready</h1><input>
          <button onclick="document.querySelector('h1').textContent=document.querySelector('input').value">Apply</button>
          <a href="/next">Next</a>""")


def ctl(*args):
    return json.loads(subprocess.check_output([binary, "ctl", "--session", "test", "--json", *args],
                                              text=True, timeout=10))


def web(method, **params):
    result = subprocess.run(["haxctl", "--profile", profile, method, json.dumps(params)],
                            text=True, stdout=subprocess.PIPE, timeout=22)
    assert result.returncode == 0, (method, result.stdout)
    return json.loads(result.stdout)


def check_catalog():
    assert profile == "ht-test"
    web("navigate", url=url+"catalog")
    web("wait", text="Catalog test")
    info = web("pwa_install")
    app_id = info["app_id"]
    assert web("pwa_install")["app_id"] == app_id
    bundle, = Path(root, "Apps").glob("*.app")
    metadata = plistlib.loads((bundle/"Contents/Info.plist").read_bytes())
    assert metadata["HaxProfile"] == "quartz" and metadata["HaxAppID"] == app_id
    record = Path(root, "haxbrowser", "quartz", "webapps", app_id+".json")
    assert record.is_file()
    assert not Path(root, "haxbrowser", profile, "webapps").exists()
    # Simulate an external catalog change while the embedded browser stays open.
    parked = record.rename(Path(root, "parked.json"))
    assert not web("pwa_list")["apps"]
    parked.rename(record)
    assert [app["app_id"] for app in web("pwa_list")["apps"]] == [app_id]
    listing = [Path(binary).with_name("haxchafa"), "--apps", "--plain"]
    assert "Test Notes" in subprocess.check_output(listing, text=True, timeout=10)
    assert "Test Notes" not in subprocess.check_output(listing+["--profile", profile], text=True, timeout=10)
    assert not web("pwa_uninstall", keyword=info["keyword"])["installed"]
    assert not bundle.exists() and not web("pwa_list")["apps"]
    assert "Test Notes" not in subprocess.check_output(listing, text=True, timeout=10)
    print("Embedded install, update, Quartz launcher, inline listing and removal passed")


binary = str(Path(sys.argv[1]).resolve())
with tempfile.TemporaryDirectory(dir="/tmp") as root, ThreadingHTTPServer(("127.0.0.1", 0), Page) as http:
    os.environ.update(XDG_DATA_HOME=root, XDG_RUNTIME_DIR=root, XDG_CONFIG_HOME=root,
                      XDG_CACHE_HOME=root+"/cache", HAX_APP_DIR=root+"/Apps", SHELL="/bin/sh")
    os.environ.pop("HAXCHAFA_PROFILE", None)
    threading.Thread(target=http.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{http.server_port}/"
    server = subprocess.Popen([binary, "--session", "test", "-c", "NONE", "/bin/sh"])
    try:
        for _ in range(300):
            if (Path(root)/"haxterminal/test.sock").exists():
                break
            assert server.poll() is None
            time.sleep(.02)
        profile = ctl("browser")["browser"]["profile"]
        web("wait", text="Haxbrowser")
        web("navigate", url=url)
        web("wait", selector="button")
        assert ctl("list")["browser"]["tabs"][0]["url"] == url
        assert web("snapshot")["total"] == 3
        web("fill", selector="input", text="Embedded")
        web("click", selector="button")
        web("wait", text="Embedded")
        assert base64.b64decode(web("screenshot")["png"]).startswith(b"\x89PNG")
        web("click", selector="a")
        web("wait", url=url+"next")
        web("back")
        web("wait", url=url)
        ctl("--pane", "1", "run", "printf 'shell-%s\\n' ready")
        ctl("--pane", "1", "wait", "shell-ready")
        assert ctl("list")["browser"]["active"]
        init = dict(jsonrpc="2.0", id=1, method="initialize", params=dict(protocolVersion="2025-11-25"))
        req = dict(jsonrpc="2.0", id=2, method="tools/call", params=dict(name="tabs", arguments={}))
        reply = subprocess.check_output(["haxmcp", "--profile", profile], text=True,
                                        input=json.dumps(init)+"\n"+json.dumps(req)+"\n", timeout=10)
        result = json.loads(reply.splitlines()[-1])["result"]
        assert json.loads(result["content"][0]["text"])["profile"] == profile
        if sys.platform == "darwin":
            check_catalog()
        web("handoff")
        state = ctl("list")["browser"]
        assert state["paused"] and "tabs" not in state
        assert ctl("--pane", "1", "focus")["active"]
    finally:
        server.terminate()
        server.wait(timeout=8)
    assert not list(Path(root).glob("*/*.sock"))
print("Browser controls, navigation, screenshot, MCP and handoff passed")
