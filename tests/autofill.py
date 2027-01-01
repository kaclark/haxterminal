"""Save a disposable login in Haxbrowser and submit it via both inline modes."""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import pty
import select
import struct
import subprocess as sp
import sys
import tempfile
import termios
import threading
import time
from http.server import ThreadingHTTPServer

if len(sys.argv) == 1:
    with tempfile.TemporaryDirectory() as root:
        env = dict(os.environ, HOME=root, GDK_BACKEND="x11", GIO_USE_VFS="local")
        for key in ["DATA_HOME", "CACHE_HOME", "CONFIG_HOME", "RUNTIME_DIR"]:
            env["XDG_"+key] = root+"/"+key
            os.mkdir(root+"/"+key, 0o700)
        for key in ["GNOME_KEYRING_CONTROL", "SSH_AUTH_SOCK", "DBUS_SESSION_BUS_ADDRESS", "HAXTERMINAL_AGENT"]:
            env.pop(key, None)
        sys.exit(sp.call(["xvfb-run", "-a", "dbus-run-session", "--", sys.executable,
                          __file__, root], env=env))

assert Path.home() == Path(sys.argv[1]) and not Path.home().joinpath("DATA_HOME/keyrings").exists()
sys.path.insert(0, str(Path("../haxbrowser/tests").resolve()))
# Reuse the sibling browser's loopback form and disposable test credentials.
import passwords as fixture


def drain(fd):
    try:
        while os.read(fd, 16384):
            pass
    except OSError:
        pass
    finally:
        os.close(fd)


def submit(*options):
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 80, 720, 432))
    proc = sp.Popen(["haxchafa", "--app", "reader", "--profile", "test", *options],
                    stdin=slave, stdout=slave)
    os.close(slave)
    try:
        data = b""
        while b"\033[6n" not in data:
            assert select.select([master], [], [], 8)[0] and proc.poll() is None
            data += os.read(master, 16384)
        threading.Thread(target=drain, args=(os.dup(master),), daemon=True).start()
        os.write(master, b"\033[1;1R")
        time.sleep(1)
        os.write(master, b"\t")
        time.sleep(.75)
        os.write(master, b"\r")
        for _ in range(60):
            if fixture.Login.submitted is not None:
                break
            time.sleep(.1)
        assert fixture.Login.submitted == {"user": [fixture.USER], "pass": [fixture.PASSWORD]}
        os.write(master, b"\033")
        assert proc.wait(timeout=8) == 0
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=5)
        os.close(master)


sp.run(["gnome-keyring-daemon", "--unlock", "--components=secrets"], input=b"disposable", check=True)
sp.run(["gnome-keyring-daemon", "--start", "--components=secrets"], check=True)
fixture.ui.log = sys.stderr
with ThreadingHTTPServer(("127.0.0.1", 0), fixture.Login) as http:
    threading.Thread(target=http.serve_forever, daemon=True).start()
    start = f"http://127.0.0.1:{http.server_port}/"
    fixture.open_page(start, "--paused")
    fixture.ui.keys("Tab")
    sp.run(["xdotool", "type", fixture.USER], check=True)
    fixture.ui.keys("Tab")
    sp.run(["xdotool", "type", fixture.PASSWORD], check=True)
    fixture.window("Filled")
    fixture.ui.keys("Return")
    fixture.approve()
    fixture.ui.stop()
    appid = hashlib.sha256(("test\n"+start).encode()).hexdigest()
    path = Path(os.environ["XDG_DATA_HOME"])/"haxbrowser/test/webapps"/(appid+".json")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(dict(app_id=appid, name="Reader", keyword="reader", start_url=start,
                                    scope=start, manifest_id=start)))
    for options in [(), ("--shared",)]:
        fixture.Login.submitted = None
        submit(*options)
        print("Saved Haxbrowser login submitted in", "shared profile" if options else "inline PWA")
