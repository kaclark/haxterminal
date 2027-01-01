# Keep the Homebrew CLI and library untouched. Build the fork statically
# against its matching libchafa and load the web engine only for --html.
CHAFA_SRC := build/chafa-1.18.3
CHAFA_TAR := $(CHAFA_SRC).tar.xz
CHAFA_SHA256 := fb995ef21dce6c73dd0dd454ba3e0f7fac08e053ea16060a2e5ce69a3746ee27
HAXCHAFA := build/haxchafa
CHAFA_CHECK := $(if $(filter Darwin,$(OS)),shasum -a 256,sha256sum)
$(CHAFA_TAR):
	@mkdir -p build
	curl -fLsS --retry 2 -o $@.tmp https://hpjansson.org/chafa/releases/$(@F)
	mv $@.tmp $@
$(CHAFA_SRC)/.configured: $(CHAFA_TAR) vendor/chafa/fork.patch vendor/chafa/build.mk
	@echo "$(CHAFA_SHA256)  $<" | $(CHAFA_CHECK) -c -
	tar -xf $< -C build
	cd $(CHAFA_SRC) && patch -s -p0 < ../../vendor/chafa/fork.patch
	cd $(CHAFA_SRC) && LIBS="-lz $(if $(filter Linux,$(OS)),-ldl)" ./configure --quiet --without-heif --disable-shared --enable-static --disable-dependency-tracking
	$(MAKE) -C $(CHAFA_SRC) clean
	touch $@
$(HAXCHAFA): $(CHAFA_SRC)/.configured vendor/chafa/hax-html.h vendor/chafa/hax-frame.h
	cp vendor/chafa/hax-html.h $(CHAFA_SRC)/tools/chafa/
	cp vendor/chafa/hax-frame.h $(CHAFA_SRC)/chafa/internal/
	touch $(CHAFA_SRC)/tools/chafa/chafa.c $(CHAFA_SRC)/chafa/internal/chafa-kitty-canvas.c
	$(MAKE) -C $(CHAFA_SRC) V=0
	install -m755 $(CHAFA_SRC)/tools/chafa/chafa $@
