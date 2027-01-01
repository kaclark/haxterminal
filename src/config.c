#include "config.h"
#include <gdk/gdk.h>
#include <math.h>
#include <string.h>

static VTermColor rgb(unsigned n) {
    VTermColor c;
    vterm_color_rgb(&c, n >> 16, n >> 8, n);
    return c;
}

Config config_defaults(void) {
    const unsigned colors[] = {
        0x000000, 0xcc0403, 0x19cb00, 0xcecb00, 0x0d73cc, 0xcb1ed1, 0x0dcdcd, 0xdddddd,
        0x767676, 0xf2201f, 0x23fd00, 0xfffd00, 0x1a8fff, 0xfd28ff, 0x14ffff, 0xffffff
    };
    Config cfg = {
        .family = "monospace", .size = 11, .opacity = 1, .scrollback = 2000,
        .cols = 80, .rows = 24, .shape = VTERM_PROP_CURSORSHAPE_BLOCK,
        .fg = rgb(0xdddddd), .bg = rgb(0), .cursor = rgb(0xcccccc),
        .sel_fg = rgb(0), .sel_bg = rgb(0xfffacd)
    };
    for (int i = 0; i < 16; i++) cfg.palette[i] = rgb(colors[i]);
    return cfg;
}

static gboolean color(VTermColor *out, const char *s) {
    GdkRGBA c;
    if (!gdk_rgba_parse(&c, s)) return FALSE;
    vterm_color_rgb(out, round(c.red*255), round(c.green*255), round(c.blue*255));
    return TRUE;
}

gboolean config_set(Config *c, const char *key, const char *value) {
    if (!*value) return FALSE;
    char *end;
    double n = g_ascii_strtod(value, &end);
#define IS(k) (strcmp(key, k) == 0)
    if (IS("font_family")) {
        g_strlcpy(c->family, value, sizeof c->family);
    } else if (IS("cursor_shape")) {
        if (!strcmp(value,"beam")) c->shape = VTERM_PROP_CURSORSHAPE_BAR_LEFT;
        else if (!strcmp(value,"underline")) c->shape = VTERM_PROP_CURSORSHAPE_UNDERLINE;
        else if (!strcmp(value,"block")) c->shape = VTERM_PROP_CURSORSHAPE_BLOCK;
        else return FALSE;
    } else if (IS("foreground")) return color(&c->fg, value);
    else if (IS("background")) return color(&c->bg, value);
    else if (IS("cursor")) return color(&c->cursor, value);
    else if (IS("selection_foreground")) return color(&c->sel_fg, value);
    else if (IS("selection_background")) return color(&c->sel_bg, value);
    else if (g_str_has_prefix(key, "color") && g_ascii_isdigit(key[5])) {
        long i = strtol(key+5, &end, 10);
        return !*end && i >= 0 && i < 16 && color(c->palette + i, value);
    } else if (!isfinite(n) || end == value) return FALSE;
    else if (IS("initial_window_width") && !strcmp(end, "c")) c->cols = CLAMP(n, 2, 500);
    else if (IS("initial_window_height") && !strcmp(end, "c")) c->rows = CLAMP(n, 2, 300);
    else if (*end) return FALSE;
    else if (IS("font_size")) c->size = CLAMP(n, 4, 96);
    else if (IS("window_padding_width")) c->padding = CLAMP(n, 0, 128);
    else if (IS("background_opacity")) c->opacity = CLAMP(n, 0, 1);
    else if (IS("scrollback_lines")) c->scrollback = CLAMP(n, 0, 100000);
    else return FALSE;
#undef IS
    return TRUE;
}

gboolean config_load(Config *cfg, const char *path) {
    char *data;
    if (!g_file_get_contents(path, &data, NULL, NULL)) return FALSE;
    char *lines = data, *line;
    while ((line = strsep(&lines, "\n"))) {
        line = g_strstrip(line);
        if (*line == '#' || !*line) continue;
        char *key = strsep(&line, " \t");
        if (line) config_set(cfg, key, g_strstrip(line));
    }
    g_free(data);
    return TRUE;
}
