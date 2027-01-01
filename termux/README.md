# Native Termux releases

Use a standard ARM64 Termux installation with the X11 repository, the source installer's build dependencies, LLVM and desktop-file-utils. Keep the version in the release notes and top-level README in sync.

Run `sh termux/package.sh 2027.01.01.1` to build from the pinned archives into temporary storage. An optional second argument selects an already tested staging prefix built with `HAX_PREFIX=/absolute/staging/path sh install.sh suite` using those same sources. Never use the live prefix as a staging directory.

Under `build/termux-2027.01.01.1`, verify the checksums, run `apt-get -s install ./*.deb`, extract each package with `dpkg-deb -x` into a shared temporary directory and check the desktop files and executables. Verify the linked Hax8 tab, SVG rendering and inline demo before publishing. Run `python3 tests/termux-video.py` with the extracted bin directory first on PATH and the extracted terminal binary as its argument. Commit and push source changes first.

Run `sh termux/tag.sh 2027.01.01.1` and inspect the tag diff before pushing the tag. The extra commit stores the three packages, source bundle and checksums only on the tag. GitHub Actions verifies the artifacts and publishes a separate release with the installer. The desktop release keeps its latest designation.
