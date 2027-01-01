CC ?= cc
PKGS := gtk+-3.0 epoxy libpng zlib json-glib-1.0
CPPFLAGS += -Isrc -Ivendor/libvterm/include $(shell pkg-config --cflags $(PKGS))
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra -MMD -MP
LDLIBS += $(shell pkg-config --libs $(PKGS)) -lm
# Android provides forkpty in libc.
ANDROID_TARGET := $(findstring android,$(shell $(CC) -dumpmachine))
ifeq ($(ANDROID_TARGET),)
LDLIBS += -lutil
endif
PREFIX ?= /usr/local
VT := $(patsubst %.c,build/%.o,$(wildcard vendor/libvterm/src/*.c))
CORE := $(VT) build/src/term.o build/src/graphics.o build/src/config.o build/src/key_encoding.o
APP := $(CORE) build/src/browser_host.o build/src/main.o build/src/render.o build/src/input.o build/src/pty.o build/src/agent.o build/src/client.o build/src/protocol.o
OS := $(shell uname -s)
ifeq ($(OS),Darwin)
APP += build/src/macos.o build/src/metal.o
LDLIBS += -framework Metal -framework QuartzCore -framework Cocoa
endif

.PHONY: all test test-agent test-gui clean install
all: haxterminal
HAXBROWSER ?= ../haxbrowser
ifeq ($(OS),Darwin)
# Only the installed bundle should appear in Finder and Spotlight searches.
BUNDLE := build/apps.noindex/Haxterminal.app
MEDIA_APP := build/apps.noindex/MediaTest.app
TOOLS_APP := $(BUNDLE)/Contents/Helpers/HaxTools.app
APPLICATIONS_DIR ?= /Applications
ifneq ($(wildcard $(HAXBROWSER)/src/browser.c),)
QUARTZ_PC := $(wildcard $(HOME)/.local/opt/webkitgtk-quartz-*/lib/pkgconfig/webkit2gtk-4.1.pc)
# Sort the installation names so a patched release follows its stock counterpart.
QUARTZ_PREFIX ?= $(lastword $(sort $(patsubst %/lib/pkgconfig/webkit2gtk-4.1.pc,%,$(QUARTZ_PC))))
ifneq ($(QUARTZ_PREFIX),)
export QUARTZ_PREFIX
BROWSER_MODULE := build/browser/Haxbrowser.dylib
$(BROWSER_MODULE): build/browser/quartz-prefix
.PHONY: check-quartz-prefix
build/browser/quartz-prefix: check-quartz-prefix
	@test -f "$(QUARTZ_PREFIX)/lib/pkgconfig/webkit2gtk-4.1.pc" || { echo "Missing WebKitGTK in $(QUARTZ_PREFIX)"; exit 1; }
	@mkdir -p $(@D)
	@printf '%s\n' "$(QUARTZ_PREFIX)" | cmp -s - $@ || printf '%s\n' "$(QUARTZ_PREFIX)" >$@
endif
endif
else
LDLIBS += -ldl
WITH_BROWSER ?= 0
ifeq ($(WITH_BROWSER),1)
ifeq ($(wildcard $(HAXBROWSER)/src/browser.c),)
$(error Set HAXBROWSER to the Haxbrowser GTK source checkout)
endif
BROWSER_MODULE := build/browser/Haxbrowser.so
endif
endif

ifneq ($(BROWSER_MODULE),)
include vendor/chafa/build.mk
$(BROWSER_MODULE): $(wildcard $(HAXBROWSER)/src/* $(HAXBROWSER)/assets/* browser/*) src/frames.h $(HAXBROWSER)/Makefile
	$(MAKE) -C "$(HAXBROWSER)" -f Makefile -f "$(CURDIR)/browser/build.mk" \
		HOST="$(CURDIR)/browser" OBJ="$(CURDIR)/build/browser" hosted
endif

ifeq ($(OS),Darwin)
.PHONY: app install-app
all: app
app: $(BUNDLE)/Contents/MacOS/haxterminal
install-app: app
	ditto $(BUNDLE) "$(DESTDIR)$(APPLICATIONS_DIR)/Haxterminal.app"
	codesign --verify --deep --strict "$(DESTDIR)$(APPLICATIONS_DIR)/Haxterminal.app"
build/Haxterminal.icns: assets/haxterminal.svg
	mkdir -p build/Haxterminal.iconset
	set -e; for n in 16 32 128 256 512; do \
		base=build/Haxterminal.iconset/icon_$${n}x$$n; \
		rsvg-convert -w $$n -o "$$base.png" $<; \
		rsvg-convert -w $$((2*n)) -o "$$base@2x.png" $<; \
	done
	iconutil -c icns build/Haxterminal.iconset -o $@
$(BUNDLE)/Contents/MacOS/haxterminal: haxterminal macos/Info.plist build/Haxterminal.icns $(BROWSER_MODULE) $(HAXCHAFA) assets/signal.html Makefile
	mkdir -p $(@D) $(BUNDLE)/Contents/Resources
	install -m644 macos/Info.plist $(BUNDLE)/Contents/
	install -m644 build/Haxterminal.icns $(BUNDLE)/Contents/Resources/
ifneq ($(BROWSER_MODULE),)
	mkdir -p $(BUNDLE)/Contents/Frameworks
	install -m755 $(BROWSER_MODULE) $(BUNDLE)/Contents/Frameworks/
	install -m755 $(HAXCHAFA) $(@D)/haxchafa
	install -m644 assets/signal.html $(BUNDLE)/Contents/Resources/
	codesign --force --sign - $(@D)/haxchafa
	codesign --force --sign - $(BUNDLE)/Contents/Frameworks/Haxbrowser.dylib
else
	rm -f $(BUNDLE)/Contents/Frameworks/Haxbrowser.dylib $(@D)/haxchafa
endif
	install -m755 haxterminal $@
	# Give agent-controlled windows a separate Launch Services identity.
	mkdir -p $(TOOLS_APP)/Contents/MacOS
	install -m755 haxterminal $(TOOLS_APP)/Contents/MacOS/haxterminal
	install -m644 macos/Info.plist $(TOOLS_APP)/Contents/
	plutil -replace CFBundleIdentifier -string com.github.kaclark.haxterminal.tools $(TOOLS_APP)/Contents/Info.plist
	plutil -replace CFBundleName -string HaxTools $(TOOLS_APP)/Contents/Info.plist
	ditto $(BUNDLE)/Contents/Resources $(TOOLS_APP)/Contents/Resources
	codesign --force --sign - $(TOOLS_APP)
	codesign --force --sign - $(BUNDLE)
build/%.o: %.m
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fobjc-arc -c $< -o $@
build/tests/gui-main.o: src/main.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Dmain=terminal_main -c $< -o $@
build/test-gui: $(filter-out build/src/main.o,$(APP)) build/tests/gui-main.o build/tests/gui.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-gui: app build/test-gui
	codesign --verify --deep --strict $(BUNDLE)
	G_DEBUG=fatal-criticals ./build/test-gui
	$(BUNDLE)/Contents/MacOS/haxterminal --session gui-test-$$$$ -c NONE -e /bin/sh -c \
		'ps -p "$$PPID" -o comm= | grep -F "/HaxTools.app/Contents/MacOS/haxterminal"'
$(MEDIA_APP)/Contents/MacOS/haxterminal: $(filter-out build/src/main.o,$(APP)) build/tests/gui-main.o build/tests/media.o $(BUNDLE)/Contents/MacOS/haxterminal
	mkdir -p $(@D)
	ditto $(BUNDLE) $(MEDIA_APP)
	plutil -replace CFBundleIdentifier -string com.github.kaclark.haxterminal.media-test $(MEDIA_APP)/Contents/Info.plist
	plutil -replace CFBundleName -string MediaTest $(MEDIA_APP)/Contents/Info.plist
	$(CC) $(LDFLAGS) -o $@ $(filter %.o,$^) $(LDLIBS)
	codesign --force --sign - $(MEDIA_APP)
.PHONY: test-chafa test-browser
test-chafa: $(MEDIA_APP)/Contents/MacOS/haxterminal
	$< chafa
test-browser: $(MEDIA_APP)/Contents/MacOS/haxterminal
	@test -n "$(BROWSER_MODULE)" || { echo "Haxbrowser and Quartz WebKitGTK required"; exit 1; }
	@dir=$$(mktemp -d /tmp/hax-browser.XXXXXX); trap 'rm -rf "$$dir"' EXIT; \
		XDG_CONFIG_HOME="$$dir" XDG_DATA_HOME="$$dir" XDG_CACHE_HOME="$$dir" XDG_RUNTIME_DIR="$$dir" $< browser
	python3 tests/browser.py $(BUNDLE)/Contents/MacOS/haxterminal
-include build/tests/media.d
-include build/tests/gui-main.d build/tests/gui.d
else
ifeq ($(WITH_BROWSER),1)
WEB_FILES := build/lib/haxterminal/Haxbrowser.so build/bin/haxchafa build/share/haxterminal/signal.html
all: $(WEB_FILES)
build/lib/haxterminal/Haxbrowser.so: $(BROWSER_MODULE)
	install -D -m755 $< $@
build/bin/haxchafa: $(HAXCHAFA)
	install -D -m755 $< $@
build/share/haxterminal/signal.html: assets/signal.html
	install -D -m644 $< $@
.PHONY: test-browser test-chafa test-inline test-pwa test-sharing test-typography
test-browser test-inline test-pwa test-sharing test-typography: all
	PATH="$(CURDIR)/build/bin:$(abspath $(HAXBROWSER)):$$PATH" python3 tests/$(@:test-%=%).py ./haxterminal
test-chafa: all
	PATH="$(CURDIR)/build/bin:$$PATH" python3 tests/media.py ./haxterminal
endif
test-gui: haxterminal
	./tests/gui.sh
endif
haxterminal: $(APP)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
build/test: $(CORE) build/tests/test.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-agent: haxterminal
	python3 tests/agent.py
test: build/test
	./build/test
$(VT): CFLAGS += -Wno-unused-parameter -Wno-implicit-fallthrough -Wno-sign-compare -Wno-missing-field-initializers
build/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
ifeq ($(OS),Linux)
.PHONY: install-desktop
install: install-desktop
install-desktop: assets/haxterminal.desktop assets/haxterminal.svg
	install -D -m644 assets/haxterminal.svg "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/haxterminal.svg"
	install -D -m644 assets/haxterminal.desktop "$(DESTDIR)$(PREFIX)/share/applications/haxterminal.desktop"
endif
install: haxterminal
	install -d "$(DESTDIR)$(PREFIX)/bin"
	install -m755 haxterminal "$(DESTDIR)$(PREFIX)/bin/haxterminal"
ifneq ($(WEB_FILES),)
.PHONY: install-haxchafa
install: install-haxchafa
install-haxchafa: $(WEB_FILES)
	install -D -m755 build/bin/haxchafa "$(DESTDIR)$(PREFIX)/bin/haxchafa"
	install -D -m755 build/lib/haxterminal/Haxbrowser.so "$(DESTDIR)$(PREFIX)/lib/haxterminal/Haxbrowser.so"
	install -D -m644 assets/signal.html "$(DESTDIR)$(PREFIX)/share/haxterminal/signal.html"
endif
clean:
	rm -rf build haxterminal
-include $(APP:.o=.d) build/tests/test.d

ifeq ($(OS),Darwin)
.PHONY: test-inline test-pwa test-sharing test-typography test-metal
test-metal: $(MEDIA_APP)/Contents/MacOS/haxterminal
	@test -n "$(HAXCHAFA)" || { echo "Haxbrowser and Quartz WebKitGTK required"; exit 1; }
	$< metal
	HAXCHAFA_STREAM=1 $< metal
test-typography: app
	@test -n "$(HAXCHAFA)" || { echo "Haxbrowser and Quartz WebKitGTK required"; exit 1; }
	python3 tests/typography.py $(BUNDLE)/Contents/MacOS/haxterminal
test-inline: $(MEDIA_APP)/Contents/MacOS/haxterminal
	@test -n "$(HAXCHAFA)" || { echo "Haxbrowser and Quartz WebKitGTK required"; exit 1; }
	$< inline
	python3 tests/inline.py $(BUNDLE)/Contents/MacOS/haxterminal
test-pwa: app
	@test -n "$(HAXCHAFA)" || { echo "Haxbrowser and Quartz WebKitGTK required"; exit 1; }
	python3 tests/pwa.py $(BUNDLE)/Contents/MacOS/haxterminal
test-sharing: app
	@test -n "$(HAXCHAFA)" || { echo "Haxbrowser and Quartz WebKitGTK required"; exit 1; }
	python3 tests/sharing.py $(BUNDLE)/Contents/MacOS/haxterminal
	$(MAKE) -C "$(HAXBROWSER)" OBJ="$(CURDIR)/build/browser" "$(CURDIR)/build/browser/test-keychain"
	./build/browser/test-keychain
endif

ifneq ($(ANDROID_TARGET),)
include termux/video.mk
endif
