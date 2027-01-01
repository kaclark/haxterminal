#!/bin/sh
# Use a private display so synthetic input never reaches a desktop session.
set -eu
tmp=$(mktemp -d)
cleanup() {
    if [ -n "${pid:-}" ]; then kill "$pid" 2>/dev/null || true; fi
    if [ -n "${server:-}" ]; then kill "$server" 2>/dev/null || true; fi
    rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
for tool in Xvfb xdotool; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 1; }
done
Xvfb -displayfd 1 -screen 0 1200x820x24 -nolisten tcp >"$tmp/display" 2>"$tmp/log" &
server=$!
await() {
    for i in $(seq 1 100); do
        if "$@"; then return 0; fi
        sleep .05
    done
    echo "Timed out waiting for $*" >&2
    cat "$tmp/log" >&2
    exit 1
}
await test -s "$tmp/display"
export DISPLAY=":$(cat "$tmp/display")" GDK_BACKEND=x11 SHELL=/bin/sh
export LIBGL_ALWAYS_SOFTWARE=1 NO_AT_BRIDGE=1 G_DEBUG=fatal-criticals
unset WAYLAND_DISPLAY ENV
export XDG_RUNTIME_DIR="$tmp"
control() {
    ./haxterminal ctl --session gui "$@"
}
send() {
    xdotool type --delay 4 "$1"
    xdotool key Return
}
for mode in --software ""; do
    rm -f "$tmp"/size "$tmp"/split "$tmp"/tab "$tmp"/resized
    ./haxterminal $mode --session gui -c NONE -d "$tmp" -T TerminalTest /bin/sh &
    pid=$!
    window=$(timeout 10 xdotool search --sync --onlyvisible --name '^TerminalTest$' | head -1)
    test -n "$window"
    test "$(xdotool search --onlyvisible --class '^Haxtools$')" = "$window"
    ./haxterminal $mode -c NONE -T RegularTest /bin/cat &
    regular=$!
    normal=$(timeout 10 xdotool search --sync --onlyvisible --class '^Haxterminal$' | head -1)
    test -n "$normal" && test "$normal" != "$window"
    test "$(xdotool getwindowname "$normal")" = RegularTest
    xdotool windowfocus "$normal" key ctrl+shift+w
    wait "$regular"
    xdotool windowfocus "$window"
    send 'stty size >size'
    await test -s "$tmp/size"
    test "$(cat "$tmp/size")" = "24 80"
    xdotool key ctrl+shift+Return
    sleep .3
    send 'stty size >split'
    await test -s "$tmp/split"
    test "$(cut -d' ' -f2 "$tmp/split")" -lt 80
    xdotool key ctrl+shift+t
    sleep .3
    send 'echo tab >tab'
    await test -s "$tmp/tab"
    xdotool key ctrl+shift+w
    sleep .2
    xdotool key ctrl+shift+w
    sleep .2
    xdotool windowsize "$window" 340 240
    sleep .2
    send 'stty size >resized'
    await test -s "$tmp/resized"
    test "$(cut -d' ' -f2 "$tmp/resized")" -lt 80
    control --pane 1 run "printf 'first-%s\\n' pane" >/dev/null
    control --pane 1 wait 'first-pane' >/dev/null
    control split down >/dev/null
    control status | grep -q '"pane":4'
    control --pane 4 run "echo ready" >/dev/null
    control --pane 4 wait ready >/dev/null
    control --json screenshot-tab "$tmp/tab.png" | grep -q '"regions":\[{"pane":1,.*{"pane":4,'
    test -s "$tmp/tab.png"
    control new-tab >/dev/null
    control status | grep -q '"pane":5'
    control --pane 4 run "printf 'hidden-%s\\n' pane" >/dev/null
    control --pane 4 wait 'hidden-pane' >/dev/null
    control --pane 4 screenshot "$tmp/hidden.png" >/dev/null
    test -s "$tmp/hidden.png"
    control status | grep -q '"pane":5'
    control --pane 4 close >/dev/null
    control --pane 5 close >/dev/null
    control status | grep -q '"pane":1'
    send 'exit 0'
    wait "$pid"
    pid=
    echo "GUI test passed ${mode:-default renderer}"
done
