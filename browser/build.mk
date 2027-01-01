# Included after Haxbrowser's Makefile. All generated files live in the
# terminal build directory, leaving the standalone app and sources untouched.
ifeq ($(OS),Linux)
override CFLAGS += -fPIC
endif
HOSTED := browser protocol commands settings control pwa gtk_pwa gtk_passwords gtk_view
COPIES := $(addprefix $(OBJ)/,$(addsuffix .c,$(HOSTED)) browser.h macos_launcher.m)
$(OBJ)/host.stamp: $(addprefix src/,$(notdir $(COPIES))) $(HOST)/host.patch $(HOST)/catalog.h | $(OBJ)
	cp $(filter src/%,$^) $(HOST)/catalog.h $(OBJ)/
	cd $(OBJ) && patch -s -p0 < $(HOST)/host.patch
	touch $@
$(COPIES): $(OBJ)/host.stamp
$(addprefix $(OBJ)/,$(addsuffix .o,$(HOSTED))): $(OBJ)/%.o: $(OBJ)/%.c $(OBJ)/host.stamp
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -Isrc $(shell $(PKG_CONFIG) --cflags $(CORE) $(GUI)) -MMD -MP -c $< -o $@
$(OBJ)/module.o: $(HOST)/module.c $(HOST)/api.h $(HOST)/build.mk $(OBJ)/host.stamp
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -I$(OBJ) -Isrc $(shell $(PKG_CONFIG) --cflags $(CORE) $(GUI)) \
		-DWEBKIT_HELPERS='"$(shell $(PKG_CONFIG) --variable=prefix webkit2gtk-4.1)/libexec/webkit2gtk-4.1"' -c $< -o $@
$(OBJ)/html.o: $(HOST)/../src/frames.h
$(OBJ)/html.o $(OBJ)/apps.o: $(OBJ)/%.o: $(HOST)/%.c $(HOST)/api.h $(HOST)/build.mk $(OBJ)/host.stamp
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -I$(OBJ) -Isrc $(shell $(PKG_CONFIG) --cflags $(CORE) $(GUI)) -c $< -o $@
HOST_OBJECTS := $(OBJ)/html.o $(OBJ)/apps.o $(addprefix $(OBJ)/,$(addsuffix .o,$(PLATFORM) platform actions pwa filters settings session library control protocol assets module))
ifeq ($(OS),Darwin)
$(OBJ)/macos_launcher.o: $(OBJ)/macos_launcher.m $(OBJ)/host.stamp
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -fobjc-arc -fblocks -Isrc $(shell $(PKG_CONFIG) --cflags $(CORE) $(GUI)) -MMD -MP -c $< -o $@
FRAMEWORKS += -lbsm
$(HOST_OBJECTS): $(OBJ)/quartz-prefix
endif
hosted: $(HOST_OBJECTS)
ifeq ($(OS),Linux)
	$(CC) -shared -Wl,-z,defs,-Bsymbolic-functions -o $(OBJ)/Haxbrowser.so $^ $(shell $(PKG_CONFIG) --libs $(CORE) $(GUI))
else
	$(CC) -dynamiclib -o $(OBJ)/Haxbrowser.dylib $^ $(shell $(PKG_CONFIG) --libs $(CORE) $(GUI)) $(FRAMEWORKS)
endif
