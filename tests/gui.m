// Exercise the real Quartz event loop without sending input to other apps.
#include "app.h"
#import <gdk/quartz/gdkquartz-cocoa-access.h>
#include <Carbon/Carbon.h>

extern int terminal_main(int argc, char **argv);

static void key(NSWindow *win, NSString *text, unsigned short code, NSEventModifierFlags flags) {
    for (NSEventType type = NSEventTypeKeyDown; type <= NSEventTypeKeyUp; type++) {
        NSEvent *event = [NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:flags
            timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:win.windowNumber
            context:nil characters:text charactersIgnoringModifiers:text isARepeat:NO keyCode:code];
        [NSApp postEvent:event atStart:NO];
    }
}

// A model snapshot can succeed even if GTK presents a blank window.
static bool painted(NSView *view) {
    NSBitmapImageRep *image = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:image];
    for (NSInteger y = 0; y < image.pixelsHigh / 24; y++) {
        for (NSInteger x = 0; x < image.pixelsWide / 8; x++) {
            NSColor *pixel = [image colorAtX:x y:y];
            if (pixel.redComponent > 0.6 && pixel.greenComponent < 0.3) return true;
        }
    }
    return false;
}

static int step;

static gboolean exercise(gpointer data) {
    (void)data;
    static int attempts;
    if (++attempts > 200) g_error("GUI timed out at step %d", step);
    Pane *p = app.active;
    NSWindow *win = gdk_quartz_window_get_nswindow(gtk_widget_get_window(app.window));
    NSEventModifierFlags cmd = NSEventModifierFlagCommand;
    int tabs = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app.tabs));
    switch (step) {
    case 0:
        if (!win.visible || !painted(win.contentView)) return G_SOURCE_CONTINUE;
        g_assert_cmpint(p->term.cols, ==, 80);
        g_assert_cmpint(p->term.rows, ==, 24);
        key(win, @"a", kVK_ANSI_A, 0);
        key(win, @"\r", kVK_Return, 0);
        break;
    case 1:
        // Echo from the PTY on row 1 and cat on row 2.
        if (term_cell(&p->term, 2, 0).chars[0] != 'a') return G_SOURCE_CONTINUE;
        key(win, @"d", kVK_ANSI_D, cmd);
        break;
    case 2:
        if (p->id != 2 || p->term.cols >= 80) return G_SOURCE_CONTINUE;
        key(win, @"D", kVK_ANSI_D, cmd | NSEventModifierFlagShift);
        break;
    case 3:
        if (p->id != 3 || p->term.rows >= 24) return G_SOURCE_CONTINUE;
        key(win, @"t", kVK_ANSI_T, cmd);
        break;
    case 4:
        if (tabs != 2 || p->id != 4) return G_SOURCE_CONTINUE;
        key(win, @"w", kVK_ANSI_W, cmd);
        break;
    case 5:
        if (tabs != 1 || p->id != 3) return G_SOURCE_CONTINUE;
        key(win, @"0", kVK_ANSI_0, cmd);
        key(win, @"-", kVK_ANSI_Minus, cmd);
        break;
    case 6:
        if (app.cfg.size != app.original_size - 1) return G_SOURCE_CONTINUE;
        key(win, @"j", kVK_ANSI_J, cmd);
        break;
    case 7:
        if (!p->drawer || p->term.rows != 5) return G_SOURCE_CONTINUE;
        g_assert_cmpint(p->id, ==, 5);
        g_assert_cmpint(tabs, ==, 1);
        key(win, @"j", kVK_ANSI_J, cmd);
        break;
    case 8:
        if (p->id != 3) return G_SOURCE_CONTINUE;
        g_assert_false(gtk_widget_get_visible(((Pane *)g_list_last(app.panes)->data)->box));
        key(win, @"j", kVK_ANSI_J, cmd);
        break;
    case 9:
        if (p->id != 5 || !gtk_widget_get_visible(p->box)) return G_SOURCE_CONTINUE;
        key(win, @"w", kVK_ANSI_W, cmd);
        break;
    case 10:
        if (p->id != 3 || g_list_length(app.panes) != 3) return G_SOURCE_CONTINUE;
        [win miniaturize:nil];
        break;
    case 11:
        if (!win.miniaturized) return G_SOURCE_CONTINUE;
        g_assert_true([NSApp.delegate respondsToSelector:@selector(applicationShouldHandleReopen:hasVisibleWindows:)]);
        [NSApp.delegate applicationShouldHandleReopen:NSApp hasVisibleWindows:NO];
        break;
    case 12:
        if (win.miniaturized || !win.visible) return G_SOURCE_CONTINUE;
        key(win, @"q", kVK_ANSI_Q, cmd);
        step++;
        return G_SOURCE_REMOVE;
    }
    step++;
    return G_SOURCE_CONTINUE;
}

int main(void) {
    g_setenv("SHELL", "/bin/sh", TRUE);
    g_unsetenv("ENV");
    char *args[] = {"haxterminal", "-c", "NONE", "/bin/sh", "-c",
                    "printf '\\033[91mQuartz\\033[0m\\n'; exec /bin/cat", NULL};
    g_timeout_add(50, exercise, NULL);
    terminal_main(G_N_ELEMENTS(args)-1, args);
    g_assert_cmpint(step, ==, 13);
    g_print("Quartz drawing, keyboard input, panes, tabs, zoom and reopen passed\n");
    return 0;
}
