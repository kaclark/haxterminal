# Optional native Termux playback tools. Run from the repository root.
VIDEO_DIR := build/lib/haxterminal
VIDEO_GST := $(VIDEO_DIR)/gstreamer/libgsthax.so
VIDEO_MPV := $(VIDEO_DIR)/mpv-binder.so
VIDEO_MODULES := gstreamer-video-1.0 libavcodec libavutil
VIDEO_FLAGS := -O2 -Wall -Wextra -fPIC -shared -Wl,-z,defs
.PHONY: termux-video install-termux-video test-termux-video
termux-video: build/bin/haxvideo $(VIDEO_MPV) $(VIDEO_GST)
build/bin/haxvideo: termux/haxvideo
	install -Dm755 $< $@
	termux-fix-shebang $@
$(VIDEO_MPV): termux/mpv-binder.c termux/binder.h
	@mkdir -p $(@D)
	$(CC) $(VIDEO_FLAGS) $< -o $@ -ldl
$(VIDEO_GST): termux/gst-hax.c termux/mediacodec.c termux/binder.h
	@mkdir -p $(@D)
	$(CC) $(VIDEO_FLAGS) $(filter %.c,$^) -o $@ $$(pkg-config --cflags --libs $(VIDEO_MODULES)) -ldl
install-termux-video: termux-video
	install -Dm755 build/bin/haxvideo "$(DESTDIR)$(PREFIX)/bin/haxvideo"
	install -Dm755 $(VIDEO_MPV) "$(DESTDIR)$(PREFIX)/lib/haxterminal/mpv-binder.so"
	install -Dm755 $(VIDEO_GST) "$(DESTDIR)$(PREFIX)/lib/haxterminal/gstreamer/libgsthax.so"
test-termux-video: termux-video haxterminal
	PATH="$(CURDIR)/build/bin:$$PATH" python3 tests/termux-video.py
