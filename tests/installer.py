"""Offline installer checks. Run with python3 tests/installer.py on Linux."""
import hashlib
import io
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile

INSTALL = Path(__file__).resolve().parents[1] / "install.sh"


def stub(name, content):
    path = tools / name
    path.write_text("#!/bin/sh\nset -eu\n" + content)
    path.chmod(0o755)


def check(*args, ok=True, **settings):
    env = dict(os.environ, HOME=str(home), PATH=f"{tools}:{os.environ['PATH']}",
               ASSETS=str(assets), TMPDIR=str(root), HOST_OS="Linux", TERMUX_VERSION="", PREFIX="/usr",
               HOST_ARCH="x86_64", HAX_PREFIX=str(prefix))
    env.update(settings)
    result = subprocess.run(["sh", INSTALL, *args], env=env, text=True, capture_output=True)
    assert (result.returncode == 0) == ok, result
    return result.stdout + result.stderr


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    home = root / "test home"
    prefix = home / ".local"
    tools = root / "stubs"
    assets = root / "releases"
    tools.mkdir()
    assets.mkdir()
    stub("uname", 'case "$1" in -s) echo "$HOST_OS";; -m) echo "$HOST_ARCH";; esac')
    stub("sysctl", 'echo "${NATIVE_ARM:-0}"')
    stub("curl", """
while [ "$1" != -o ]; do url=$1; shift; done
case "$url" in
  https://github.com/kaclark/haxterminal/releases/latest/download/*) ;;
  https://github.com/kaclark/haxterminal/releases/download/suite-test/*) ;;
  *) exit 1;;
esac
cp "$ASSETS/${url##*/}" "$2"
""")
    stub("ldd", 'echo "fixture"')
    archive = assets / "haxterminal-linux-x86_64-1.tar.gz"
    files = ["bin/haxterminal", "bin/haxchafa", "lib/haxterminal/Haxbrowser.so",
             "share/haxterminal/signal.html", "share/applications/haxterminal.desktop",
             "share/icons/hicolor/scalable/apps/haxterminal.svg"]
    with tarfile.open(archive, "w:gz") as tar:
        for path in files:
            info = tarfile.TarInfo("haxterminal/usr/local/" + path)
            data = b"Exec=haxterminal\n" if path.endswith(".desktop") else b"fixture"
            info.size = len(data)
            info.mode = 0o755
            tar.addfile(info, io.BytesIO(data))
    manifest = assets / "SHA256SUMS"
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    manifest.write_text(f"{digest}  {archive.name}\n")
    termux = dict(TERMUX_VERSION="0.118", PREFIX="/data/data/com.termux/files/usr", HOST_ARCH="aarch64")
    assert "Termux/aarch64" in check("--dry-run", "--with-deps", **termux)
    assert str(prefix) in check("--dry-run", "haxterminal", **termux)
    for app in ("suite", "hax8"):
        result = check("--dry-run", app, **termux)
        assert all(f"{repo} source" in result for repo in ("haxbrowser", "haxterminal", "scribe"))
    for app in ("haxbrowser", "haxterminal"):
        result = check("--dry-run", app, **termux)
        assert result.count(" source ") == 1 and f"{app} source" in result
    check("--dry-run", "suite", SCRIBE_SRC=str(root / "missing"), ok=False, **termux)
    check("--tag", "suite-test", ok=False, **termux)
    check(ok=False)  # Missing companion builds
    check("--dry-run", "haxterminal", HOST_ARCH="i686", ok=False)
    check("--dry-run", "haxterminal", HOST_OS="Darwin", ok=False)
    check("--tag", "../invalid", ok=False)
    assert not prefix.exists()
    assert "x86_64" in check("--dry-run", "haxterminal", HOST_ARCH="amd64")
    assert not prefix.exists()
    check("--tag", "suite-test", "haxterminal")
    assert all((prefix / path).is_file() for path in files)
    assert f'Exec="{prefix}/bin/haxterminal"' in (prefix / files[4]).read_text()
    exe = prefix / files[0]
    exe.write_text("original")
    manifest.write_text(2 * manifest.read_text())
    check("haxterminal", ok=False)
    manifest.write_text(f"{'0' * 64}  {archive.name}\n")
    assert "SHA-256 mismatch" in check("haxterminal", ok=False)
    assert exe.read_text() == "original"
    manifest.write_text(f"{digest}  {archive.name}\n")
    check("haxterminal")
    backup, = (prefix / "share/hax/backups.noindex").rglob("bin/haxterminal")
    assert backup.read_text() == "original" and exe.read_text() == "fixture"
    with manifest.open("a") as out:
        for target in ("linux-arm64", "macos-arm64", "macos-x86_64"):
            ext = "zip" if target.startswith("macos") else "tar.gz"
            for app in ("hax8", "haxbrowser", "haxterminal"):
                print(f"{digest}  {app}-{target}-1.{ext}", file=out)
    for cpu in ("aarch64", "arm64"):
        assert check("--dry-run", HOST_ARCH=cpu).count("-linux-arm64-") == 3
    assert check("--dry-run", HOST_OS="Darwin").count("-macos-x86_64-") == 3
    assert check("--dry-run", HOST_OS="Darwin", NATIVE_ARM="1").count("-macos-arm64-") == 3
    assert check("--dry-run", HOST_OS="Darwin", HOST_ARCH="arm64").count("-macos-arm64-") == 3
print("Installer checks passed for Termux, Linux, macOS selection, Rosetta, missing/duplicate assets, hashes and backup")
