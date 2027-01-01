"""Verify both stored-session paths via a loopback site, without reading browser data."""
import fcntl
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import pty
import queue
import select
import struct
import subprocess
import sys
import tempfile
import termios
import threading
import time

term = Path(sys.argv[1]).resolve()
chafa = term.with_name("haxchafa") if sys.platform == "darwin" else "haxchafa"
events = queue.Queue()


class Site(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        if self.path.startswith("/login-"):
            self.send_header("Set-Cookie", f"fixture={self.path[7:]}; Path=/; Max-Age=900; HttpOnly")
        self.end_headers()
        self.wfile.write(b"<title>Session test</title><p>Session test</p>")
        if self.path != "/favicon.ico":
            events.put((self.path, self.headers.get("Cookie", "")))

    def log_message(self, *args):
        pass


def drain(fd):
    try:
        while os.read(fd, 16384):
            pass
    except OSError:
        pass
    finally:
        os.close(fd)


def check(expected, *args, inline=False, busy=False):
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 80, 720, 432))
    proc = subprocess.Popen(args, stdin=slave, stdout=slave, stderr=subprocess.PIPE if busy else slave)
    os.close(slave)
    try:
        if busy:
            assert proc.wait(timeout=8) != 0
            error = proc.stderr.read()
            assert b"Cannot open shared profile" in error, error[:300]
            return
        if inline:
            data = b""
            deadline = time.monotonic() + 10
            while b"\033[6n" not in data:
                assert time.monotonic() < deadline and proc.poll() is None
                if select.select([master], [], [], .1)[0]:
                    data += os.read(master, 4096)
            threading.Thread(target=drain, args=(os.dup(master),), daemon=True).start()
            os.write(master, b"\033[1;1R")
        path, cookie = events.get(timeout=10)
        assert (path, cookie) == expected, (path, cookie)
        time.sleep(.55)
        if inline:
            os.write(master, b"\003" if args[0] == term else b"\033")
            assert proc.wait(timeout=6) == 0
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        os.close(master)


with tempfile.TemporaryDirectory(dir=None if sys.platform == "android" else "/tmp") as root, ThreadingHTTPServer(("127.0.0.1", 0), Site) as http:
    tmp = Path(root)
    os.environ.update(XDG_DATA_HOME=root+"/data", XDG_CACHE_HOME=root+"/cache",
                      XDG_CONFIG_HOME=root+"/config", XDG_RUNTIME_DIR=root+"/run")
    os.environ.pop("HAXTERMINAL_AGENT", None)
    os.environ.pop("HAXCHAFA_PROFILE", None)
    # WebKit helpers can finish writing shaders after their host has exited.
    os.environ["MESA_SHADER_CACHE_DISABLE"] = "true"
    profile = "work"
    data = tmp/"data/haxbrowser"/profile
    config = tmp/"config/haxbrowser"/profile
    config.mkdir(parents=True)
    (config/"settings.json").write_text('{"content.passwords":"false"}')
    start = f"http://127.0.0.1:{http.server_port}/"
    appid = hashlib.sha256((profile+"\n"+start).encode()).hexdigest()
    record = data/"webapps"/(appid+".json")
    record.parent.mkdir(parents=True)
    record.write_text(json.dumps(dict(app_id=appid, name="Reader", keyword="reader", start_url=start,
                                      scope=start, manifest_id=start)))
    threading.Thread(target=http.serve_forever, daemon=True).start()
    preference = tmp/"config/haxterminal/app-profile"
    preference.parent.mkdir(parents=True)
    preference.write_text(profile+"\n")
    assert b"reader" in subprocess.check_output([chafa, "--apps"])
    other = {**os.environ, "HAXCHAFA_PROFILE": "other"}
    assert b"reader" not in subprocess.check_output([chafa, "--apps"], env=other)
    assert b"reader" in subprocess.check_output([chafa, "--apps", "--profile", profile], env=other)
    cmd = (chafa, "--app", "reader")
    for args in [("--shared", "--agent", "bad"), ("--shared", "--print")]:
        assert subprocess.run([*cmd, *args], capture_output=True).returncode == 2
    assert subprocess.run([*cmd, "--shared"], env={**os.environ, "HAXTERMINAL_AGENT": "1"},
                          capture_output=True).returncode == 2
    assert subprocess.run([term, "--browser-profile", profile, "--session", "bad"],
                          capture_output=True).returncode == 2
    with (data/"lock").open("w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        check(None, *cmd, "--shared", inline=True, busy=True)
    check(("/login-pwa", ""), *cmd, "/login-pwa", inline=True)
    check(("/", "fixture=pwa"), *cmd, "--desktop")
    check(("/login-shared", ""), *cmd, "--shared", "/login-shared", inline=True)
    check(("/", "fixture=shared"), "haxbrowser", "--profile", profile, "--paused", "--app", "reader")
    check(("/", "fixture=shared"), *cmd, "--shared", inline=True)
    check(("/", "fixture=pwa"), *cmd, inline=True)
    # A named browser tab selects the shell's catalog even with another default.
    # Launch the inline app alongside the embedded browser using its own store.
    preference.write_text("other\n")
    check(("/embedded", "fixture=pwa"), term, "--browser-profile", profile, "--", *cmd, "/embedded")
print("App profile selection, paired desktop, shared profile lock and agent guards passed")
