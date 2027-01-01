#!/bin/sh
# Run in the Docker image after building both trees as the unprivileged user.
set -eu
export NO_AT_BRIDGE=1 LIBGL_ALWAYS_SOFTWARE=1 GDK_BACKEND=x11
make test test-agent test-gui
dbus-run-session -- xvfb-run -a make WITH_BROWSER=1 test-browser test-inline test-typography test-pwa test-sharing test-chafa
dbus-run-session -- xvfb-run -a sh linux/wayland.sh
(cd ../haxbrowser && python3 tests/passwords.py)

# Run outside the source tree to verify the installed module and demo paths.
src=$PWD
export PATH="$HOME/.local/bin:$src/../haxbrowser:$PATH"
python3 tests/autofill.py
cd /tmp
dbus-run-session -- xvfb-run -a python3 "$src/tests/inline.py" "$HOME/.local/bin/haxterminal"
dbus-run-session -- xvfb-run -a python3 "$src/tests/browser.py" "$HOME/.local/bin/haxterminal"
