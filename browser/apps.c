// SPDX-License-Identifier: GPL-3.0-or-later
// Each row uses a Kitty image or colored Chafa symbols in tmux. The labels
// remain terminal text for copying, scrollback and agent access.
#define _GNU_SOURCE
#include "browser.h"
#include "api.h"
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

static char *app_name(JsonObject *info) {
    GString *name = g_string_new(NULL);
    for (const char *p = str(info, "name"); *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_isprint(c)) g_string_append_unichar(name, c);
    }
    char *text = g_string_free(name, FALSE);
    if (*g_strstrip(text)) return text;
    g_free(text);
    return g_strdup(str(info, "keyword"));
}

static void logo(cairo_t *cr, JsonObject *info, int x, int y, int size) {
    // Only use the installed icon next to the validated record. Listing
    // never visits the site or needs its browser profile to be unlocked.
    g_autofree char *path = pwa_record_path(str(info, "app_id"), "png");
    struct stat st;
    g_autoptr(GdkPixbuf) icon = NULL;
    if (!lstat(path, &st) && S_ISREG(st.st_mode) && st.st_size <= 512*1024)
        icon = gdk_pixbuf_new_from_file_at_scale(path, size, size, TRUE, NULL);

    cairo_save(cr);
    cairo_translate(cr, x, y);
    // The previous initial can leave a current point. Cairo saves the
    // graphics state without saving the path, so start each clip fresh.
    cairo_new_path(cr);
    double r = size * .22;
    cairo_arc(cr, size-r, r, r, -G_PI_2, 0);
    cairo_arc(cr, size-r, size-r, r, 0, G_PI_2);
    cairo_arc(cr, r, size-r, r, G_PI_2, G_PI);
    cairo_arc(cr, r, r, r, G_PI, 3*G_PI_2);
    cairo_clip(cr);
    if (icon) {
        cairo_set_source_rgb(cr, .96, .97, .98);
        cairo_paint(cr);
        gdk_cairo_set_source_pixbuf(cr, icon, (size-gdk_pixbuf_get_width(icon))/2,
                                   (size-gdk_pixbuf_get_height(icon))/2);
        cairo_paint(cr);
    } else {
        cairo_set_source_rgb(cr, .12, .22, .24);
        cairo_paint(cr);
        g_autofree char *name = app_name(info);
        g_autofree char *initial = g_utf8_strup(name, g_utf8_next_char(name)-name);
        g_autoptr(PangoLayout) layout = pango_cairo_create_layout(cr);
        g_autoptr(PangoFontDescription) font = pango_font_description_from_string("Sans Bold");
        pango_font_description_set_absolute_size(font, size * .54 * PANGO_SCALE);
        pango_layout_set_font_description(layout, font);
        pango_layout_set_text(layout, initial, -1);
        PangoRectangle ink;
        pango_layout_get_pixel_extents(layout, &ink, NULL);
        cairo_move_to(cr, (size-ink.width)/2-ink.x, (size-ink.height)/2-ink.y);
        cairo_set_source_rgb(cr, .45, .91, .79);
        pango_cairo_show_layout(cr, layout);
    }
    cairo_restore(cr);
}

enum { ICON_ROWS = 4, MAX_COLUMNS = 12 };

static GString *logo_row(JsonArray *apps, guint start, int count, int pitch,
                         int cw, int ch, int rows, FrameEncoder encode_frame) {
    // Render at double resolution for Retina. Bound the allocation at high zoom.
    int cols = pitch * count, width = cols*cw, height = rows*ch;
    int scale = width <= 8192 && (gint64)width*height <= 2048*2048 ? 2 : 1;
    if (width > 16384 || (gint64)width*height > 4096*4096) return NULL;
    width *= scale;
    height *= scale;
    int tile = pitch*cw*scale;
    int size = MIN((rows-1)*ch*scale, tile*3/4);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t *cr = cairo_create(surface);
    for (int i = 0; i < count; i++)
        logo(cr, json_array_get_object_element(apps, start+i),
             i*tile + (tile-size)/2, (height-size)/2, size);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    GString *out = cairo_surface_status(surface) ? NULL :
        encode_frame(cairo_image_surface_get_data(surface), width, height,
               cairo_image_surface_get_stride(surface), cols, rows, g_random_int_range(1, 1<<24));
    cairo_surface_destroy(surface);
    return out;
}

// Catalog keywords are ASCII. Only very narrow panes need multiple lines.
static void keywords(JsonArray *apps, guint start, int count, int pitch) {
    int offset = 0, limit = pitch-2;
    gboolean more;
    do {
        more = FALSE;
        printf("\033[38;2;100;181;255m");
        for (int i = 0; i < count; i++) {
            const char *word = str(json_array_get_object_element(apps, start+i), "keyword");
            int length = strlen(word);
            int width = CLAMP(length-offset, 0, limit);
            int left = (pitch-width)/2;
            printf("%*s%.*s%*s", left, "", width, word+MIN(offset, length), pitch-left-width, "");
            if (length > offset+limit) more = TRUE;
        }
        printf("\033[0m\n");
        offset += limit;
    } while (more);
}

void print_apps(JsonObject *catalog, FrameEncoder encode_frame, FrameEncoder encode_symbols) {
    JsonArray *apps = json_object_get_array_member(catalog, "apps");
    guint total = json_array_get_length(apps);
    if (!total) { g_print("No installed web apps in this profile.\n"); return; }

    struct winsize size;
    int columns = 0, pitch = 0, rows = ICON_ROWS;
    gboolean tmux = g_getenv("TMUX") != NULL;
    gboolean kitty = !g_strcmp0(g_getenv("TERM_PROGRAM"), "haxterminal") || g_getenv("KITTY_WINDOW_ID");
    if (encode_frame && isatty(1) && !g_getenv("STY") &&
        !ioctl(1, TIOCGWINSZ, &size) && size.ws_col >= 14 && size.ws_row >= ICON_ROWS+2 &&
        (tmux ? encode_symbols && g_get_charset(NULL) && g_strcmp0(g_getenv("TERM"), "dumb")
              : kitty && size.ws_xpixel >= size.ws_col && size.ws_ypixel >= size.ws_row)) {
        int minimum = 18;
        for (guint i = 0; i < total; i++) {
            const char *word = str(json_array_get_object_element(apps, i), "keyword");
            minimum = MAX(minimum, (int)strlen(word)+2);
        }
        columns = CLAMP(size.ws_col/minimum, 1, MAX_COLUMNS);
        pitch = MIN(size.ws_col/columns, MAX(24, minimum));
        // Use a 2:1 cell aspect ratio even when tmux reports no pixel size.
        // Allow taller tiles for detail if the whole grid fits the pane.
        if (tmux) {
            int bands = (total+columns-1)/columns;
            rows = CLAMP((size.ws_row-2)/bands-1, ICON_ROWS, 1+pitch*3/8);
        }
    }

    guint start = 0;
    while (columns && start < total) {
        int count = MIN((guint)columns, total-start);
        g_autoptr(GString) image = logo_row(apps, start, count, pitch,
            tmux ? 8 : size.ws_xpixel/size.ws_col, tmux ? 16 : size.ws_ypixel/size.ws_row,
            rows, tmux ? encode_symbols : encode_frame);
        if (!image) break;
        fwrite(image->str, 1, image->len, stdout);
        for (int i = 0; i < (tmux ? 1 : rows); i++) putchar('\n');

        keywords(apps, start, count, pitch);
        start += count;
    }
    for (; start < total; start++) {
        JsonObject *info = json_array_get_object_element(apps, start);
        g_autofree char *name = app_name(info);
        g_print("%-18s %s\n", str(info, "keyword"), name);
    }
}
