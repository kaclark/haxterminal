#!/bin/sh
# Run with Manim, fonttools, brotli and FFmpeg on PATH from a scratch directory.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
public=$here/../public
manim render --progress_bar none -v WARNING -r 1280,720 --fps 24 "$here/launch.py" Launch
# Fit each recording between the animated entrance and exit of its frame.
ffmpeg -nostdin -loglevel error -y -i media/videos/launch/720p24/Launch.mp4 \
  -i "$public/hax8-demo.mp4" -i "$public/haxterminal-demo.mp4" -i "$public/haxbrowser-demo.mp4" \
  -filter_complex '
    [1:v]setpts=0.80357*PTS,fps=24,scale=864:540:flags=lanczos,fade=in:d=0.125,fade=out:st=7.375:d=0.125,setpts=PTS+3.25/TB[agent];
    [2:v]setpts=0.80412*PTS,fps=24,scale=864:540:flags=lanczos,fade=in:d=0.125,fade=out:st=6.375:d=0.125,setpts=PTS+11.25/TB[terminal];
    [3:v]setpts=0.97143*PTS,fps=24,scale=864:540:flags=lanczos,fade=in:d=0.125,fade=out:st=8.375:d=0.125,setpts=PTS+18.25/TB[browser];
    [0:v][agent]overlay=384:90:eof_action=pass[a];
    [a][terminal]overlay=384:90:eof_action=pass[b];
    [b][browser]overlay=384:90:eof_action=pass,split=2[mp4][webm]' \
  -map '[mp4]' -an -pix_fmt yuv420p -c:v libx264 -crf 21 -g 48 -preset slow -threads 4 -movflags +faststart "$public/launch.mp4" \
  -map '[webm]' -an -pix_fmt yuv420p -c:v libvpx-vp9 -crf 30 -g 48 -b:v 0 -row-mt 1 -cpu-used 4 -threads 4 "$public/launch.webm"
ffmpeg -nostdin -loglevel error -y -ss 1.5 -i "$public/launch.mp4" -frames:v 1 -c:v libwebp -quality 90 "$public/launch.webp"
