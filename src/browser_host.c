// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include <dlfcn.h>

const BrowserAPI *browser_api;

#ifndef __APPLE__
// Resolve the actual binary, including launches through a symlink. Never
// search the shell's working directory for loadable code.
char *browser_module_path(void) {
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (!exe) return NULL;
    g_autofree char *dir = g_path_get_dirname(exe);
    const char *prefix = g_str_has_suffix(dir, "/bin") ? ".." : "build";
    return g_build_filename(dir, prefix, "lib", "haxterminal", "Haxbrowser.so", NULL);
}
#endif

static void browser_closed(GtkWidget *page, gpointer data) {
    (void)page; (void)data;
    app.browser_page = NULL;
    if (app.closing) return;
    GtkNotebook *tabs = GTK_NOTEBOOK(app.tabs);
    gtk_notebook_set_show_tabs(tabs, gtk_notebook_get_n_pages(tabs) > 1);
    if (!app.panes) gtk_widget_destroy(app.window);
}

const char *open_browser(void) {
    if (app.headless) return "Haxbrowser requires a visible window";
    GtkNotebook *tabs = GTK_NOTEBOOK(app.tabs);
    if (!app.browser_page) {
        if (!browser_api) {
            g_autofree char *path = browser_module_path();
            if (!path || !g_file_test(path, G_FILE_TEST_IS_REGULAR))
                return "Haxbrowser module missing. Install the browser-enabled build.";
            void *module = dlopen(path, RTLD_LOCAL | RTLD_NOW);
            if (!module) return dlerror();
            browser_api = dlsym(module, "haxbrowser_v2");
            if (!browser_api) return dlerror();
        }
        GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        g_autofree char *profile = app.browser_profile ? g_strdup(app.browser_profile) :
            !app.session ? g_strdup("haxterminal") :
            strlen(app.session) <= 37 ? g_strconcat("ht-", app.session, NULL) :
            g_strdup_printf("ht-%.28s-%08x", app.session, g_str_hash(app.session));
        if (!browser_api->attach(app.window, page, profile, !app.session, !app.browser_profile)) {
            g_object_ref_sink(page);
            gtk_widget_destroy(page);
            g_object_unref(page);
            return "Cannot open the Haxbrowser profile. Close its other browser or terminal window first.";
        }
        app.browser_page = page;
        g_signal_connect_after(page, "destroy", G_CALLBACK(browser_closed), NULL);
        GtkWidget *label = gtk_label_new("Haxbrowser");
        gtk_widget_set_tooltip_text(label, profile);
        gtk_notebook_append_page(tabs, page, label);
        gtk_notebook_set_tab_reorderable(tabs, page, TRUE);
        gtk_notebook_set_show_tabs(tabs, TRUE);
        gtk_widget_show(page);
    }
    gtk_notebook_set_current_page(tabs, gtk_notebook_page_num(tabs, app.browser_page));
    browser_api->focus();
    return NULL;
}

void show_browser(void) {
    const char *error = open_browser();
    if (!error) return;
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", error);
    g_signal_connect_swapped(dialog, "response", G_CALLBACK(gtk_widget_destroy), dialog);
    gtk_widget_show(dialog);
}
