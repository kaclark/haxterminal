// End-to-end Quartz checks of the actual view, including the notebook chrome.
#include "app.h"
#import <gdk/quartz/gdkquartz-cocoa-access.h>
#include <Carbon/Carbon.h>
#import <QuartzCore/QuartzCore.h>

extern int terminal_main(int argc, char **argv);
static int step, attempts;
static bool passed, expect_metal;

static void key(NSString *text, unsigned short code, NSEventModifierFlags flags) {
    NSWindow *win = gdk_quartz_window_get_nswindow(gtk_widget_get_window(app.window));
    for (NSEventType type = NSEventTypeKeyDown; type <= NSEventTypeKeyUp; type++) {
        NSEvent *e = [NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:flags
            timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:win.windowNumber
            context:nil characters:text charactersIgnoringModifiers:text isARepeat:NO keyCode:code];
        [NSApp postEvent:e atStart:NO];
    }
}

static NSBitmapImageRep *capture(NSString *path) {
    NSView *view = gdk_quartz_window_get_nswindow(gtk_widget_get_window(app.window)).contentView;
    NSBitmapImageRep *image = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:image];
    NSData *png = [image representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    g_assert_true([png writeToFile:path atomically:YES]);
    return image;
}

static gboolean chafa_test(gpointer data) {
    (void)data;
    if (++attempts > 100) g_error("Chafa did not exit");
    if (app.active->pid) return G_SOURCE_CONTINUE;
    g_assert_cmpint(app.active->status, ==, 0);
    Graphics *g = &app.active->term.graphics[0];
    g_assert_cmpuint(g->images->len, ==, 1);
    NSBitmapImageRep *image = capture(@"build/chafa-window.png");
    unsigned mint = 0;
    for (NSInteger y = 0; y < image.pixelsHigh; y += 8)
        for (NSInteger x = 0; x < image.pixelsWide; x += 8) {
            NSColor *pixel = [image colorAtX:x y:y];
            if (pixel.greenComponent > .7 && pixel.redComponent < .7) mint++;
        }
    g_assert_cmpuint(mint, >, 100);
    passed = true;
    gtk_widget_destroy(app.window);
    return G_SOURCE_REMOVE;
}

// The target is smaller than a cell. A cell-centre approximation misses it.
static gboolean inline_test(gpointer data) {
    (void)data;
    static int full_rows;
    static GPid shell_pid;
    Pane *p = app.panes->data;
    Term *t = &p->term;
    Graphics *g = &t->graphics[0];
    if (++attempts > 130) g_error("Inline page timed out at step %d", step);
    if (!g->images->len) return G_SOURCE_CONTINUE;
    g_assert_cmpuint(g->images->len, ==, 1);
    Image *im = g->images->pdata[0];
    int width = cairo_image_surface_get_width(im->surface);
    int height = cairo_image_surface_get_height(im->surface);
    if (width < 310 || height < 112) return G_SOURCE_CONTINUE;
    if (im->row != 0 || im->rows != t->rows - 1 || im->cols != t->cols) return G_SOURCE_CONTINUE;
    int x = 303, y = 102;
    int stride = cairo_image_surface_get_stride(im->surface);
    unsigned char *pixels = cairo_image_surface_get_data(im->surface);
    int px = x*width/(t->cw*im->cols), py = y*height/(t->ch*im->rows);
    uint32_t color = *(uint32_t *)(pixels + stride*py + px*4);
    x += app.cfg.padding;
    y += app.cfg.padding + im->row*t->ch;
    gboolean handled;
    switch (step) {
    case 0:
        if (color != 0xff334455) return G_SOURCE_CONTINUE;
        gtk_window_resize(GTK_WINDOW(app.window), 520, 306);
        break;
    case 1:
        if (t->cols*t->cw > 520 || t->rows*t->ch > 306) return G_SOURCE_CONTINUE;
        gtk_window_resize(GTK_WINDOW(app.window), 820, 490);
        break;
    case 2: {
        if (t->cols*t->cw < 740 || t->rows*t->ch < 400) return G_SOURCE_CONTINUE;
        if (color != 0xff334455) return G_SOURCE_CONTINUE;
        GdkEventMotion move = {.type=GDK_MOTION_NOTIFY, .x=x, .y=y};
        g_signal_emit_by_name(p->box, "motion-notify-event", &move, &handled);
        break;
    }
    case 3: {
        if (color != 0xffff0066) return G_SOURCE_CONTINUE;
        g_assert_true(app.metal == expect_metal);
        if (expect_metal) {
            NSView *view = (__bridge NSView *)p->metal_view;
            if (!view || view.hidden || p->drawn_serial != im->serial) return G_SOURCE_CONTINUE;
            g_assert_true(g_str_has_prefix(p->gpu_name, "Metal"));
            g_assert_true([view hitTest:NSMakePoint(x, y)] == nil);
            g_assert_cmpint(view.frame.size.width, ==, im->cols*t->cw);
            g_assert_cmpint(view.frame.size.height, ==, im->rows*t->ch);
            g_assert_true(im->shared == !g_getenv("HAXCHAFA_STREAM"));
            g_assert_cmpfloat(view.layer.contentsScale, ==, view.window.backingScaleFactor);
            NSMenu *menu = [NSApp.mainMenu itemWithTitle:@"View"].submenu;
            NSInteger index = [menu indexOfItemWithTitle:@"Use Metal for Inline Images and Video"];
            g_assert_cmpint(index, >=, 0);
            [menu performActionForItemAtIndex:index];
            g_assert_true(!app.metal && view.hidden);
            [menu performActionForItemAtIndex:index];
            g_assert_true(app.metal);
        }
        GdkEventButton click = {.type=GDK_BUTTON_PRESS, .x=x, .y=y, .button=1};
        g_signal_emit_by_name(p->box, "button-press-event", &click, &handled);
        click.type = GDK_BUTTON_RELEASE;
        g_signal_emit_by_name(p->box, "button-release-event", &click, &handled);
        break;
    }
    case 4:
        if (*(uint32_t *)(pixels + stride*110 + 310*4) != 0xff00ffaa) return G_SOURCE_CONTINUE;
        full_rows = t->rows;
        pty_output(":shell\r", 7, p);
        break;
    case 5:
        if (!app.active->drawer || app.active->term.rows != 5 || t->rows >= full_rows)
            return G_SOURCE_CONTINUE;
        g_assert_true(t->mouse && !p->background_title);
        shell_pid = app.active->pid;
        g_assert_cmpint(shell_pid, >, 0);
        key(@"j", kVK_ANSI_J, NSEventModifierFlagCommand);
        break;
    case 6:
        if (app.active != p || t->rows != full_rows) return G_SOURCE_CONTINUE;
        pty_output(":shell\r", 7, p);
        break;
    case 7:
        if (!app.active->drawer) return G_SOURCE_CONTINUE;
        g_assert_cmpint(app.active->pid, ==, shell_pid);
        key(@"w", kVK_ANSI_W, NSEventModifierFlagCommand);
        break;
    case 8:
        if (app.active != p || t->rows != full_rows) return G_SOURCE_CONTINUE;
        key(@"c", kVK_ANSI_C, NSEventModifierFlagControl);
        break;
    case 9:
        if (p->pid) return G_SOURCE_CONTINUE;
        g_assert_cmpint(p->status, ==, 0);
        g_assert_true(!t->mouse && t->cursor && !t->alt);
        passed = true;
        gtk_widget_destroy(app.window);
        return G_SOURCE_REMOVE;
    }
    step++;
    return G_SOURCE_CONTINUE;
}

static int web_tabs(void) {
    g_autoptr(JsonObject) state = browser_api->state();
    if (json_object_get_boolean_member(state, "paused")) return -1;
    JsonArray *tabs = json_object_get_array_member(state, "tabs");
    JsonObject *tab = json_array_get_object_element(tabs, 0);
    return *json_object_get_string_member(tab, "title") ? (int)json_array_get_length(tabs) : 0;
}

static gboolean browser_test(gpointer data) {
    (void)data;
    if (++attempts > 120) g_error("Browser timed out at step %d", step);
    switch (step) {
    case 0:
        key(@"b", kVK_ANSI_B, NSEventModifierFlagCommand);
        break;
    case 1:
        if (!app.browser_page || app.active) return G_SOURCE_CONTINUE;
        g_assert_cmpint(web_tabs(), ==, -1);
        key(@"\uF70B", kVK_F8, NSEventModifierFlagFunction);
        break;
    case 2:
        if (web_tabs() != 1) return G_SOURCE_CONTINUE;
        capture(@"build/browser-window.png");
        key(@"l", kVK_ANSI_L, NSEventModifierFlagCommand);
        break;
    case 3: {
        GtkWidget *input = gtk_window_get_focus(GTK_WINDOW(app.window));
        if (!GTK_IS_ENTRY(input)) return G_SOURCE_CONTINUE;
        g_assert_cmpstr(gtk_entry_get_text(GTK_ENTRY(input)), ==, ":open ");
        key(@"\033", kVK_Escape, 0);
        break;
    }
    case 4:
        key(@"t", kVK_ANSI_T, NSEventModifierFlagControl);
        break;
    case 5:
        if (web_tabs() != 2) return G_SOURCE_CONTINUE;
        key(@"w", kVK_ANSI_W, NSEventModifierFlagCommand);
        break;
    case 6:
        if (web_tabs() != 1) return G_SOURCE_CONTINUE;
        key(@"w", kVK_ANSI_W, NSEventModifierFlagCommand);
        break;
    case 7:
        if (!app.active || app.browser_page) return G_SOURCE_CONTINUE;
        g_assert_cmpint(app.active->id, ==, 1);
        key(@"b", kVK_ANSI_B, NSEventModifierFlagCommand);
        break;
    case 8:
        if (!app.browser_page || app.active || web_tabs() != 1) return G_SOURCE_CONTINUE;
        passed = true;
        gtk_widget_destroy(app.window);
        return G_SOURCE_REMOVE;
    }
    step++;
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv) {
    g_assert_cmpint(argc, ==, 2);
    bool browser = !strcmp(argv[1], "browser");
    expect_metal = !strcmp(argv[1], "metal");
    bool html = expect_metal || !strcmp(argv[1], "inline");
    char *args[] = {"haxterminal", "-c", "NONE", "-d", ".", "-o", "initial_window_width=136c",
        "-o", "initial_window_height=46c", "--hold", expect_metal ? "--" : "--software",
        browser ? "/bin/cat" : html ? "haxchafa" : "chafa",
        browser ? NULL : html ? "--html" : "assets/haxterminal.svg", html ? "tests/inline.html" : NULL, NULL};
    g_unsetenv("KITTY_PID");
    g_timeout_add(100, browser ? browser_test : html ? inline_test : chafa_test, NULL);
    terminal_main(g_strv_length(args), args);
    if (!passed) g_error("Exited at step %d, after %d ticks, status %d", step, attempts, app.status);
    g_print("Quartz %s test passed\n", argv[1]);
    return 0;
}
