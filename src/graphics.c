#define _GNU_SOURCE
#include "term.h"
#include "frames.h"
#include <png.h>
#include <string.h>
#include <zlib.h>

#define MAX_PAYLOAD (24u * 1024 * 1024)
#define MAX_PIXELS (4096u * 4096)
#define CACHE_LIMIT (96u * 1024 * 1024)

typedef struct {
    char action, medium, compression, deletion;
    unsigned format, w, h, id, cols, rows, quiet, more, stationary;
} Command;

static void image_free(gpointer data) {
    Image *im = data;
    cairo_surface_destroy(im->surface);
    g_free(im);
}

void graphics_init(Graphics *g) {
    g->packet = g_string_new(NULL);
    g->payload = g_string_new(NULL);
    g->images = g_ptr_array_new_with_free_func(image_free);
}

void graphics_free(Graphics *g) {
    g_string_free(g->packet, TRUE);
    g_string_free(g->payload, TRUE);
    g_ptr_array_unref(g->images);
}

void graphics_clear(Graphics *g) {
    g_ptr_array_set_size(g->images, 0);
    g->bytes = 0;
    g_string_truncate(g->payload, 0);
    g->header[0] = 0;
}

static Command parse(const char *header) {
    Command c = {.action='t', .medium='d', .format=32, .deletion='a'};
    for (const char *s = header; s && *s; ) {
        if (s[1] != '=' || !s[2]) { c.action = 0; break; }
        unsigned n = MIN(g_ascii_strtoull(s+2, NULL, 10), G_MAXUINT);
        switch (*s) {
        case 'a': c.action = s[2]; break;
        case 'd': c.deletion = s[2]; break;
        case 't': c.medium = s[2]; break;
        case 'o': c.compression = s[2]; break;
        case 's': c.w = n; break;
        case 'v': c.h = n; break;
        case 'c': c.cols = n; break;
        case 'r': c.rows = n; break;
        case 'f': c.format = n; break;
        case 'i': c.id = n; break;
        case 'm': c.more = n; break;
        case 'q': c.quiet = n; break;
        case 'C': c.stationary = n; break;
        }
        s = strchr(s, ',');
        if (s) s++;
    }
    return c;
}

static bool valid_size(unsigned w, unsigned h) {
    return w && h && w <= 16384 && h <= 16384 && w*h <= MAX_PIXELS;
}

static cairo_surface_t *decode(Command c, const char *payload) {
    gsize len;
    g_autofree guchar *data = g_base64_decode(payload, &len);
    g_autofree guchar *decoded = NULL;
    const guchar *src = data;
    if (!len) return NULL;
    if (c.format == 100 && !c.compression) {
        png_image png = {.version = PNG_IMAGE_VERSION};
        if (!png_image_begin_read_from_memory(&png, data, len)) return NULL;
        if (!valid_size(png.width, png.height)) { png_image_free(&png); return NULL; }
        c.w = png.width;
        c.h = png.height;
        png.format = PNG_FORMAT_RGBA;
        src = decoded = g_malloc(PNG_IMAGE_SIZE(png));
        if (!png_image_finish_read(&png, NULL, decoded, 0, NULL)) {
            png_image_free(&png);
            return NULL;
        }
    } else {
        if ((c.format != 24 && c.format != 32) || !valid_size(c.w, c.h)) return NULL;
        uLongf expected = c.w*c.h*(c.format/8);
        if (c.compression == 'z') {
            src = decoded = g_malloc(expected);
            uLongf size = expected;
            if (uncompress(decoded, &size, data, len) != Z_OK || size != expected) return NULL;
        } else if (c.compression || len != expected) return NULL;
    }
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, c.w, c.h);
    if (cairo_surface_status(surface)) { cairo_surface_destroy(surface); return NULL; }
    uint32_t *dst = (uint32_t *)cairo_image_surface_get_data(surface);
    for (unsigned i = 0; i < c.w*c.h; i++) {
        unsigned a = c.format == 24 ? 255 : src[3];
        dst[i] = (a << 24) | (src[0]*a/255 << 16) | (src[1]*a/255 << 8) | (src[2]*a/255);
        src += c.format == 24 ? 3 : 4;
    }
    cairo_surface_mark_dirty(surface);
    return surface;
}

static void remove_image(Graphics *g, unsigned i) {
    Image *im = g->images->pdata[i];
    g->bytes -= cairo_image_surface_get_stride(im->surface)*cairo_image_surface_get_height(im->surface);
    g_ptr_array_remove_index(g->images, i);
}

static void place(Term *t, Command c, Image *im) {
    VTermPos pos;
    vterm_state_get_cursorpos(t->state, &pos);
    int w = cairo_image_surface_get_width(im->surface);
    int h = cairo_image_surface_get_height(im->surface);
    im->col = pos.col;
    im->row = pos.row;
    im->visible = true;
    im->cols = c.cols ? (int)c.cols : (w + t->cw - 1)/t->cw;
    im->rows = c.rows ? (int)c.rows : (h + t->ch - 1)/t->ch;
    if (!c.stationary) vterm_state_advance_image(t->state, im->rows, im->cols);
}

#if defined(__linux__) || defined(__APPLE__)
// A Metal command can retain a surface past pane destruction. Give the
// mapping its own reply descriptor so completion cannot touch a dead Term.
typedef struct { void *data; size_t size; int reply; uint32_t ticket; } Mapping;

static void unmap_frame(void *user) {
    Mapping *map = user;
    munmap(map->data, map->size);
    // GTK and the screenshot renderer have both released the surface.
    send(map->reply, &map->ticket, sizeof map->ticket, MSG_DONTWAIT | MSG_NOSIGNAL);
    close(map->reply);
    g_free(map);
}

static cairo_surface_t *shared_frame(Term *t, Command c) {
    static cairo_user_data_key_t key;
    if (t->frame_fd < 0 || !valid_size(c.w, c.h) || !c.id || c.format != 32 ||
        c.action != 'T' || !c.stationary || c.compression) return NULL;
    int stride = frame_stride(c.w);
    size_t bytes = (size_t)stride*c.h;
    uint32_t ticket;
    int fd = frame_receive(t->frame_fd, c.id, c.w, c.h, &ticket);
    if (fd < 0) return NULL;
#ifdef __APPLE__
    void *data = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
#else
    void *data = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
#endif
    close(fd);
    if (data == MAP_FAILED) return NULL;
    int reply = fcntl(t->frame_fd, F_DUPFD_CLOEXEC, 3);
    if (reply < 0) { munmap(data, bytes); return NULL; }
    Mapping *map = g_new(Mapping, 1);
    *map = (Mapping){data, bytes, reply, ticket};
    cairo_surface_t *surface = cairo_image_surface_create_for_data(data, CAIRO_FORMAT_ARGB32,
                                                                  c.w, c.h, stride);
    if (cairo_surface_set_user_data(surface, &key, map, unmap_frame)) {
        cairo_surface_destroy(surface);
        unmap_frame(map);
        return NULL;
    }
    return surface;
}
#endif

static const char *execute(Term *t, Graphics *g, Command c) {
    if (c.medium != 'd' && c.medium != 'h') return "ENOTSUP:unsupported transfer";
    if (c.cols > 4096 || c.rows > 4096) return "EINVAL:placement too large";
    if (c.action == 'd') {
        if (c.deletion == 'a' || c.deletion == 'A') graphics_clear(g);
        else if (c.deletion == 'i' || c.deletion == 'I') {
            for (unsigned i = g->images->len; i--;) {
                Image *im = g->images->pdata[i];
                if (im->id == c.id) remove_image(g, i);
            }
        }
        return NULL;
    }
    if (c.action == 'p') {
        for (unsigned i = 0; i < g->images->len; i++) {
            Image *im = g->images->pdata[i];
            if (im->id == c.id) { place(t, c, im); return NULL; }
        }
        return "ENOENT:unknown image";
    }
    if (c.action != 'q' && c.action != 'T' && c.action != 't') return "ENOTSUP:unknown action";
    cairo_surface_t *surface = NULL;
    if (c.medium == 'd') surface = decode(c, g->payload->str);
#if defined(__linux__) || defined(__APPLE__)
    else if (!g->payload->len) surface = shared_frame(t, c);
#endif
    if (!surface) return "EINVAL:invalid image";
    if (c.action == 'q') { cairo_surface_destroy(surface); return NULL; }
    size_t size = cairo_image_surface_get_stride(surface)*cairo_image_surface_get_height(surface);
    if (c.id) {
        for (unsigned i = 0; i < g->images->len; i++) {
            Image *im = g->images->pdata[i];
            if (im->id == c.id) { remove_image(g, i); break; }
        }
    }
    Image *im = g_new0(Image, 1);
    im->id = c.id;
    im->serial = ++t->frame_serial;
    im->shared = c.medium == 'h';
    if (im->shared) t->shared_frames++;
    im->surface = surface;
    // mpv streams anonymous opaque frames into a fixed rectangle. Retire
    // covered frames before eviction so video cannot displace unrelated IDs.
    if (c.action == 'T' && c.stationary) {
        place(t, c, im);
        if (!c.id && c.format == 24) {
            for (unsigned i = g->images->len; i--;) {
                Image *old = g->images->pdata[i];
                if (!old->id && old->visible && old->row == im->row && old->col == im->col &&
                    old->rows == im->rows && old->cols == im->cols)
                    remove_image(g, i);
            }
        }
    }
    while (g->images->len >= 256 || g->bytes + size > CACHE_LIMIT) remove_image(g, 0);
    g_ptr_array_add(g->images, im);
    g->bytes += size;
    if (c.action == 'T' && !c.stationary) place(t, c, im);
    return NULL;
}

int graphics_apc(VTermStringFragment frag, void *user) {
    Term *t = user;
    Graphics *g = &t->graphics[t->alt];
    if (frag.initial) g_string_truncate(g->packet, 0);
    if (g->packet->len + frag.len > MAX_PAYLOAD) {
        g_string_assign(g->packet, "!");
        g_string_truncate(g->payload, 0);
        g->header[0] = 0;
        return 1;
    }
    if (frag.len) g_string_append_len(g->packet, frag.str, frag.len);
    if (!frag.final || g->packet->str[0] != 'G') return 1;
    char *header = g->packet->str + 1;
    char *body = strchr(header, ';');
    if (body) *body++ = 0;
    if (strlen(header) >= sizeof g->header) return 1;
    Command c = parse(header);
    if (!g->header[0]) g_strlcpy(g->header, header, sizeof g->header);
    if (body) {
        if (g->payload->len + strlen(body) > MAX_PAYLOAD) {
            g_string_truncate(g->payload, 0);
            g->header[0] = 0;
            return 1;
        }
        g_string_append(g->payload, body);
    }
    if (c.more) return 1;
    c = parse(g->header);
    const char *error = execute(t, g, c);
    if (c.id && c.quiet < 2 && (error || !c.quiet) && c.action != 'd')
        term_reply(t, "\033_Gi=%u;%s\033\\", c.id, error ? error : "OK");
    g->header[0] = 0;
    g_string_truncate(g->payload, 0);
    return 1;
}
