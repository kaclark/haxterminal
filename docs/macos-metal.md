# MacBook handoff for inline video and Metal

## First experiment

Find out whether the Quartz WebKitGTK build supplies fresh video frames to GTK at playback speed. Measure this before rewriting the terminal renderer. A faster presentation layer cannot restore frames the browser never delivered.

This is a proposed macOS experiment. The Linux implementation and measurements below were tested on an AMD Ryzen 5 3550H with Radeon Vega graphics. The MacBook still uses the existing Quartz and Cairo path. No Metal build has been tested.

## Establish the baseline

Use the browser-enabled [macOS build](../README.md#macos), the matching Haxbrowser checkout and FFmpeg with libx264. Put the same checkout's haxctl on PATH.

```sh
make -j4 app
export PATH="$PWD/build/Haxterminal.app/Contents/MacOS:$PWD/../haxbrowser:$PATH"
make test test-agent test-gui test-inline test-pwa test-sharing
python3 tests/frame_rate.py build/Haxterminal.app/Contents/MacOS/haxterminal
```

The benchmark opens a disposable agent-enabled window with no personal profile. Leave it visible and unobscured. It serves 960 × 540 H.264 clips locally with byte-range support, clicks Play, checks the media clock, then samples the pane counters for four seconds per clip. A missing decoder or a stalled media clock is a separate finding. Record the hardware, OS, engine revision, screen refresh, backing scale, pane pixels and power mode. Compare at the same logical and backing resolution.

| Linux reference at 1476 × 1008 | Drawn frames per second |
| --- | ---: |
| Local 30 fps clip | 29.84 |
| Local 60 fps clip | 58.58 |
| OpenTube public player, separate five-second sample | 29.48 |

These are short observations in an isolated Weston session on the Radeon. The compositor had no keyboard seat and logged a GTK keyboard warning. The counters measure distinct image updates in terminal draws. They do not measure physical scanout, and the sampling boundaries can differ by one frame. The original Linux snapshot loop emitted roughly 4–5 fps. A 16 ms poll plus a short period of rapid sampling after visible changes avoids relying exclusively on GTK draw signals.

## Follow one frame

- In `browser/html.c`, inspect `tick`, `draw_frame`, `captured` and `resize_page`. Time acquisition separately from transport. Compare WebKit snapshots against painting the current view into a preallocated surface. Check for blank frames, frozen video, wrong alpha and missing subframes. Keep one-shot output on the existing snapshot path.
- Linux passes up to three reusable, size-sealed memory buffers over a per-pane socket. `src/frames.h`, `src/pty.c` and `src/graphics.c` show validation, placement order, release tickets and backpressure. Linux still uses CPU-addressable pixels and uploads them into a reused OpenGL texture in `src/render.c`. There is no direct WebKit-to-GPU texture handoff.
- On macOS, `src/main.c` selects software rendering for GTK Quartz. `src/macos.m` and the Darwin rules in `Makefile` are the native integration points. The proposed Metal path should coexist with the current Cairo renderer, terminal-only builds, and the Kitty stream used by other terminals.

## Prototype in stages

1. **Presentation.** Add a Darwin-only Objective-C adapter behind a runtime opt-in. Obtain the Metal device and command queue. Start with a test pattern in a clipped [CAMetalLayer](https://developer.apple.com/documentation/quartzcore/cametallayer) hosted by an AppKit view. Keep GTK input and the toolbar working. Check split panes, tab switching, occlusion, live resize, Retina scale changes and layer ordering before adding IPC. Fall back to Cairo if the device or drawable is unavailable.
2. **Local texture.** Paint a known premultiplied BGRA image into a locked [IOSurface](https://developer.apple.com/documentation/iosurface), honor its row stride, unlock it and create an [IOSurface-backed Metal texture](https://developer.apple.com/documentation/metal/mtldevice/maketexture%28descriptor%3Aiosurface%3Aplane%3A%29). Test the texture against a Cairo screenshot for orientation, color and transparency. Measure the cost of any CPU copy. Verify actual Quartz capture support before assuming WebKit can export a surface.
3. **Cross-process transport.** Explore a private per-pane XPC endpoint and [IOSurfaceCreateXPCObject](https://developer.apple.com/documentation/iosurface/iosurfacecreatexpcobject%28_%3A%29). Bind the endpoint to the launching pane. Never accept arbitrary surface names or paths from PTY text. Validate the peer, format, dimensions, stride and allocation bounds. Keep placement and deletion ordered with terminal output. Use a bounded pool, drop stale frames when saturated and retire old pools safely on resize. Return a slot only after both the last screenshot reader and the [Metal command buffer](https://developer.apple.com/documentation/metal/mtlcommandbuffer/addcompletedhandler%28_%3A%29) have finished.
4. **Profile and decide.** Use Instruments and Metal frame capture to separate decode, rasterization, transfer, upload, queue wait and presentation. Compare three runs per source rate. Report median fps, p95 frame interval, memory and CPU use while playing and while idle. If capture dominates, investigate the browser backend before investing in more shaders.

Preserve paused control, profile exclusivity, agent screenshot behavior, password restrictions and PWA image deletion on exit. Verify Esc, Ctrl+C, hidden tabs, rapid resize, a closed producer and a terminated consumer. Check the software and direct-stream fallbacks with the same fixtures. Keep the first Metal build opt-in until the MacBook measurements and correctness checks are recorded.
