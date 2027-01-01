// SPDX-License-Identifier: LGPL-3.0-or-later
// Included in Chafa's Kitty backend. Live frames replace one placement
// without advancing the cursor or deleting other images in the scrollback.
#include <zlib.h>
GString *hax_frame(const guint8 *, int, int, int, int, int, guint);

GString *hax_frame(const guint8 *bgra, int w, int h, int stride, int cols, int rows, guint id) {
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || (gsize)w*h > 4096*4096) return NULL;
    ChafaKittyCanvas *canvas = chafa_kitty_canvas_new(w, h);
    if (!canvas) return NULL;
    chafa_kitty_canvas_draw_all_pixels(canvas, CHAFA_PIXEL_BGRA8_PREMULTIPLIED,
        bgra, w, h, stride, (ChafaColor){.ch = {255,255,255,255}},
        CHAFA_ALIGN_START, CHAFA_ALIGN_START, CHAFA_TUCK_STRETCH);
    uLong len = compressBound((uLong)w*h*4);
    g_autofree guint8 *data = g_malloc(len);
    int status = compress2(data, &len, canvas->rgba_image, (uLong)w*h*4, Z_BEST_SPEED);
    chafa_kitty_canvas_destroy(canvas);
    if (status != Z_OK || len > 18*1024*1024) return NULL;
    GString *s = g_string_sized_new(len*4/3 + 256);
    g_string_append_printf(s, "\033_Ga=T,f=32,o=z,C=1,q=2,i=%u,s=%d,v=%d,c=%d,r=%d,",
                           id, w, h, cols, rows);
    for (uLong offset = 0; offset < len; ) {
        uLong end = MIN(len, offset + 3072);
        if (offset) g_string_append(s, "\033_G");
        g_string_append(s, end < len ? "m=1;" : "m=0;");
        encode_chunk(s, data + offset, data + end);
        g_string_append(s, "\033\\");
        offset = end;
    }
    return s;
}
