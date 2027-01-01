#!/bin/sh
# A nested compositor provides a keyboard and pointer even on a headless host.
set -eu
export XDG_RUNTIME_DIR=$(mktemp -d)
weston --backend=x11 --renderer=pixman --socket=wayland-test --idle-time=0 \
    --log="$XDG_RUNTIME_DIR/weston.log" &
pid=$!
cleanup() {
    kill "$pid" 2>/dev/null || true
    wait "$pid" || true
    rm -rf "$XDG_RUNTIME_DIR"
}
trap cleanup EXIT
for attempt in $(seq 1 100); do
    if test -S "$XDG_RUNTIME_DIR/wayland-test"; then break; fi
    sleep .05
done
test -S "$XDG_RUNTIME_DIR/wayland-test" || { cat "$XDG_RUNTIME_DIR/weston.log"; exit 1; }
# The tests give each browser profile its own runtime directory.
export WAYLAND_DISPLAY="$XDG_RUNTIME_DIR/wayland-test" GDK_BACKEND=wayland
unset DISPLAY
make WITH_BROWSER=1 test-browser test-inline test-typography test-pwa test-sharing
