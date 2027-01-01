# Fin on MacBook — Haxterminal Metal handoff

**Keep the Fin server on Linux.** Use the existing Fin app and endpoint throughout. Work in the MacBook client checkout. The goal is smoother inline gameplay and faster visible response to input. Leave the server, encoder, network settings and game settings unchanged.

## First task

Find where a ready frame loses time between WebKit painting it on the Mac and the display showing it. Start with a timing trace in the existing Metal renderer. Compare the same scene with Cairo using **View → Use Metal for Inline Images and Video**. The switch keeps the game session alive.

The [previous M2 measurements](macos-metal.md#apple-m2-measurements) point to uneven spacing between frames. For a local 60 fps clip on a 60 Hz Retina display, shared Metal drew 60.07 frames/s at 12.7% terminal CPU. Shared Cairo drew 60.02 at 20.9%. **The p95 gap between draws was 26.63 ms with Metal and 18.94 ms with Cairo.** Those results came from an instrumented build playing a clip. They give us a reason to investigate pacing, but tell us neither Fin's current performance nor when frames reached the display.

## Reproduce on the Mac

From the repository root in a logged-in desktop session, check the [Mac setup](../AGENTS.md#setup) and [Quartz WebKitGTK build](../vendor/webkitgtk/README.md). Use the sibling `../haxbrowser` checkout and FFmpeg with libx264 and libvpx. Keep Hax8, existing sessions and the installed app running. Use the development bundle for testing.

```sh
git status --short
git rev-parse --short HEAD
git -C ../haxbrowser rev-parse --short HEAD
unset HAXCHAFA_STREAM
make -j4 app
app="$PWD/build/apps.noindex/Haxterminal.app"
term="$app/Contents/MacOS/haxterminal"
export PATH="$app/Contents/MacOS:$PWD/../haxbrowser:$PATH"
command -v haxctl
if test -x "$app/Contents/MacOS/haxchafa" && test -f "$app/Contents/Frameworks/Haxbrowser.dylib"
then
    "$term" --metal &
else
    echo "Browser components missing. Check the Quartz WebKitGTK and Haxbrowser build."
fi
```

Confirm both browser components are present. In the new window, use a direct shell outside tmux so Haxchafa can use the pane's shared frame socket. Run the following with the Mac's existing app catalog. If needed, add `--profile NAME` to both commands to select the catalog containing Fin. Keep the app inline. The `--desktop` option bypasses the renderer under test.

```sh
haxchafa --apps --plain
haxchafa --app fin
```

Record Mac model, macOS version, refresh rate, power mode, backing scale, frame dimensions and source cadence. Warm up the game, then repeat the same 60-second movement sequence three times per renderer, alternating renderers. Keep the pane visible and its size fixed. Record time to first usable frame separately from gameplay. If Fin stays white, check whether the WebKit view paints nonwhite pixels before tracing Metal. A Linux checkout at `62d5b40` had a local, uncommitted fix in `browser/html.c` that reapplied the hidden host's GTK allocation in `tick()` before drawing. Check for pending layout if resizing alone restores the picture.

## Measure the client pipeline

Add opt-in, bounded timing samples with a common monotonic clock. Correlate the shared ticket with the terminal image serial on receipt. Keep frame data and session contents out of logs. Use Instruments Time Profiler and Metal System Trace alongside the counters.

| Stage | Where to look | Record |
| --- | --- | --- |
| Client capture | [browser/html.c](../browser/html.c) — `start_timer`, `tick`, `draw_frame` | Time between samples, GTK paint time, pixel comparison time, identical frames and busy slots. Quartz currently polls every 12 ms during shared playback. |
| Transport | [src/graphics.c](../src/graphics.c) — `shared_frame`, `unmap_frame` | Ticket arrival, serial assignment, time until last reader releases the slot. Check that `shared_frames` advances with `image_frames`. |
| Terminal draw | [src/render.c](../src/render.c) — `draw_images` | Receipt to draw delay, repeated draws of the same serial and Cairo fallback count. Metal handles the final eligible placement. Cairo still draws text, earlier placements and screenshots. |
| GPU submission | [src/metal.m](../src/metal.m) — `metal_present`, `texture` | Time in `nextDrawable`, direct texture successes, fallback reason, `waitUntilCompleted`, bytes uploaded, commit and command completion. |
| Display | Drawable presentation timestamps where available, or a compositor trace | Time from receipt to presentation and gaps between distinct presented frames. Keep GPU completion and presentation separate. |

The agent's `renderer` field identifies Metal or Cairo. A shared frame can still take the upload path. The `drawn_frames` counter tracks distinct terminal draws and cannot establish physical presentation timing. Report draw gaps separately if presentation timing is unavailable.

## Choose one patch from the trace

1. **Frames arrive regularly but presentation stalls.** If drawable acquisition blocks or several submissions compete for one refresh, test a display link that schedules one pending update on the main thread. Present the newest ready placement after processing PTY commands in order. Bound in-flight work and stop scheduling when hidden or idle. Skip a repeated serial only if geometry, crop, backing scale and visibility are unchanged. Force a fresh presentation on reveal, resize or renderer switch.
2. **The upload path blocks the UI.** Check unified memory, row alignment and buffer or texture creation failures first. The direct path uses `newBufferWithBytesNoCopy` over a validated shared mapping. If fallback uploads are frequent and `uploadReader` waits are costly, test two or three reusable textures. Recycle each after its last GPU reader completes. If all are busy, retain only the newest pending update and retry on completion.
3. **Direct frames arrive late.** Compare GTK painting and full-frame comparison costs against the refresh budget. At 2214 × 1476, each BGRA pass touches about 12.5 MiB. If capture dominates, test coalescing redundant client captures during motion while preserving first paint, idle throttling and the final frame after motion stops. If the source itself supplies fewer unique frames, report that limit separately.

Preserve [frame lifetime and validation](macos-metal.md#frame-lifetime). A direct texture needs its exact surface until GPU completion. Screenshots can extend that lifetime. Never return the ticket early or retain a raw pane pointer in an asynchronous callback. Keep the Kitty stream and Cairo fallbacks usable.

## Verify and report

In the build shell with the variables above, confirm `haxctl` is on the path and run the regression tests and local clip controls before and after the patch. Keep the test window visible. Leave `HAXCHAFA_STREAM` unset for shared runs, since even `0` forces the stream.

```sh
unset HAXCHAFA_STREAM
make test test-agent test-gui test-inline test-metal test-pwa test-sharing
python3 tests/frame_rate.py "$term" --metal
python3 tests/frame_rate.py "$term" --software
HAXCHAFA_STREAM=1 python3 tests/frame_rate.py "$term" --metal
HAXCHAFA_STREAM=1 python3 tests/frame_rate.py "$term" --software
```

The script counts draws during local 30 and 60 fps clips. Use the trace for percentiles. For each Fin run report p50, p95 and p99 gaps, long gaps per minute, distinct frames/s, receipt-to-presentation delay, direct versus uploaded frames, CPU per process and peak memory. On a matched 60 fps source and 60 Hz display, count gaps over 25 ms. Adjust the threshold to 1.5 times the expected frame interval for other cadences. For end-to-end input latency, film a repeatable button press and its visible response together if possible.

Keep the patch if repeated Fin runs show shorter p95 gaps and fewer long pauses without losing throughput, increasing input delay or giving up Metal's CPU savings. Check clipping, Retina resizing, screenshots, tab background and resume, shell drawer, input focus and closing a pane during playback. Confirm idle CPU settles and memory stays bounded. If the change regresses gameplay, switch the window to Cairo and keep the installed bundle untouched. Return the before/after traces, the patch and any unverified cases.
