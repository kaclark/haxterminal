#pragma once
#include <vterm.h>
#include <glib.h>

typedef struct {
    char family[256];
    double size, opacity;
    int padding, scrollback, shape, cols, rows;
    VTermColor fg, bg, cursor, palette[16], sel_fg, sel_bg;
} Config;

Config config_defaults(void);
gboolean config_load(Config *cfg, const char *path);
gboolean config_set(Config *cfg, const char *key, const char *value);
