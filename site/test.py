"""Exercise the built image against a disposable release directory."""
from hashlib import sha256
from html import unescape
from pathlib import Path
import io
import json
import os
import subprocess as sp
import tarfile
import tempfile
import time
import urllib.error
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parent


def run(*args):
    return sp.check_output(args, cwd=ROOT, text=True).strip()


def check_termux(page):
    html = unescape(page.decode())
    instructions = (ROOT.parent / "termux/release.md").read_text()
    command = next(line for line in instructions.splitlines() if line.startswith("sh install.sh --with-deps --tag "))
    tag = command.split()[-1]
    version = tag.removeprefix("termux-")
    base = f"https://github.com/kaclark/haxterminal/releases/download/{tag}"
    panel = html.split('id="get-termux"', 1)[1].split('</div>', 1)[0]
    assert f"curl -fsSL https://gethax.piprocess.org/install.sh -o install.sh &&\n{command}" in panel
    assert f'href="{base}/SHA256SUMS"' in panel
    for app, prefix in (("hax8", ""), ("haxterminal", ""), ("haxbrowser", "0.3.0-")):
        product = html.split(f'id="get-{app}"', 1)[1].split('<div popover', 1)[0]
        assert f'href="{base}/{app}_{prefix}{version}_aarch64.deb"' in product
        assert 'popovertarget="get-termux"' in product


def check_films(page, origin):
    assert page.count(b'controls muted playsinline loop') == 3
    for name in ("launch", "hax8-demo", "haxterminal-demo", "haxbrowser-demo"):
        poster = f"/{name}.webp"
        assert f'poster="{poster}"'.encode() in page
        with urllib.request.urlopen(origin + poster, timeout=5) as response:
            assert response.read(12)[8:] == b"WEBP"
        for ext in ("mp4", "webm"):
            path = f"{name}.{ext}"
            assert f'src="/{path}" type="video/{ext}"'.encode() in page
            url = origin + "/" + path
            data = (ROOT / "public" / path).read_bytes()
            with urllib.request.urlopen(urllib.request.Request(url, method="HEAD"), timeout=5) as r:
                assert r.headers["Content-Type"] == f"video/{ext}"
                assert r.headers["Accept-Ranges"] == "bytes"
                assert int(r.headers["Content-Length"]) == len(data)
            for spec, start, stop in (("0-1", 0, 2), ("-64", len(data) - 64, len(data)),
                                      ("2048-", 2048, len(data))):
                req = urllib.request.Request(url, headers={"Range": f"bytes={spec}"})
                with urllib.request.urlopen(req, timeout=5) as r:
                    assert r.status == 206 and r.read() == data[start:stop]
                    assert r.headers["Content-Range"] == f"bytes {start}-{stop-1}/{len(data)}"
            req = urllib.request.Request(url, headers={"Range": f"bytes={len(data)}-"})
            try:
                urllib.request.urlopen(req, timeout=5)
            except urllib.error.HTTPError as e:
                assert e.code == 416 and e.headers["Content-Range"] == f"bytes */{len(data)}"
            else:
                raise AssertionError("Expected an unsatisfiable video range")


def check(directory, origin):
    def get(path):
        with urllib.request.urlopen(origin + path, timeout=5) as response:
            return response.read()

    for _ in range(50):
        try:
            page = get("/")
            break
        except (OSError, urllib.error.URLError):
            time.sleep(.1)
    else:
        raise RuntimeError("Could not connect to server")
    assert page.count(b"No build published") == 6
    check_termux(page)
    check_films(page, origin)
    assert get("/client.wasm").startswith(b"\x00asm")
    manifest = json.loads(get("/suite.webmanifest"))
    for item in manifest["shortcuts"]:
        assert f'id="{item["url"].split("#")[1]}"'.encode() in page
        assert get(item["icons"][0]["src"]).startswith(b"\x89PNG")
    for icon in manifest["icons"]:
        assert get(icon["src"]).startswith(b"\x89PNG")

    linux = directory / "example.tar.gz"
    with tarfile.open(linux, "w:gz") as tar:
        info = tarfile.TarInfo("README")
        info.size = 4
        tar.addfile(info, io.BytesIO(b"test"))
    mac = directory / "example.zip"
    with zipfile.ZipFile(mac, "w") as archive:
        archive.writestr("Example.app/Contents/Info.plist", "test")
    for app in ("hax8", "haxterminal", "haxbrowser"):
        for system, arch, package in (("linux", "x86_64", linux), ("macos", "arm64", mac)):
            args = [directory / "publish.sh", app, system, arch, "1.0", package]
            link = run(*args).split()[-1]
            assert link.encode() in get("/")
            assert get(link) == package.read_bytes()
            assert get(link + ".sha256").split()[0].decode() == sha256(package.read_bytes()).hexdigest()
            assert sp.run(args, capture_output=True).returncode != 0
    assert b"No build published" not in get("/")
    old = link
    args[-2] = "1.1"
    new = run(*args).split()[-1]
    assert new.encode() in get("/") and old.encode() not in get("/")
    assert get(old) == mac.read_bytes()
    for path in ("/server.c", "/downloads/hax8-linux-x86_64.current", "/releases/"):
        try:
            get(path)
        except urllib.error.HTTPError as e:
            assert e.code == 404
        else:
            raise AssertionError(path)
    print("Passed film and preview ranges, Termux guide, desktop catalog, icons, WASM, six uploads, checksums and version rollover")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        os.symlink(ROOT / "publish.sh", directory / "publish.sh")
        releases = directory / "releases"
        releases.mkdir(mode=0o755)
        releases.chmod(0o755)
        run("docker", "compose", "build", "--quiet")
        image = run("docker", "image", "inspect", "hax-suite-site", "--format", "{{.Id}}")
        cid = run("docker", "run", "-d", "--rm", "-p", "127.0.0.1::8080",
                  "-v", f"{releases}:/app/releases:ro", image)
        try:
            check(directory, "http://" + run("docker", "port", cid, "8080/tcp"))
        finally:
            run("docker", "stop", "-t", "2", cid)
