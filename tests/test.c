#define _GNU_SOURCE
#include "term.h"
#include "frames.h"
#include <string.h>

static Term t;
static GString *out;
static void capture(const char *s, size_t len, void *user) {
    g_string_append_len(user, s, len);
}

static void start(void) {
    Config c = config_defaults();
    c.rows = 3;
    c.cols = 10;
    c.scrollback = 2;
    out = g_string_new(NULL);
    term_init(&t, &c, capture, out);
}

static void finish(void) {
    term_free(&t);
    g_string_free(out, TRUE);
}

static void feed(const char *s) {
    term_feed(&t, s, strlen(s));
}

static void expect(const char *s) {
    g_assert_cmpstr(out->str, ==, s);
    g_string_truncate(out, 0);
}

static void screen(void) {
    start();
    feed("\033]2;example\007\033[1;38;2;54;23;89mA界é");
    g_assert_cmpstr(t.title->str, ==, "example");
    VTermScreenCell c = term_cell(&t, 0, 0);
    g_assert_true(c.attrs.bold);
    g_assert_cmpuint(c.fg.rgb.green, ==, 23);
    g_assert_cmpint(term_cell(&t,0,1).width, ==, 2);
    g_autofree char *sel = term_selection(&t, (VTermPos){0,4}, (VTermPos){0,0});
    g_assert_cmpstr(sel, ==, "A界é");
    feed("\033[?1049hAlt\033[?1049l");
    g_assert_cmpint(term_cell(&t,0,0).chars[0], ==, 'A');
    feed("\033[6n\033[16t");
    expect("\033[1;5R\033[6;16;8t");
    feed("\033[?25l\033[?1049h\033[?25h\033[?1049l");
    g_assert_true(t.cursor);
    finish();
}

static void history(void) {
    start();
    feed("0\r\n1\r\n2\r\n3\r\n4\r\n5");
    g_assert_cmpint(t.count, ==, 2);
    t.offset = 2;
    g_assert_cmpint(term_cell(&t,0,0).chars[0], ==, '1');
    term_resize(&t, 5, 12);
    g_assert_cmpint(t.count, ==, 0);
    g_assert_cmpint(term_cell(&t,4,0).chars[0], ==, '5');
    term_resize(&t, 3, 10);
    feed("\033[3J");
    g_assert_cmpint(t.count, ==, 0);
    finish();
}

static void wrapping(void) {
    start();
    feed("abcdefghij123456789012345678901234567890");
    g_autofree char *s = term_selection(&t, (VTermPos){0,0}, (VTermPos){2,9});
    g_assert_cmpstr(s, ==, "123456789012345678901234567890");
    term_resize(&t, 5, 7);
    term_resize(&t, 2, 3);
    feed("xyz");
    VTermPos pos;
    vterm_state_get_cursorpos(t.state, &pos);
    g_assert_cmpint(pos.row, >=, 0);
    g_assert_cmpint(pos.row, <, 2);
    g_assert_cmpint(pos.col, <, 3);
    finish();
}

static void keyboard(void) {
    start();
    KeyInput ctrl = {.key='a', .mods=CTRL};
    term_key(&t, &ctrl);
    expect("\001");
    feed("\033[?1h");
    term_key(&t, &(KeyInput){.key=GLFW_FKEY_UP});
    expect("\033OA");
    feed("\033[?u\033[>3u\033[?u\033[?1049h\033[?u\033[?1049l\033[?u");
    expect("\033[?0u\033[?3u\033[?0u\033[?3u");
    term_key(&t, &ctrl);
    ctrl.action = RELEASE;
    term_key(&t, &ctrl);
    expect("\033[97;5u\033[97;5:3u");
    feed("\033[=24;2u\033[?u\033[=2;3u\033[?u");
    expect("\033[?27u\033[?25u");
    term_key(&t, &(KeyInput){.key='a',.text="a"});
    expect("\033[97;;97u");
    feed("\033[<u\033[?u");
    expect("\033[?0u");
    feed("\033[?2004h");
    term_paste(&t, "a\nb\033[201~");
    expect("\033[200~a\rb[201~\033[201~");
    finish();
}

static void pixels(void) {
    start();
    feed("\033[?1003h\033[?1016h\033[?1016$p");
    g_assert_true(vterm_mouse_pixels(t.vt));
    expect("\033[?1016;1$y");
    vterm_mouse_move(t.vt, 22, 35, 0);
    vterm_mouse_button(t.vt, 1, true, 0);
    vterm_mouse_button(t.vt, 1, false, 0);
    expect("\033[<35;36;23M\033[<0;36;23M\033[<0;36;23m");
    feed("\033[?1016l\033[?1003l");
    g_assert_false(vterm_mouse_pixels(t.vt));
    g_assert_cmpint(t.mouse, ==, 0);
    finish();
}

static void reset(void) {
    start();
    feed("\033[>31u\033[?1049h\033[?1000h\033[?1006h");
    vterm_mouse_move(t.vt, 1, 2, VTERM_MOD_NONE);
    vterm_mouse_button(t.vt, 1, true, VTERM_MOD_NONE);
    expect("\033[<0;3;2M");
    feed("\033c\033[?u");
    g_assert_false(t.alt);
    g_assert_cmpint(t.mouse, ==, 0);
    expect("\033[?0u");
    finish();
}

static void images(void) {
    start();
    const char *s = "\033_Ga=q,i=1,s=1,v=1;AAAAAA==\033\\"
                    "\033_Ga=T,f=24,s=2,v=1,i=2,m=1;/wAA\033\\\033_Gm=0;AP8A\033\\";
    for (; *s; s++) term_feed(&t, s, 1);
    expect("\033_Gi=1;OK\033\\\033_Gi=2;OK\033\\");
    Graphics *g = &t.graphics[0];
    g_assert_cmpuint(g->images->len, ==, 1);
    Image *im = g->images->pdata[0];
    g_assert_true(im->visible);
    uint32_t *pixels = (void *)cairo_image_surface_get_data(im->surface);
    g_assert_cmphex(pixels[0], ==, 0xffff0000);
    g_assert_cmphex(pixels[1], ==, 0xff00ff00);
    feed("\033_Ga=d,d=i,i=2\033\\");
    g_assert_cmpuint(g->images->len, ==, 0);
    feed("\033_Ga=T,s=9999999,v=2,i=7;AAAA\033\\");
    expect("\033_Gi=7;EINVAL:invalid image\033\\");
    // A video stream must retain only the latest opaque frame. Named images,
    // other placements and frames under transparent overlays must survive.
    feed("\033[H\033_Ga=T,C=1,f=24,s=1,v=1,i=9,q=2;/wAA\033\\");
    feed("\033[2;1H\033_Ga=T,C=1,f=24,s=1,v=1;/wAA\033\\\033[H");
    for (int i=0; i<300; i++)
        feed("\033_Ga=T,f=24,s=1,v=1,C=1,q=2,m=1;AP8A\033\\\033_Gm=0;\033\\");
    g_assert_cmpuint(g->images->len, ==, 3);
    g_assert_cmpuint(g->bytes, ==, 12);
    g_assert_cmpuint(((Image *)g->images->pdata[0])->id, ==, 9);
    feed("\033_Ga=T,C=1,f=32,s=1,v=1;AAAAAA==\033\\");
    g_assert_cmpuint(g->images->len, ==, 4);
    finish();
}

#if defined(__linux__) || defined(__APPLE__)
static void shared_images(void) {
    start();
    int pair[2];
    guint32 pixel = 0xff12abcd, ticket;
    const char *place = "\033_Ga=T,t=h,C=1,f=32,s=1,v=1,i=5,q=2;\033\\";
    FrameMessage message = {.id=5, .ticket=1};
#ifdef __APPLE__
    g_assert_cmpint(socketpair(AF_UNIX, SOCK_DGRAM, 0, pair), ==, 0);
    message.width = message.height = 1;
    // A regular file of the expected size must not be accepted as shared memory.
    char path[] = "/tmp/hax-frame-XXXXXX";
    int fd = mkstemp(path);
    unlink(path);
    g_assert_cmpint(ftruncate(fd, frame_allocation(frame_stride(1))), ==, 0);
#else
    g_assert_cmpint(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair), ==, 0);
    int fd = frame_open();
    g_assert_cmpint(write(fd, &pixel, sizeof pixel), ==, sizeof pixel);
#endif
    t.frame_fd = pair[0];
    g_assert_cmpint(frame_send(pair[1], message, fd), ==, 0);
    feed(place);
    g_assert_cmpuint(t.shared_frames, ==, 0);
#ifdef __APPLE__
    close(fd);
    fd = frame_open();
    g_assert_cmpint(ftruncate(fd, frame_stride(1)), ==, 0);
    g_assert_cmpint(ftruncate(fd, 0), ==, -1);
    void *data = mmap(NULL, frame_stride(1), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    g_assert_true(data != MAP_FAILED);
    memcpy(data, &pixel, sizeof pixel);
    munmap(data, frame_stride(1));
#else
    g_assert_cmpint(fcntl(fd, F_ADD_SEALS, FRAME_SEALS), ==, 0);
#endif
    message.ticket = 2;
    g_assert_cmpint(frame_send(pair[1], message, fd), ==, 0);
    feed("\033_Ga=T,t=h,C=1,s=2,v=1,i=5,q=2;\033\\");
    g_assert_cmpuint(t.shared_frames, ==, 0);
    message.ticket = 3;
    g_assert_cmpint(frame_send(pair[1], message, fd), ==, 0);
    close(fd);
    feed(place);
    g_assert_cmpuint(t.shared_frames, ==, 1);
    Image *image = t.graphics[0].images->pdata[0];
    g_assert_cmpmem(cairo_image_surface_get_data(image->surface), 4, &pixel, 4);
    g_assert_cmpint(recv(pair[1], &ticket, sizeof ticket, MSG_DONTWAIT), ==, -1);
    // A screenshot or asynchronous GPU read can outlive the placement.
    cairo_surface_t *reader = cairo_surface_reference(image->surface);
    feed("\033_Ga=d,d=I,i=5,q=2;\033\\");
    g_assert_cmpint(recv(pair[1], &ticket, sizeof ticket, MSG_DONTWAIT), ==, -1);
    cairo_surface_destroy(reader);
    g_assert_cmpint(recv(pair[1], &ticket, sizeof ticket, MSG_DONTWAIT), ==, sizeof ticket);
    g_assert_cmpuint(ticket, ==, 3);
    finish();
    close(pair[0]);
    close(pair[1]);
}
#endif

static void parser(void) {
    start();
    feed("\033[2b");
    for (int i=0; i<100; i++) {
        feed("\033[");
        for (int j=0; j<i; j++) feed("999999999999999999999;");
        feed("38m");
    }
    feed("\033[0mOK");
    g_assert_cmpuint(term_cell(&t,0,1).chars[0], ==, 'K');
    finish();
}

static void config(void) {
    Config c = config_defaults();
    g_assert_true(config_set(&c, "color4", "#ff1020"));
    g_assert_cmpuint(c.palette[4].rgb.green, ==, 16);
    g_assert_false(config_set(&c, "color16", "#fff"));
    g_assert_true(config_set(&c, "initial_window_width", "108c"));
    g_assert_cmpint(c.cols, ==, 108);
    g_assert_false(config_set(&c, "font_size", "nan"));
}

int main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/term/screen", screen);
    g_test_add_func("/term/history", history);
    g_test_add_func("/term/wrapping", wrapping);
    g_test_add_func("/term/keyboard", keyboard);
    g_test_add_func("/term/graphics", images);
#if defined(__linux__) || defined(__APPLE__)
    g_test_add_func("/term/shared-images", shared_images);
#endif
    g_test_add_func("/term/pixels", pixels);
    g_test_add_func("/term/reset", reset);
    g_test_add_func("/term/parser", parser);
    g_test_add_func("/config", config);
    return g_test_run();
}
