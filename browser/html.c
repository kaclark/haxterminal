// SPDX-License-Identifier: GPL-3.0-or-later
// A foreground PTY client. Only WebKit knows about DOM layout, focus and JS.
// The host terminal receives image placements and sends SGR input.
#define _GNU_SOURCE
#include "browser.h"
#include "api.h"
#include "../src/frames.h"
#ifdef __APPLE__
#include <bsm/libbsm.h>
#endif
#include <fcntl.h>
#include <glib-unix.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>
#include <sys/stat.h>

extern const BrowserAPI haxbrowser_v2;
JsonObject *host_app;
const char *host_runtime;
gboolean shared_profile, app_logins, inline_view;
int browser_start(int argc, char **argv);

static struct {
    FrameEncoder encode;
    struct termios saved;
    int cols, rows, term_rows, cw, ch, top, limit, result;
    guint id, escape, failures, ticket, timer;
    gboolean once, busy, paste, active, dirty, agent;
    gint64 deadline, last, motion_until;
    int channel, tab_fd;
    const char *renderer;
    gboolean hidden, suspended, muted, command, invalid;
    char line[32];
    GString *input;
    cairo_surface_t *previous;
    int hover, pressed;
    char *status;
    const char *local_file, *local_url;
} page;

// A drag can end at its original dimensions between two frame ticks.
// The terminal may still have reflowed the image and toolbar.
static volatile sig_atomic_t resized;

static void window_changed(int signum) {
    (void)signum;
    resized = 1;
}

static void restore(void) {
    if (!page.active) return;
    page.active = FALSE;
    // An installed app may display sensitive account information.
    if (host_app && !page.once) printf("\033_Ga=d,d=I,i=%u,q=2;\033\\", page.id);
    printf("\033[?1003l\033[?1016l\033[?2004l\033[0m\033[?25h");
    if (page.top) printf("\033[%d;1H\033[K", page.top + page.rows);
    fflush(stdout);
    tcsetattr(0, TCSAFLUSH, &page.saved);
}

static gboolean stop(gpointer data) {
    (void)data;
    if (gtk_main_level()) gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static gboolean size_changed(struct winsize size) {
    return page.cols != size.ws_col || page.term_rows != size.ws_row ||
           page.cw != size.ws_xpixel / size.ws_col || page.ch != size.ws_ypixel / size.ws_row;
}

static void resize_page(struct winsize size) {
    // A full viewport always begins on line one. During a window drag keep
    // the previous Kitty image in place until its replacement is ready.
    gboolean anchored = page.top == 1 && page.rows == page.term_rows - 1 &&
                        page.limit >= size.ws_row - 1;
    if (page.top) printf("\r\033[K");
    if (page.top && !anchored) printf("\033[%dA", page.rows);
    page.cols = size.ws_col;
    page.term_rows = size.ws_row;
    // The prompt reuses the toolbar row when the foreground page exits.
    page.rows = MIN(page.limit, page.term_rows - 1);
    page.cw = size.ws_xpixel / size.ws_col;
    page.ch = size.ws_ypixel / size.ws_row;
    page.hover = page.pressed = 0;
    g_clear_pointer(&page.previous, cairo_surface_destroy);
    g_clear_pointer(&page.status, g_free);
    if (!anchored) {
        // Reserve lines once at launch and remeasure capped inline pages
        // after reflow, even if --rows kept the WebKit height unchanged.
        page.top = 0;
        for (int i = 0; i < page.rows; i++) printf("\r\n");
        printf("\r\033[%dA\033[6n", page.rows);
        page.deadline = g_get_monotonic_time() + 3000000;
    }
    fflush(stdout);
    int width = page.cols*page.cw, height = page.rows*page.ch;
    // Stay within the frame encoder's limits on very large HiDPI panes.
    // Kitty scales the placement and pointer() uses the resulting allocation.
    int scale = gtk_widget_get_scale_factor(host_window);
    while ((gint64)width*height*scale*scale > 4096*4096 ||
           MAX(width, height)*scale > 16384) {
        width = MAX(1, width / 2);
        height = MAX(1, height / 2);
    }
#if defined(__linux__) || defined(__APPLE__)
    GtkAllocation allocation = {0, 0, width, height};
    gtk_widget_size_allocate(host_page, &allocation);
#else
    gtk_widget_set_size_request(host_window, width, height);
#endif
    page.dirty = TRUE;
}

static gboolean load_local(Tab *t) {
    g_autoptr(GMappedFile) file = g_mapped_file_new(page.local_file, FALSE, NULL);
    if (!file) return FALSE;
    g_autoptr(GBytes) bytes = g_mapped_file_get_bytes(file);
    webkit_web_view_load_bytes(t->view, bytes, "text/html", "UTF-8", page.local_url);
    return TRUE;
}

enum { BACKGROUND = 1, BACK, FORWARD, RELOAD, SUSPEND, CLOSE, PROMPT, DRAWER, RENDERER };

static int tab_channel(void) {
    const char *value = g_getenv("HAXTERMINAL_TAB_FD");
    if (!value || g_getenv("TMUX") || g_getenv("STY") || tcgetpgrp(1) != getpgrp()) return -1;
    char *end;
    long fd = strtol(value, &end, 10);
    int type;
    socklen_t len = sizeof type;
    struct sockaddr_storage peer;
    socklen_t size = sizeof peer;
    if (*end || fd < 3 || fd > G_MAXINT ||
        getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &len) || type != SOCK_DGRAM ||
        getpeername(fd, (struct sockaddr *)&peer, &size) || peer.ss_family != AF_UNIX ||
        fcntl(fd, F_SETFD, FD_CLOEXEC)) return -1;
    return fd;
}

static const int buttons[] = {BACKGROUND, SUSPEND, BACK, FORWARD, RELOAD, CLOSE, PROMPT, RENDERER};

static const char *button_label(int action) {
    if (action == RENDERER) return page.cols >= (page.agent ? 90 : 80) ? page.renderer : NULL;
    static const char *labels[] = {NULL, " Esc Background ", " < ", " > ", " Reload ",
                                   " Suspend ", " Close ", " : "};
    static const char *compact[] = {NULL, "BG", "<", ">", "R", "Suspend", "X", ":"};
    if (page.tab_fd < 0) {
        if (action == BACKGROUND) return page.cols < 29 ? "Esc" : " Esc Shell ";
        if (action == SUSPEND || action == CLOSE || action == PROMPT) return NULL;
        return page.cols < 29 ? compact[action] : labels[action];
    }
    if (page.cols < 15 && action == SUSPEND) return "Z";
    return page.cols < 58 ? compact[action] : labels[action];
}

static int button_at(int col) {
    if (col < 0 || col >= page.cols - 1) return 0;
    for (guint i = 0; i < G_N_ELEMENTS(buttons); i++) {
        const char *text = button_label(buttons[i]);
        if (!text) continue;
        int len = strlen(text);
        if (col < len) return buttons[i];
        if (col == len) return 0;
        col -= len + 1;
    }
    return 0;
}

static void toolbar(Tab *t) {
    g_autoptr(GUri) u = g_uri_parse(uri(t), G_URI_FLAGS_NONE, NULL);
    const char *host = u ? g_uri_get_host(u) : NULL;
    // Never copy untrusted page titles, credentials or paths into the PTY.
    g_autofree char *label = g_strdup(host && *host ? host : "local");
    g_strcanon(label, G_CSET_A_2_Z G_CSET_a_2_z G_CSET_DIGITS ".-:", '?');
    g_autoptr(GString) bar = g_string_new(NULL);
    int remaining = page.cols - 1;
    if (page.command) {
        g_autofree char *prompt = g_strdup_printf(":%s_  %sshell bg suspend back forward reload%s q",
            page.line, page.invalid ? "Unknown command | " : "", page.renderer ? " renderer" : "");
        g_string_append_len(bar, prompt, MIN((int)strlen(prompt), remaining));
        remaining = 0;
    }
    for (guint i = 0; i < G_N_ELEMENTS(buttons) && remaining > 0; i++) {
        const char *label_text = button_label(buttons[i]);
        if (!label_text) continue;
        gboolean hover = page.hover == buttons[i];
        if (hover) g_string_append(bar, "\033[7m");
        g_string_append_printf(bar, "%.*s", remaining, label_text);
        if (hover) g_string_append(bar, "\033[27m");
        remaining -= strlen(label_text);
        if (remaining-- > 0) g_string_append_c(bar, '|');
    }
    if (remaining > 0) {
        g_autofree char *badge = pwa_in_scope(t) ?
            g_strdup_printf("PWA %s%s | ", str(t->pwa, "keyword"), shared_profile ? " (shared)" : "") : NULL;
        g_autofree char *text = g_strdup_printf(" %s%s%s%s", browser.paused ? "" : "Agent on | ",
                                              badge ? badge : "", view_loading(t) ? "Loading " : "", label);
        g_string_append_printf(bar, "%.*s", remaining, text);
    }
    if (!g_strcmp0(page.status, bar->str)) return;
    g_free(page.status);
    page.status = g_string_free(g_steal_pointer(&bar), FALSE);
    printf("\033[%d;1H\033[48;2;24;37;45m\033[38;2;115;243;200m\033[K%s\033[0m",
           page.top + page.rows, page.status);
    fflush(stdout);
}

static int frame_channel(void) {
#if defined(__linux__) || defined(__APPLE__)
    const char *value = g_getenv("HAXTERMINAL_FRAME_FD");
    const char *pid = g_getenv("KITTY_PID");
    if (!value || !pid || g_getenv("TMUX") || g_getenv("STY") ||
        g_getenv("HAXCHAFA_STREAM") || tcgetpgrp(1) != getpgrp()) return -1;
    char *end;
    long fd = strtol(value, &end, 10);
    if (*end || fd < 3 || fd > G_MAXINT) return -1;
#ifdef __APPLE__
    audit_token_t peer;
    socklen_t len = sizeof peer;
    if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERTOKEN, &peer, &len) || len != sizeof peer ||
        audit_token_to_euid(peer) != geteuid() ||
        audit_token_to_pid(peer) != g_ascii_strtoll(pid, NULL, 10)) return -1;
#else
    struct ucred peer;
    socklen_t len = sizeof peer;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &len) ||
        peer.uid != getuid() || peer.pid != g_ascii_strtoll(pid, NULL, 10)) return -1;
#endif
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) == 0) return fd;
#endif
    return -1;
}

#if defined(__linux__) || defined(__APPLE__)
typedef struct {
    cairo_surface_t *surface;
    void *pixels;
    size_t bytes;
    int fd;
    guint32 ticket;
} FrameSlot;

static FrameSlot slots[3];

static void clear_slots(void) {
    for (unsigned i = 0; i < G_N_ELEMENTS(slots); i++) {
        FrameSlot *slot = &slots[i];
        if (!slot->surface) continue;
        cairo_surface_destroy(slot->surface);
        munmap(slot->pixels, slot->bytes);
        close(slot->fd);
        *slot = (FrameSlot){0};
    }
}

static gboolean init_slot(FrameSlot *slot, int width, int height, int scale) {
    int stride = frame_stride(width);
    size_t bytes = (size_t)stride*height;
    int fd = frame_open();
    if (fd < 0) return FALSE;
    void *pixels = MAP_FAILED;
    if (!ftruncate(fd, bytes)) pixels = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) goto fail;
#ifdef __linux__
    if (fcntl(fd, F_ADD_SEALS, FRAME_SEALS) < 0) goto fail;
#endif
    cairo_surface_t *s = cairo_image_surface_create_for_data(pixels, CAIRO_FORMAT_ARGB32,
                                                             width, height, stride);
    if (cairo_surface_status(s)) { cairo_surface_destroy(s); goto fail; }
    cairo_surface_set_device_scale(s, scale, scale);
    *slot = (FrameSlot){.surface=s, .pixels=pixels, .bytes=bytes, .fd=fd};
    return TRUE;
fail:
    if (pixels != MAP_FAILED) munmap(pixels, bytes);
    close(fd);
    return FALSE;
}

// Paint WebKit's current backing store directly into a reusable frame. A
// slot remains read-only to us until the terminal releases that exact ticket.
static gboolean draw_frame(GtkWidget *view) {
    int scale = gtk_widget_get_scale_factor(view);
    int width = gtk_widget_get_allocated_width(view)*scale;
    int height = gtk_widget_get_allocated_height(view)*scale;
    if (width < 1 || height < 1 || width > 16384 || height > 16384 ||
        (gsize)width*height > 4096*4096) return FALSE;
    for (int n = 0; n < 32; n++) {
        guint32 ticket;
        if (recv(page.channel, &ticket, sizeof ticket, MSG_DONTWAIT) != sizeof ticket) break;
        for (unsigned i = 0; i < G_N_ELEMENTS(slots); i++)
            if (slots[i].ticket == ticket) slots[i].ticket = 0;
    }
    if (slots[0].surface && (cairo_image_surface_get_width(slots[0].surface) != width ||
        cairo_image_surface_get_height(slots[0].surface) != height)) {
        g_clear_pointer(&page.previous, cairo_surface_destroy);
        clear_slots();
    }
    FrameSlot *slot = NULL;
    for (unsigned i = 0; i < G_N_ELEMENTS(slots); i++) {
        if (!slots[i].ticket && (!slots[i].surface || slots[i].surface != page.previous)) {
            slot = &slots[i];
            break;
        }
    }
    if (!slot) return TRUE; // Backpressure: skip this frame instead of queuing latency.
    if (!slot->surface && !init_slot(slot, width, height, scale)) return FALSE;
    cairo_t *cr = cairo_create(slot->surface);
    gtk_widget_draw(view, cr);
    cairo_destroy(cr);
    cairo_surface_flush(slot->surface);
#ifdef __linux__
    // Leave the loading toolbar in place while WebKit only has a blank
    // white backing store. Always present white once the page has loaded.
    if (host_app && !page.previous && webkit_web_view_is_loading(WEBKIT_WEB_VIEW(view))) {
        const guint8 *pixels = slot->pixels;
        if (*pixels == 0xff && !memcmp(pixels, pixels+1, slot->bytes-1)) return TRUE;
    }
#endif
    if (page.previous && !memcmp(cairo_image_surface_get_data(page.previous), slot->pixels, slot->bytes))
        return TRUE;
    if (resized) return TRUE;
    guint32 token = ++page.ticket;
    if (!token) token = ++page.ticket;
    FrameMessage message = {.id=page.id, .ticket=token};
#ifdef __APPLE__
    message.width = width;
    message.height = height;
#endif
    if (frame_send(page.channel, message, slot->fd)) return FALSE;
    slot->ticket = token;
    printf("\033[%d;1H\033_Ga=T,t=h,f=32,C=1,q=2,i=%u,s=%d,v=%d,c=%d,r=%d;\033\\\033[%d;1H",
           page.top, page.id, width, height, page.cols, page.rows, page.top + page.rows);
    fflush(stdout);
    g_clear_pointer(&page.previous, cairo_surface_destroy);
    page.previous = cairo_surface_reference(slot->surface);
    page.motion_until = g_get_monotonic_time() + 400000;
    return TRUE;
}
#endif

static gboolean send_frame(const guint8 *pixels, int w, int h, int stride) {
    GString *out = page.encode(pixels, w, h, stride, page.cols, page.rows, page.id);
    if (!out) return FALSE;
    printf("\033[%d;1H", page.top);
    fwrite(out->str, 1, out->len, stdout);
    g_string_free(out, TRUE);
    return TRUE;
}

static void captured(GObject *source, GAsyncResult *res, gpointer data) {
    (void)data;
    page.busy = FALSE;
    cairo_surface_t *surface = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(source), res, NULL);
    Tab *t = current_tab();
    if (!surface) {
        if (++page.failures >= 10) { page.result = 1; stop(NULL); }
        return;
    }
    page.failures = 0;
    if (!t || t->view != source || !page.top || page.hidden) goto done;
    struct winsize size;
    if (resized || ioctl(0, TIOCGWINSZ, &size) || size_changed(size)) goto done;
    int w = cairo_image_surface_get_width(surface), h = cairo_image_surface_get_height(surface);
    int stride = cairo_image_surface_get_stride(surface);
    cairo_surface_flush(surface);
    const guint8 *pixels = cairo_image_surface_get_data(surface);
    if (!pixels || !w || !h) goto done;
    gsize bytes = (gsize)stride*h;
    if (page.previous && cairo_image_surface_get_stride(page.previous) == stride &&
        cairo_image_surface_get_height(page.previous) == h &&
        !memcmp(cairo_image_surface_get_data(page.previous), pixels, bytes)) goto done;
    if (!send_frame(pixels, w, h, stride)) { page.result = 1; stop(NULL); goto done; }
    printf("\033[%d;1H", page.top + page.rows);
    fflush(stdout);
    // Hidden GTK hosts may never emit draw while video is playing. Keep
    // sampling at display speed during motion, then idle on static pages.
    page.motion_until = g_get_monotonic_time() + 400000;
    g_clear_pointer(&page.previous, cairo_surface_destroy);
    page.previous = cairo_surface_reference(surface);
    if (page.once) stop(NULL);
done:
    cairo_surface_destroy(surface);
}

static gboolean redraw(GtkWidget *view, cairo_t *cr, gpointer data) {
    (void)view; (void)cr; (void)data;
    if (!page.busy) page.dirty = TRUE;
    return FALSE;
}

// A cross-origin player owns its own DOM. Each frame tracks its own media
// in an isolated world. Only the suspend/resume signal crosses frame boundaries.
void inline_media(WebKitUserContentManager *manager) {
    if (page.tab_fd < 0) return;
    static const char code[] =
        "(() => {"
        " const playing = new Set();"
        " function hold(m) {"
        "   if (m instanceof HTMLMediaElement && !m.paused && !m.ended) { playing.add(m); m.pause() }"
        " }"
        " const onplay = e => hold(e.target);"
        " function change(suspend) {"
        "   if (suspend) {"
        "     document.addEventListener('play', onplay, true);"
        "     document.querySelectorAll('audio,video').forEach(hold);"
        "   } else {"
        "     document.removeEventListener('play', onplay, true);"
        "     for (const m of playing) if (m.isConnected && m.paused && !m.ended)"
        "       m.play().catch(() => {});"
        "     playing.clear();"
        "   }"
        "   for (let i = 0; i < frames.length; i++)"
        "     frames[i].postMessage(suspend ? 'haxterminal:suspend' : 'haxterminal:resume', '*');"
        " }"
        " if (self === top) globalThis.haxTerminalMedia = change;"
        " else addEventListener('message', e => {"
        "   if (!e.isTrusted || e.source !== parent) return;"
        "   if (e.data === 'haxterminal:suspend') change(true);"
        "   if (e.data === 'haxterminal:resume') change(false);"
        " });"
        "})()";
    WebKitUserScript *script = webkit_user_script_new_for_world(code, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, "haxterminal.media", NULL, NULL);
    webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
}

static void suspend_media(Tab *t, gboolean suspend) {
    const char *js = suspend ? "haxTerminalMedia(true)" : "haxTerminalMedia(false)";
    if (suspend) page.muted = webkit_web_view_get_is_muted(t->view);
    webkit_web_view_set_is_muted(t->view, suspend || page.muted);
    webkit_web_view_evaluate_javascript(t->view, js, -1, "haxterminal.media", NULL, NULL, NULL, NULL);
    if (suspend) gtk_widget_unmap(GTK_WIDGET(t->view));
    else gtk_widget_map(GTK_WIDGET(t->view));
}

static gboolean tick(gpointer data);

static guint start_timer(void) {
    // Quartz timers can miss a 60 Hz update when a 16 ms poll lands just
    // before WebKit paints. Static pages retain the 200 ms sampling limit.
#ifdef __APPLE__
    const guint interval = 12;
#else
    const guint interval = 16;
#endif
    return g_timeout_add(page.channel >= 0 ? interval : 33, tick, NULL);
}

#ifdef __linux__
// Inline WebKit has a realized but unmapped host, so it never receives
// GTK's normal window focus events when the terminal pane gains focus.
static void inline_focus(gboolean focused) {
    Tab *t = current_tab();
    if (!t || page.once || focused == gtk_window_has_toplevel_focus(GTK_WINDOW(host_window))) return;
    if (focused) {
        // WebKit routes gamepads only to a visible view in a focused
        // toplevel. Use GtkWidget's show implementation to set visibility
        // without GtkWindow's automatic mapping of the native window.
        if (!gtk_widget_get_visible(host_window))
            GTK_WIDGET_CLASS(g_type_class_peek(GTK_TYPE_WIDGET))->show(host_window);
        gtk_widget_grab_focus(GTK_WIDGET(t->view));
    }
    GdkEvent *event = gdk_event_new(GDK_FOCUS_CHANGE);
    event->focus_change.window = g_object_ref(gtk_widget_get_window(host_window));
    event->focus_change.in = focused;
    gtk_widget_send_focus_change(host_window, event);
    gdk_event_free(event);
}
#endif

static void background(Tab *t, gboolean suspend) {
    if (page.hidden) return;
    if (page.tab_fd < 0) { stop(NULL); return; }
    const char *name = host_app ? str(host_app, "keyword") : "web";
    g_autofree char *message = g_strdup_printf("%c%s", suspend ? 'S' : 'B', name);
    if (send(page.tab_fd, message, strlen(message), MSG_DONTWAIT) < 0) return;
    g_source_remove(page.timer);
    page.timer = 0;
#ifdef __linux__
    inline_focus(FALSE);
#endif
    page.hidden = TRUE;
    page.suspended = suspend;
    if (suspend) suspend_media(t, TRUE);
}

static gboolean resume_tab(int fd, GIOCondition cond, gpointer data) {
    (void)data;
    char action;
    if (cond & (G_IO_HUP | G_IO_ERR) || recv(fd, &action, 1, MSG_DONTWAIT) != 1)
        return G_SOURCE_REMOVE;
#ifdef __linux__
    if (action == 'F' || action == 'U') inline_focus(action == 'F' && !page.hidden);
#endif
    if (action == 'C' || action == 'G')
        page.renderer = action == 'G' ? " OpenGL " : " Cairo  ";
    if (action == 'R' && page.hidden) {
        Tab *t = current_tab();
        if (!t) return stop(NULL);
        if (page.suspended) suspend_media(t, FALSE);
        page.hidden = page.suspended = FALSE;
#ifdef __linux__
        send(fd, "?", 1, MSG_DONTWAIT);
#endif
        page.hover = page.pressed = 0;
        page.dirty = TRUE;
        page.deadline = g_get_monotonic_time() + 3000000;
        g_clear_pointer(&page.status, g_free);
        page.timer = start_timer();
    }
    return G_SOURCE_CONTINUE;
}

static gboolean tick(gpointer data) {
    (void)data;
    Tab *t = current_tab();
    if (!t || browser.quitting) return stop(NULL);
    struct winsize size;
    if (ioctl(0, TIOCGWINSZ, &size)) { page.result = 1; return stop(NULL); }
    // A split can temporarily collapse while its divider is being dragged.
    if (size.ws_col < 2 || size.ws_row < 2 || size.ws_col > 4096 ||
        size.ws_xpixel < size.ws_col || size.ws_ypixel < size.ws_row)
        return G_SOURCE_CONTINUE;
    gint64 now = g_get_monotonic_time();
    if (page.cols && !page.top) {
        if (now > page.deadline) { page.result = 1; return stop(NULL); }
        return G_SOURCE_CONTINUE;
    }
    if (resized || size_changed(size)) {
        if (page.busy) return G_SOURCE_CONTINUE;
        resized = 0;
        resize_page(size);
        if (page.top && !page.once) toolbar(t);
        // Let GTK allocate the new WebKit viewport before requesting a frame.
        return G_SOURCE_CONTINUE;
    }
    if (!page.once) toolbar(t);
    if (t->load_error) { page.result = 1; return stop(NULL); }
    if (page.once && (view_loading(t) || !*uri(t))) return G_SOURCE_CONTINUE;
    // Poll for the first app frame more often than an idle page.
    gint64 interval = host_app && !page.previous ? 50000 : 200000;
    if (!page.busy && (page.dirty || now < page.motion_until || now - page.last >= interval)) {
        page.busy = TRUE;
        page.dirty = FALSE;
        page.last = now;
#if defined(__linux__) || defined(__APPLE__)
        // WebKit can queue another layout after navigation without a PTY
        // resize. The unmapped host has no normal GTK layout pass, and
        // gtk_widget_draw refuses to paint while allocation is pending.
        GtkAllocation viewport;
        gtk_widget_get_allocation(host_page, &viewport);
        gtk_widget_size_allocate(host_page, &viewport);
        if (page.channel >= 0) {
            if (draw_frame(GTK_WIDGET(t->view))) {
                page.busy = FALSE;
                return G_SOURCE_CONTINUE;
            }
            page.channel = -1;
            g_clear_pointer(&page.previous, cairo_surface_destroy);
            clear_slots();
        }
#endif
        webkit_web_view_get_snapshot(t->view, WEBKIT_SNAPSHOT_REGION_VISIBLE,
                                     WEBKIT_SNAPSHOT_OPTIONS_NONE, NULL, captured, NULL);
    }
    return G_SOURCE_CONTINUE;
}

void host_event(GtkWidget *widget, GdkEvent *event) {
#if defined(__linux__) || defined(__APPLE__)
    // gtk_widget_event drops input to children of an unmapped toplevel.
    // Forward terminal events only to the inline WebKit widget.
    if (inline_view) {
        const char *signal;
        switch (event->type) {
        case GDK_MOTION_NOTIFY: signal = "motion-notify-event"; break;
        case GDK_BUTTON_PRESS: signal = "button-press-event"; break;
        case GDK_BUTTON_RELEASE: signal = "button-release-event"; break;
        case GDK_SCROLL: signal = "scroll-event"; break;
        case GDK_KEY_PRESS: signal = "key-press-event"; break;
        case GDK_KEY_RELEASE: signal = "key-release-event"; break;
        default: return;
        }
        gboolean handled;
        g_signal_emit_by_name(widget, signal, event, &handled);
        return;
    }
#endif
    gtk_widget_event(widget, event);
}

static void perform(Tab *t, int action) {
    page.command = action == PROMPT;
    page.invalid = FALSE;
    page.line[0] = 0;
    switch (action) {
    case DRAWER:
        if (page.tab_fd >= 0 && !page.hidden) send(page.tab_fd, "D", 1, MSG_DONTWAIT);
        break;
    case BACKGROUND: background(t, FALSE); break;
    case SUSPEND: background(t, TRUE); break;
    case RENDERER: send(page.tab_fd, "G", 1, MSG_DONTWAIT); break;
    case BACK: view_back(t); break;
    case FORWARD: view_forward(t); break;
    case RELOAD:
        if (page.local_url && eq(uri(t), page.local_url)) {
            if (!load_local(t)) { page.result = 1; stop(NULL); }
        } else view_reload(t);
        break;
    case CLOSE: stop(NULL); break;
    }
    if (!page.hidden) toolbar(t);
}

static void command_key(Tab *t, gunichar c) {
    static const struct { const char *name; int action; } commands[] = {
        {"bg", BACKGROUND}, {"background", BACKGROUND}, {"shell", DRAWER},
        {"suspend", SUSPEND}, {"sus", SUSPEND}, {"back", BACK}, {"forward", FORWARD},
        {"reload", RELOAD}, {"renderer", RENDERER}, {"q", CLOSE}, {"quit", CLOSE}, {"close", CLOSE}
    };
    size_t n = strlen(page.line);
    page.invalid = FALSE;
    if (c == '\r' || c == '\n') {
        for (guint i = 0; i < G_N_ELEMENTS(commands); i++)
            if (eq(page.line, commands[i].name) && (commands[i].action != RENDERER || page.renderer)) {
                perform(t, commands[i].action);
                return;
            }
        page.invalid = TRUE;
    } else if (c == 127 || c == 8) {
        if (n) page.line[n-1] = 0;
        else page.command = FALSE;
    } else if (c == 21) page.line[0] = 0; // Ctrl+U
    else if (c == 3 || c == 27) page.command = FALSE;
    else if (c >= 32 && c < 127 && n < sizeof page.line - 1) {
        page.line[n] = c;
        page.line[n+1] = 0;
    }
    toolbar(t);
}

// A lone Esc is deferred to distinguish it from a split CSI sequence.
static gboolean escape_key(gpointer data) {
    (void)data;
    page.escape = 0;
    g_string_truncate(page.input, 0);
    Tab *t = current_tab();
    if (!t) return stop(NULL);
    if (page.command) command_key(t, 27);
    else perform(t, BACKGROUND);
    return G_SOURCE_REMOVE;
}

static void pointer(Tab *t, int code, int x, int y, gboolean release) {
    if (!page.top || page.once || resized || page.hidden || page.command) return;
    x--;
    y -= 1 + (page.top-1)*page.ch;
    int width = page.cols*page.cw, height = page.rows*page.ch;
    gboolean outside = x < 0 || x >= width || y < 0 || y >= height;
    int hover = y >= height && y < height + page.ch ? button_at(x/page.cw) : 0;
    if (page.hover != hover) {
        page.hover = hover;
        toolbar(t);
    }
    if (code == 0) {
        if (!release) page.pressed = hover;
        else if (page.pressed) {
            int pressed = page.pressed;
            page.pressed = 0;
            if (hover == pressed) {
                perform(t, hover);
            }
            return;
        }
    }
    // Forward motion and drag release outside the viewport to clear :hover
    // and release any captured pointer. Never begin a click outside it.
    if (outside && !(code & 32) && !release) return;
    GtkWidget *w = GTK_WIDGET(t->view);
    if (!gtk_widget_get_mapped(w)) return;
    double px = (double)x*gtk_widget_get_allocated_width(w)/width;
    double py = (double)y*gtk_widget_get_allocated_height(w)/height;
    guint state = (code & 16 ? GDK_CONTROL_MASK : 0) | (code & 8 ? GDK_MOD1_MASK : 0);
    guint32 time = g_get_monotonic_time()/1000;
    GdkEvent *event;
    if (code & 64) {
        event = gdk_event_new(GDK_SCROLL);
        event->scroll.x = px; event->scroll.y = py;
        event->scroll.direction = code & 1 ? GDK_SCROLL_DOWN : GDK_SCROLL_UP;
        event->scroll.state = state;
        event->scroll.time = time;
    } else if (code & 32) {
        event = gdk_event_new(GDK_MOTION_NOTIFY);
        event->motion.x = px; event->motion.y = py;
        event->motion.state = state | ((code & 3) == 0 ? GDK_BUTTON1_MASK : 0);
        event->motion.time = time;
    } else {
        if ((code & 3) != 0) return;
        gtk_widget_grab_focus(w);
        event = gdk_event_new(release ? GDK_BUTTON_RELEASE : GDK_BUTTON_PRESS);
        event->button.x = px; event->button.y = py;
        event->button.button = 1;
        event->button.time = time;
        event->button.state = state | (release ? GDK_BUTTON1_MASK : 0);
    }
    event->any.window = g_object_ref(gtk_widget_get_window(w));
    GdkSeat *seat = gdk_display_get_default_seat(gtk_widget_get_display(w));
    gdk_event_set_device(event, gdk_seat_get_pointer(seat));
    host_event(w, event);
    gdk_event_free(event);
    page.dirty = TRUE;
}

static void sequence(Tab *t, const char *s) {
    int code, x, y;
    char end;
    if (sscanf(s, "<%3d;%6d;%6d%c", &code, &x, &y, &end) == 4 && (end == 'm' || end == 'M')) {
        pointer(t, code, x, y, end == 'm');
    } else if (!page.top && sscanf(s, "%5d;%5d%c", &y, &x, &end) == 3 && end == 'R' &&
               x == 1 && y > 0 && y < 65536) {
        page.top = y;
        page.dirty = TRUE;
#ifdef __linux__
        // The cursor reply confirms the PTY has processed mouse mode and
        // will forward focus changes. Older terminals ignore this query.
        if (page.tab_fd >= 0) send(page.tab_fd, "?", 1, MSG_DONTWAIT);
#endif
    } else if (eq(s, "200~")) page.paste = TRUE;
    else if (eq(s, "201~")) page.paste = FALSE;
    else if (page.command || page.hidden) return;
    else if (eq(s, "19~") && page.agent) toggle_agent();
    else {
        static const char *keys[][2] = {{"A","Up"},{"B","Down"},{"C","Right"},{"D","Left"},
            {"H","Home"},{"F","End"},{"3~","Delete"},{"5~","Page_Up"},{"6~","Page_Down"}};
        for (guint i = 0; i < G_N_ELEMENTS(keys); i++)
            if (eq(s, keys[i][0])) view_press(t, keys[i][1]);
    }
}

static gboolean read_input(int fd, GIOCondition cond, gpointer data) {
    (void)data;
    char buf[4096];
    if (cond & (G_IO_HUP | G_IO_ERR)) return stop(NULL);
    ssize_t count = read(fd, buf, sizeof buf);
    if (count <= 0) return stop(NULL);
    if (page.escape) { g_source_remove(page.escape); page.escape = 0; }
    GString *input = page.input;
    if (browser.dialog) return G_SOURCE_CONTINUE;
    g_string_append_len(input, buf, count);
    gsize pos = 0;
    while (pos < input->len) {
        Tab *t = current_tab();
        if (!t) return stop(NULL);
        const char *s = input->str + pos;
        gsize left = input->len - pos;
        if (page.paste && *s != 27) {
            gsize n = 0;
            while (n < left && s[n] != 27) n++;
            const char *end;
            if (!g_utf8_validate(s, n, &end)) {
                if (n == left && g_utf8_get_char_validated(end, s+n-end) == (gunichar)-2) {
                    n = end-s;
                    if (!n) break;
                }
            }
            g_autofree char *text = g_utf8_make_valid(s, n);
            if (!page.command && !page.hidden)
                webkit_web_view_execute_editing_command_with_argument(t->view, "InsertText", text);
            page.dirty = TRUE;
            pos += n;
            continue;
        }
        if (*s == 3 && !page.command) return stop(NULL);
        if (*s == 27) {
            if (left == 1) { page.escape = g_timeout_add(35, escape_key, NULL); break; }
            if (s[1] != '[' && s[1] != 'O') {
                if (page.command) command_key(t, 27);
                else perform(t, BACKGROUND);
                pos++;
                continue;
            }
            gsize i = 2;
            while (i < left && i < 64 && s[i] >= ' ' && s[i] <= '?') i++;
            if (i == left && i < 64) break;
            if (i < 64) {
                g_autofree char *seq = g_strndup(s + 2, i-1);
                sequence(t, seq);
            }
            pos += i+1;
        } else {
            gunichar c = g_utf8_get_char_validated(s, left);
            if (c == (gunichar)-2 && *s) break;
            if (c == (gunichar)-1 || !*s) { pos++; continue; }
            pos += g_utf8_next_char(s) - s;
            if (page.hidden) continue;
            if (page.command) { command_key(t, c); continue; }
            if (page.tab_fd >= 0) {
                if ((c == ':' && app.mode == NORMAL) || c == 15) { perform(t, PROMPT); continue; }
                if (c == 26) { perform(t, SUSPEND); continue; }
            }
            if (c == '\r' || c == '\n') view_press(t, "Return");
            else if (c == '\t') view_press(t, "Tab");
            else if (c == 127 || c == 8) view_press(t, "BackSpace");
            else if (c >= 128) {
                g_autofree char *text = g_strndup(s, g_utf8_next_char(s)-s);
                webkit_web_view_execute_editing_command_with_argument(t->view, "InsertText", text);
            } else if (c >= 32) {
                const char *name = gdk_keyval_name(gdk_unicode_to_keyval(c));
                if (name) view_press(t, name);
            }
            page.dirty = TRUE;
        }
    }
    g_string_erase(input, 0, pos);
    return G_SOURCE_CONTINUE;
}

static gboolean timeout_print(gpointer data) {
    page.result = 1;
    return stop(data);
}

static void discard_temp(GFile *file) {
    g_autoptr(GFileEnumerator) entries = g_file_enumerate_children(file, "standard::name,standard::type",
        G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
    GFileInfo *info;
    while (entries && (info = g_file_enumerator_next_file(entries, NULL, NULL))) {
        g_autoptr(GFile) child = g_file_enumerator_get_child(entries, info);
        if (g_file_info_get_file_type(info) == G_FILE_TYPE_DIRECTORY) discard_temp(child);
        else g_file_delete(child, NULL, NULL);
        g_object_unref(info);
    }
    g_file_delete(file, NULL, NULL);
}

static char *default_app_profile(void) {
    const char *name = g_getenv("HAXCHAFA_PROFILE");
    if (name && *name) return g_strdup(name);
    // Do not cache GLib's config directory before agent and one-shot views
    // switch XDG_CONFIG_HOME to their temporary directory.
    const char *config = g_getenv("XDG_CONFIG_HOME");
    g_autofree char *path = config && *config
        ? g_build_filename(config, "haxterminal", "app-profile", NULL)
        : g_build_filename(g_get_home_dir(), ".config", "haxterminal", "app-profile", NULL);
    char *value = NULL;
    if (g_file_get_contents(path, &value, NULL, NULL)) return g_strstrip(value);
    return g_strdup(HAX_DEFAULT_PROFILE);
}

// Only the installed app records are read from the source browser profile.
// Clear the catalog context before browser_start initializes its own profile.
static JsonObject *catalog(const char *profile, const char *query, const char *target,
                           gboolean plain, FrameEncoder symbols) {
    if (!*profile || strlen(profile) > 40 ||
        strspn(profile, G_CSET_A_2_Z G_CSET_a_2_z G_CSET_DIGITS "_-") != strlen(profile))
        return failure("Invalid Haxbrowser profile name");
    browser.profile = g_strdup(profile);
    browser.dir = g_build_filename(g_get_user_data_dir(), "haxbrowser", profile, NULL);
    JsonObject *info = inline_lookup(query, target);
    if (!query && !has(info, "error")) print_apps(info, plain ? NULL : page.encode, symbols);
    g_clear_pointer(&browser.dir, g_free);
    g_clear_pointer(&browser.profile, g_free);
    return info;
}

int hax_html_v2(int argc, char **argv, FrameEncoder encode_frame, FrameEncoder symbols) {
    setlocale(LC_ALL, "");
    g_set_prgname("haxchafa");
    g_autofree char *agent = NULL, *profile = NULL, *query = NULL;
    gboolean listing = FALSE, plain = FALSE, desktop = FALSE;
    page.limit = 4096;
    page.ticket = g_random_int();
    page.id = g_random_int_range(1, 1 << 24);
    page.encode = encode_frame;
    GOptionEntry opts[] = {
        {"desktop", 0, 0, G_OPTION_ARG_NONE, &desktop, "Open the same app in a Haxbrowser window", NULL},
        {"shared", 0, 0, G_OPTION_ARG_NONE, &shared_profile, "Use the Haxbrowser profile for site data and saved logins", NULL},
        {"apps", 0, 0, G_OPTION_ARG_NONE, &listing, "List installed Haxbrowser apps", NULL},
        {"plain", 0, 0, G_OPTION_ARG_NONE, &plain, "List apps as plain text without logos", NULL},
        {"app", 0, 0, G_OPTION_ARG_STRING, &query, "Launch an installed web app inline", "KEYWORD"},
        {"profile", 0, 0, G_OPTION_ARG_STRING, &profile, "Override HAXCHAFA_PROFILE or the configured app profile", "NAME"},
        {"rows", 0, 0, G_OPTION_ARG_INT, &page.limit, "Maximum page height in terminal rows", "N"},
        {"print", 0, 0, G_OPTION_ARG_NONE, &page.once, "Print a single frame and exit", NULL},
        {"agent", 0, 0, G_OPTION_ARG_STRING, &agent, "Enable haxctl on this profile", "NAME"},
        {0}
    };
    const char *usage = argc > 1 && !strcmp(argv[1], "--apps") ? "--apps" :
                        argc > 1 && !strcmp(argv[1], "--app") ? "[PATH|URL]" : "URL|FILE|--demo";
    g_autoptr(GOptionContext) parser = g_option_context_new(usage);
    g_option_context_add_main_entries(parser, opts, NULL);
    g_autoptr(GError) err = NULL;
    if (argc == 3 && !strcmp(argv[1], "--app") && !strcmp(argv[2], "--help")) {
        g_autofree char *help = g_option_context_get_help(parser, TRUE, NULL);
        g_print("%s", help);
        return 0;
    }
    if (!g_option_context_parse(parser, &argc, &argv, &err) ||
        (plain && !listing) || (listing && (query || argc != 1 || agent || page.once)) ||
        (query && argc > 2) || (!listing && !query && (argc != 2 || profile)) ||
        page.limit < 1 || page.limit > 4096) {
        g_printerr("Usage: haxchafa --html [--rows N] [--print] [--agent NAME] URL|FILE|--demo\n"
                   "       haxchafa --apps [--plain] [--profile NAME]\n"
                   "       haxchafa --app KEYWORD [--desktop] [--shared] [--profile NAME] [PATH|URL]\n");
        return 2;
    }
    if ((shared_profile || desktop) && (!query || agent || page.once || g_getenv("HAXTERMINAL_AGENT"))) {
        g_printerr("Shared and desktop modes require --app without agent control or --print.\n");
        return 2;
    }
    page.agent = agent != NULL;
    g_autofree char *file = NULL, *url = NULL;
    g_autoptr(JsonObject) info = NULL;
    if (listing || query) {
        if (!profile) profile = default_app_profile();
        info = catalog(profile, query, argc == 2 ? argv[1] : NULL, plain, symbols);
        if (has(info, "error")) {
            g_printerr("haxchafa: %s. Try haxchafa --apps\n", str(info, "error"));
            return 2;
        }
        if (listing) return 0;
        host_app = info;
        // Use the catalog profile for saved passwords. Private pages,
        // one-shot renders and sessions with agent input never attach autofill.
        app_logins = !agent && !page.once && !g_getenv("HAXTERMINAL_AGENT");
    } else {
        file = g_canonicalize_filename(argv[1], NULL);
        url = web_url(argv[1]) ? g_strdup(argv[1]) :
            g_file_test(file, G_FILE_TEST_IS_REGULAR) ? g_filename_to_uri(file, NULL, NULL) : NULL;
        if (!url) { g_printerr("Expected an existing HTML file or HTTP(S) URL\n"); return 2; }
    }
    struct winsize size;
    if (!desktop && (!isatty(1) || tcgetattr(0, &page.saved) || ioctl(0, TIOCGWINSZ, &size) ||
        size.ws_row < 2 || size.ws_col < 2 || size.ws_xpixel < size.ws_col ||
        size.ws_ypixel < size.ws_row)) {
        g_printerr("haxchafa --html needs an interactive Kitty-capable terminal with pixel size\n");
        return 2;
    }
    g_autofree char *root = g_dir_make_tmp("hax-page-XXXXXX", NULL);
    if (!root) return 1;
    g_autoptr(GFile) temp = g_file_new_for_path(root);
    if (!app_logins) g_setenv("XDG_CONFIG_HOME", root, TRUE);
    if (!host_app) g_setenv("XDG_DATA_HOME", root, TRUE);
    // Isolate the control socket without hiding Wayland and session D-Bus.
    if (!agent && !shared_profile) host_runtime = root;
    umask(0077);
    signal(SIGPIPE, SIG_IGN);
    // WebKit helpers inherit stderr. Diagnostics must not interleave with
    // Kitty packets on a shared PTY. Keep redirected diagnostics intact.
    int logfd = dup(2);
    if (logfd >= 0) fcntl(logfd, F_SETFD, FD_CLOEXEC);
    if (isatty(2) && !freopen("/dev/null", "w", stderr)) {
        discard_temp(temp);
        return 1;
    }
    page.tab_fd = desktop || page.once ? -1 : tab_channel();
    page.channel = desktop || page.once ? -1 : frame_channel();
#ifdef __linux__
    if (!desktop && page.channel < 0) g_setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", TRUE);
#endif
    gtk_init(NULL, NULL);
#ifdef __linux__
    // Full Xft hinting rounds WebKit's glyph advances at 1x. Limit the
    // adjustment to the inline process and preserve disabled hinting.
    if (!desktop) {
        GtkSettings *settings = gtk_settings_get_default();
        g_autofree char *style = NULL;
        g_object_get(settings, "gtk-xft-hintstyle", &style, NULL);
        if (!style || eq(style, "hintfull") || eq(style, "hintmedium"))
            g_object_set(settings, "gtk-xft-hintstyle", "hintslight", NULL);
    }
#endif
    if (!desktop) {
        inline_view = TRUE;
#if defined(__linux__) || defined(__APPLE__)
        // WebKit defers media loading in GtkOffscreenWindow. Use a real
        // toplevel for the widget hierarchy, but only map its child.
        host_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_widget_realize(host_window);
#else
        host_window = gtk_offscreen_window_new();
#endif
        host_page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(host_window), host_page);
    }
    char *name = app_logins ? profile : agent ? agent : "inline";
    char *args[] = {"haxchafa", "--profile", name, NULL, NULL, NULL};
    int n = 3;
    if (!host_app) args[n++] = "--private";
    if (!agent) args[n++] = "--paused";
    page.result = browser_start(n, args);
    if (!page.result && desktop) {
        g_unix_signal_add(SIGTERM, stop, NULL);
        g_unix_signal_add(SIGHUP, stop, NULL);
        gtk_main();
        if (win) quit_browser(FALSE);
        haxbrowser_v2.shutdown();
    } else if (!page.result) {
        gtk_notebook_set_show_tabs(book(), FALSE);
        gtk_widget_hide(app.bar);
#if defined(__linux__) || defined(__APPLE__)
        gtk_widget_map(host_page);
#endif
        g_signal_connect(current_tab()->view, "draw", G_CALLBACK(redraw), NULL);
        if (url && web_url(url)) load_url(current_tab(), url);
        else if (url) {
            page.local_file = file;
            page.local_url = url;
            if (!load_local(current_tab())) { page.result = 1; goto done; }
        }
        page.input = g_string_new(NULL);
        struct termios raw = page.saved;
        cfmakeraw(&raw);
        g_unix_signal_add(SIGINT, stop, NULL);
        signal(SIGWINCH, window_changed);
        g_unix_signal_add(SIGHUP, stop, NULL);
        g_unix_signal_add(SIGTERM, stop, NULL);
        if (page.tab_fd >= 0) g_unix_fd_add(page.tab_fd, G_IO_IN|G_IO_HUP|G_IO_ERR, resume_tab, NULL);
        g_unix_fd_add(0, G_IO_IN|G_IO_HUP|G_IO_ERR, read_input, NULL);
        page.timer = start_timer();
        if (page.once) g_timeout_add_seconds(30, timeout_print, NULL);
        atexit(restore);
        if (tcsetattr(0, TCSAFLUSH, &raw) == 0) {
            page.active = TRUE;
            printf("\033[?25l\033[?2004h\033[?1016h\033[?1003h");
            gtk_main();
            restore();
        } else page.result = 1;
done:
        g_clear_pointer(&page.previous, cairo_surface_destroy);
#if defined(__linux__) || defined(__APPLE__)
        clear_slots();
#endif
        gtk_widget_destroy(host_window);
        haxbrowser_v2.shutdown();
    }
    if (page.result && shared_profile)
        dprintf(logfd, "Cannot open shared profile %s. Close other windows using this profile and check the connection.\n", name);
    else if (page.result) dprintf(logfd, host_app ?
        "haxchafa: cannot launch app. Check the connection or close its other terminal session.\n" :
        "haxchafa: cannot open or render the page\n");
    close(logfd);
    discard_temp(temp);
    return page.result;
}

// Older haxchafa executables provide only the Kitty encoder.
int hax_html_v1(int argc, char **argv, FrameEncoder encode_frame) {
    return hax_html_v2(argc, argv, encode_frame, NULL);
}
