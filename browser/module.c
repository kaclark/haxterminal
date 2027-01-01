// SPDX-License-Identifier: GPL-3.0-or-later
#include "browser.h"
#include "api.h"
#include "catalog.h"
#include <glib/gstdio.h>
#ifdef __APPLE__
#include <libproc.h>
#endif
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

GtkWidget *host_window, *host_page;
Window *embedded;
int browser_start(int argc, char **argv);

// Only installation metadata and launcher identities use this profile.
// The WebKit store, control socket and credential store keep browser.profile.
static const char *catalog_profile;

const char *host_pwa_profile(void) {
    return catalog_profile ? catalog_profile : browser.profile;
}

static gboolean attach(GtkWidget *window, GtkWidget *page, const char *profile, gboolean paused,
                       gboolean default_catalog) {
    host_window = window;
    host_page = page;
    g_object_add_weak_pointer(G_OBJECT(page), (gpointer *)&host_page);
    if (!browser.context) {
        g_autofree char *exe = g_build_filename(g_get_home_dir(), ".local", "bin", "haxbrowser", NULL);
#ifdef __APPLE__
        catalog_profile = default_catalog ? HAX_DEFAULT_PROFILE : NULL;
        // Finder launchers need the standalone browser and its adjacent hax-launch.
        g_autofree char *bin = g_build_filename(g_get_home_dir(), "Applications", "Haxbrowser.app",
                                               "Contents", "MacOS", NULL);
        g_autofree char *bundle = g_build_filename(bin, "haxbrowser", NULL);
        g_autofree char *helper = g_build_filename(bin, "hax-launch", NULL);
        if (g_file_test(bundle, G_FILE_TEST_IS_EXECUTABLE) && g_file_test(helper, G_FILE_TEST_IS_EXECUTABLE)) {
            g_free(exe);
            exe = g_steal_pointer(&bundle);
        }
#else
        (void)default_catalog;
#endif
        char *args[] = {exe, "--profile", (char *)profile, "--paused", NULL};
        return browser_start(paused ? 4 : 3, args) == 0;
    }
    browser.quitting = FALSE;
    new_window();
    control_pause(browser.paused);
    new_tab("", NULL);
    return TRUE;
}

static void focus(void) {
    if (!embedded) return;
    win = embedded;
    Tab *t = current_tab();
    if (!t) return;
    gtk_widget_grab_focus(app.mode == COMMAND ? app.entry : GTK_WIDGET(t->view));
    if (app.mode == NORMAL) refresh();
}

static gboolean key(GdkEventKey *event) {
    return embedded && event->type == GDK_KEY_PRESS && keypress(host_window, event, embedded);
}

static gboolean action(guint keyval) {
    if (!embedded) return FALSE;
    win = embedded;
    Tab *t = current_tab();
    if (!t) return FALSE;
    switch (keyval) {
    case GDK_KEY_l: prompt(":open "); break;
    case GDK_KEY_r: view_reload(t); break;
    case GDK_KEY_f: prompt("/"); break;
    case GDK_KEY_w:
        if (gtk_notebook_get_n_pages(book()) == 1) gtk_widget_destroy(host_page);
        else command("tab-close");
        break;
    case GDK_KEY_bracketleft: view_back(t); break;
    case GDK_KEY_bracketright: view_forward(t); break;
    case GDK_KEY_plus: command("zoom-in"); break;
    case GDK_KEY_minus: command("zoom-out"); break;
    case GDK_KEY_0: command("zoom"); break;
    case GDK_KEY_c: case GDK_KEY_v: {
        GtkWidget *input = gtk_window_get_focus(GTK_WINDOW(host_window));
        if (GTK_IS_EDITABLE(input)) {
            if (keyval == GDK_KEY_c) gtk_editable_copy_clipboard(GTK_EDITABLE(input));
            else gtk_editable_paste_clipboard(GTK_EDITABLE(input));
        } else webkit_web_view_execute_editing_command(t->view,
            keyval == GDK_KEY_c ? WEBKIT_EDITING_COMMAND_COPY : WEBKIT_EDITING_COMMAND_PASTE);
        break;
    }
    default: return FALSE;
    }
    return TRUE;
}

static JsonObject *state(void) {
    JsonObject *out = browser.paused ? json_object_new() : list_tabs();
    setstr(out, "profile", browser.profile);
    setbool(out, "paused", browser.paused);
    return out;
}

static void shutdown_module(void) {
    if (!browser.context) return;
    control_pause(TRUE);
    g_clear_object(&browser.context);
#ifdef __APPLE__
    // The Quartz port can leave helpers running after their IPC sockets
    // disconnect. Only stop our own still-live children from this engine.
    pid_t children[256] = {0};
    int count = proc_listchildpids(getpid(), children, sizeof children);
    for (int i = 0; i < count && i < (int)G_N_ELEMENTS(children); i++) {
        char path[PROC_PIDPATHINFO_MAXSIZE];
        pid_t pid = children[i];
        if (pid <= 1 || proc_pidpath(pid, path, sizeof path) <= 0) continue;
        if (!eq(path, WEBKIT_HELPERS "/WebKitNetworkProcess") &&
            !eq(path, WEBKIT_HELPERS "/WebKitWebProcess")) continue;
        if (waitpid(pid, NULL, WNOHANG) == 0) kill(pid, SIGTERM);
    }
#endif
    g_autofree char *path = socket_path(browser.profile);
    if (path) g_unlink(path);
}

const BrowserAPI haxbrowser_v2 = {attach, focus, key, action, state, shutdown_module};
