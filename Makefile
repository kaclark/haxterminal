CC ?= cc
PKGS := gtk+-3.0 epoxy libpng zlib json-glib-1.0
CPPFLAGS += -Isrc -Ivendor/libvterm/include $(shell pkg-config --cflags $(PKGS))
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra -MMD -MP
LDLIBS += $(shell pkg-config --libs $(PKGS)) -lm -lutil
PREFIX ?= /usr/local
VT := $(patsubst %.c,build/%.o,$(wildcard vendor/libvterm/src/*.c))
CORE := $(VT) build/src/term.o build/src/graphics.o build/src/config.o build/src/key_encoding.o
APP := $(CORE) build/src/main.o build/src/render.o build/src/input.o build/src/pty.o build/src/agent.o build/src/client.o build/src/protocol.o

.PHONY: all test test-agent test-gui clean install
all: haxterminal
haxterminal: $(APP)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
build/test: $(CORE) build/tests/test.o
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test-agent: haxterminal
	python3 tests/agent.py
test-gui: haxterminal
	./tests/gui.sh
test: build/test
	./build/test
$(VT): CFLAGS += -Wno-unused-parameter -Wno-implicit-fallthrough -Wno-sign-compare -Wno-missing-field-initializers
build/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
install: haxterminal
	install -Dm755 haxterminal $(DESTDIR)$(PREFIX)/bin/haxterminal
clean:
	rm -rf build haxterminal
-include $(APP:.o=.d) build/tests/test.d
