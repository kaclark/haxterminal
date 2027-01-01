#pragma once
#include "config.h"
#include "keys.h"
#include <cairo.h>

typedef struct {
    int cols;
    bool continued;
    VTermScreenCell cells[];
} Line;

typedef struct {
    unsigned char flags[32];
    unsigned index;
} Keyboard;

typedef struct {
    unsigned id;
    guint64 serial;
    int row, col, rows, cols;
    cairo_surface_t *surface;
    bool visible, shared;
} Image;

typedef struct {
    GString *packet, *payload;
    char header[512];
    GPtrArray *images;
    size_t bytes;
} Graphics;

typedef struct {
    VTerm *vt;
    VTermScreen *screen;
    VTermState *state;
    int rows, cols, cw, ch, shape, default_shape, mouse;
    bool alt, cursor;
    Keyboard keyboard[2];
    Graphics graphics[2];
    int frame_fd;
    guint64 frame_serial, shared_frames;
    Line **history;
    int capacity, start, count, offset;
    GString *title;
    VTermOutputCallback *send;
    void *user;
} Term;

void term_init(Term *t, const Config *cfg, VTermOutputCallback *send, void *user);
void term_free(Term *t);
void term_resize(Term *t, int rows, int cols);
void term_feed(Term *t, const char *s, size_t n);
void term_key(Term *t, const KeyInput *input);
void term_paste(Term *t, const char *s);
VTermScreenCell term_cell(Term *t, int row, int col);
char *term_selection(Term *t, VTermPos a, VTermPos b);
void term_reply(Term *t, const char *fmt, ...) G_GNUC_PRINTF(2,3);
void graphics_init(Graphics *g);
void graphics_free(Graphics *g);
void graphics_clear(Graphics *g);
int graphics_apc(VTermStringFragment frag, void *user);
