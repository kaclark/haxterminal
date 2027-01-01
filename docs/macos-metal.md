# Inline playback on macOS

For Fin gameplay with the server staying on Linux, see the [MacBook client performance handoff](fin-metal-handoff.md).

Haxterminal.app uses Metal by default for inline images and video. Haxchafa shares frames with local panes automatically. Use **View → Use Metal for Inline Images and Video** to switch the current window between Metal and Cairo, including during playback. The choice lasts until the window closes. To launch with Cairo, run

```sh
open -n /Applications/Haxterminal.app --args --software
```

The development executable outside the app bundle needs `./haxterminal --metal` to start with Metal. Cairo handles terminal text and the toolbar. Metal presents the last image placement in each pane, including live inline HTML and video. Earlier placements stay in Cairo so overlapping images keep their order. This option leaves WebKit layout, video decoding and the separate Haxbrowser application unchanged.

## Frame lifetime

1. WebKitGTK on Quartz deferred loading video in a GTK offscreen window. Haxchafa now realizes a normal top-level window, keeps it hidden and maps its child. GTK paints that view into a pool of up to three premultiplied BGRA surfaces. A 12 ms timer samples motion on macOS. Static views fall back to a 200 ms check between changes. Equal frames are skipped.
2. Each pane passes its child a private Unix datagram socket. The producer checks the peer's audit token against the local UID and terminal PID. It creates POSIX shared memory with an exclusive random name, immediately unlinks it, sizes it once and passes the descriptor over the socket. The PTY carries only placement and ordering. It cannot name a path or a surface to open.
3. The receiver checks the image ID, dimensions, ticket, descriptor type, owner and page-rounded allocation. Darwin POSIX shared memory rejects subsequent truncation. The reader maps the buffer read-only with a 64-byte-aligned row stride. A regular file of the same length fails validation.
4. On compatible unified-memory devices Metal wraps the mapping in a buffer and reads it as a linear texture. An AppKit view clips the drawable to the pane, uses the current backing scale and ignores mouse events. The ordinary Kitty stream and incompatible mappings use a reusable uploaded texture. Cairo handles missing devices and drawables. Screenshots always render from terminal state.
5. Each mapping has its own reply descriptor. A GPU completion handler releases the surface reference held during drawing. The last reader returns the ticket even if the pane has closed. Busy slots cause the producer to skip a sample. Resizing replaces the pool while existing readers keep their mappings alive. Switching tabs hides the layer, and returning redraws the current placement.

`--software` starts with Cairo and keeps shared transport. Set `HAXCHAFA_STREAM=1` on the inline command to exercise the Kitty stream. Other terminals, multiplexers and one-shot output use that stream as well.

## Verification

Build the [browser module](../README.md#optional-haxbrowser-module) and install FFmpeg with libx264 and libvpx. Use a logged-in desktop with the disposable test window visible.

```sh
make -j3 app
export PATH="$PWD/build/apps.noindex/Haxterminal.app/Contents/MacOS:$PWD/../haxbrowser:$PATH"
make test test-agent test-gui test-inline test-metal test-pwa test-sharing
term=build/apps.noindex/Haxterminal.app/Contents/MacOS/haxterminal
python3 tests/frame_rate.py "$term" --metal
python3 tests/frame_rate.py "$term" --software
HAXCHAFA_STREAM=1 python3 tests/frame_rate.py "$term" --software
```

The benchmark serves local 960 × 540 H.264 clips with range requests, clicks Play, checks the media clock and counts distinct images drawn over four seconds. These counts measure terminal draws. Physical display timing can differ and the sample boundaries can include an extra frame. The Metal run fails if presentation falls back to Cairo.

## Apple M2 measurements

The test system ran macOS 26.5.2 with the [patched Quartz WebKitGTK 2.52.4](../vendor/webkitgtk/README.md), GTK 3.24.52, a 60 Hz Retina display at 2× scale and low power mode off. The image covered 1107 × 738 logical pixels, or 2214 × 1476 backing pixels. The original offscreen host stalled at zero on the local clip.

The table gives medians across three runs per source rate. For profiling, a local build timestamped each new `drawn_frames` count and sampled the terminal process with `ps` every quarter second. The p95 column shows the 95th percentile of time between draws. CPU and resident memory exclude Haxchafa, WebKit and their helpers. The checked-in benchmark reports frame counts without that extra instrumentation.

| Transport and renderer | Source fps | Draws/s | p95 ms | CPU % | RSS MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Shared, Metal | 30 | 30.04 | 41.61 | 6.4 | 99 |
| Shared, Metal | 60 | 60.07 | 26.63 | 12.7 | 100 |
| Shared, Cairo | 30 | 30.04 | 41.08 | 10.1 | 107 |
| Shared, Cairo | 60 | 60.02 | 18.94 | 20.9 | 116 |
| Kitty stream, Cairo | 30 | 14.14 | 79.18 | 45.8 | 135 |
| Kitty stream, Cairo | 60 | 13.90 | 78.62 | 46.2 | 148 |

Shared transport delivered the largest improvement. Metal reduced terminal CPU use at both source rates. Cairo had a shorter p95 interval at 60 fps. A three-second sample on a static page showed zero new frames and 0.0% terminal CPU at the sampling precision, with 79 MiB resident for Metal and 78 MiB for Cairo.

For comparison, the [Linux implementation](linux-port.md) previously drew 29.84 and 58.58 fps in a 1476 × 1008 Weston session on Radeon Vega graphics. Hardware, resolution and compositor differ between these measurements.
