"""End-to-end tests using only the standard library and the built executable."""
import base64
import json
import os
from pathlib import Path
import select
import socket
import struct
import subprocess
import tempfile
import time

binary = str(Path("haxterminal").resolve())
os.environ.update(SHELL="/bin/sh", G_DEBUG="fatal-criticals", PS1="$ ")
for name in ("DISPLAY", "WAYLAND_DISPLAY", "ENV"):
    os.environ.pop(name, None)


def command(*args, pane=None, error=False, stdin=None):
    flags = ["--pane", str(pane)] if pane is not None else []
    result = subprocess.run([binary, "ctl", "--json", *flags, *args], input=stdin,
                            capture_output=True, text=True, timeout=8)
    assert result.returncode == int(error), (args, result)
    obj = json.loads(result.stdout)
    assert obj["ok"] != error, obj
    return obj


def connect(path):
    sock = socket.socket(socket.AF_UNIX)
    sock.settimeout(4)
    sock.connect(str(path))
    return sock


def check_session(tmp):
    address = tmp / "haxterminal" / "default.sock"
    server = subprocess.Popen([binary, "--headless", "-c", "NONE", "/bin/sh"])
    try:
        for _ in range(200):
            if address.exists():
                break
            assert server.poll() is None
            time.sleep(.01)
        assert address.stat().st_mode & 0o777 == 0o600
        assert address.parent.stat().st_mode & 0o777 == 0o700
        duplicate = subprocess.run([binary, "--headless"], timeout=3, capture_output=True)
        assert duplicate.returncode != 0
        assert command("list")["panes"][0]["pane"] == 1
        assert command("resize", "50", "12")["rows"] == 12
        command("run", "stty size")
        command("wait", "12 50")
        command("send", "printf 'a%s\\n' bc")
        command("key", "enter")
        command("wait", "abc")
        command("paste", "-", stdin="printf 'z%s\\n' Ω")
        command("key", "enter")
        command("wait", "zΩ")
        command("wait", "missing", "20", error=True)
        command("key", "bogus", error=True)
        command("click", "0", "0", error=True)
        command("resize", "-1", "10", error=True)
        command("status", pane=9999, error=True)
        command("run", "seq 1 60")
        command("wait", "59\n60")
        assert "\n15\n" in command("read", "100")["text"]
        assert command("scroll", "10")["offset"] == 10
        assert command("scroll", "-1000")["offset"] == 0

        with connect(address) as stalled, connect(address) as wait:
            stalled.sendall(b'{"op":')
            wait.sendall(b'{"op":"wait","text":"joined-result","pane":1}\n')
            tab = command("new-tab")["pane"]
            command("run", "echo joined-result")
            command("run", "printf 'joined-%s\\n' result", pane=1)
            assert json.loads(wait.makefile().readline())["pane"] == 1
        assert command("status")["pane"] == tab
        with connect(address) as invalid:
            invalid.sendall(b'{"op":"close","pane":"1"}\n')
            assert not json.loads(invalid.makefile().readline())["ok"]
        # Exercise PATH lookup and the PTY's replacement environment together.
        job = command("exec", "sh", "-c",
                      'test "$TERM_PROGRAM:$TERM" = haxterminal:xterm-256color || exit 1; '
                      'test "$KITTY_PID" = "$PPID" || exit 2; '
                      "printf '\\033[32mDone\\033[0m'; exit 7")["pane"]
        assert command("wait-exit", pane=job)["exit_code"] == 7
        assert command("read", pane=job)["text"].startswith("Done")
        command("key", "enter", pane=job, error=True)
        png = tmp / "screen.png"
        info = command("screenshot", str(png), pane=job)
        raw = png.read_bytes()
        assert raw[:8] == b"\x89PNG\r\n\x1a\n"
        assert struct.unpack(">II", raw[16:24]) == (info["width"], info["height"])
        assert command("status")["pane"] == tab
        command("close", pane=job)
        # Verify cell coordinates, press/release and Ctrl+C at the PTY byte level.
        mouse = command("exec", "/bin/sh", "-c",
                        "stty raw -echo; printf '\\033[?1000h\\033[?1006hREADY'; "
                        "dd bs=1 count=19 2>/dev/null | od -An -tx1")["pane"]
        command("wait", "READY", pane=mouse)
        command("click", "2", "1", pane=mouse)
        command("key", "ctrl+c", pane=mouse)
        assert command("wait-exit", pane=mouse)["exit_code"] == 0
        events = command("read", pane=mouse)["text"].split("READY")[1]
        assert bytes.fromhex(events) == b"\x1b[<0;3;2M\x1b[<0;3;2m\x03"
        command("close", pane=mouse)
        command("focus", pane=1)
        assert command("status")["pane"] == 1
        command("close", pane=tab)
        command("close")
        server.wait(timeout=5)
        assert not address.exists()
    finally:
        if server.poll() is None:
            server.terminate()
            server.wait(timeout=5)


def check_mcp(tmp):
    def rpc(method, params):
        return {"jsonrpc": "2.0", "method": method, "params": params}

    requests = [
        rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}}),
        rpc("notifications/initialized", {}),
        rpc("tools/list", {}),
        rpc("tools/call", {"name": "terminal_run", "arguments": {"command": "echo hello"}}),
        rpc("tools/call", {"name": "terminal_wait", "arguments": {"text": "hello"}}),
        rpc("tools/call", {"name": "terminal_screenshot", "arguments": {"pane": 1}}),
        rpc("tools/call", {"name": "terminal_close", "arguments": {"pane": -1}}),
    ]
    for i, req in enumerate(requests):
        if i != 1:
            req["id"] = i
    lines = "".join(json.dumps(r)+"\n" for r in requests)
    data = subprocess.run([binary, "mcp", "--spawn"], input=lines, capture_output=True,
                          text=True, timeout=10, check=True)
    replies = {r["id"]: r["result"] for r in map(json.loads, data.stdout.splitlines())}
    assert set(replies) == {0, 2, 3, 4, 5, 6}
    assert "tools" in replies[0]["capabilities"]
    assert "terminal_exec" in {t["name"] for t in replies[2]["tools"]}
    assert not replies[3]["isError"] and not replies[4]["isError"]
    image = replies[5]["content"][0]
    assert image["type"] == "image" and image["mimeType"] == "image/png"
    assert base64.b64decode(image["data"]).startswith(b"\x89PNG")
    assert replies[6]["isError"]
    assert not list((tmp / "haxterminal").glob("*.sock"))

    # Losing the bridge without a graceful stdin EOF must end its session too.
    with subprocess.Popen([binary, "mcp", "--spawn"], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, text=True) as bridge:
        try:
            bridge.stdin.write(json.dumps(requests[0])+"\n")
            bridge.stdin.flush()
            assert select.select([bridge.stdout], [], [], 8)[0]
            assert "result" in json.loads(bridge.stdout.readline())
            address, = (tmp / "haxterminal").glob("*.sock")
        finally:
            bridge.kill()
    for _ in range(300):
        if not address.exists():
            break
        time.sleep(.01)
    assert not address.exists()


with tempfile.TemporaryDirectory(dir=None if "TERMUX_VERSION" in os.environ else "/tmp") as root:
    os.environ["XDG_RUNTIME_DIR"] = root
    check_session(Path(root))
    check_mcp(Path(root))
print("Headless PTY, control socket, CLI, PNG and MCP tests passed")
