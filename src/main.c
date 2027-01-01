#include "app.h"
#include "agent.h"
#include <glib-unix.h>
#include <locale.h>
#include <string.h>
#include <unistd.h>

App app;

void pane_redraw(Pane *p) {
    if (p->box) gtk_widget_queue_draw(p->box);
}

void update_title(Pane *p) {
    if (app.headless) return;
    if (g_object_get_data(G_OBJECT(p->page), "focus") != p) return;
    const char *text = app.title ? app.title : p->term.title->len ? p->term.title->str : "haxterminal";
    g_autofree char *valid = g_utf8_make_valid(text, -1);
    g_autofree char *title = p->held && p->fd < 0 ? g_strconcat(valid, " [exited]", NULL) : g_strdup(valid);
    GtkWidget *label = gtk_notebook_get_tab_label(GTK_NOTEBOOK(app.tabs), p->page);
    const char *tab_title = p->background_title ? p->background_title : title;
    if (label && strcmp(gtk_label_get_text(GTK_LABEL(label)), tab_title))
        gtk_label_set_text(GTK_LABEL(label), tab_title);
    if (p == app.active && g_strcmp0(gtk_window_get_title(GTK_WINDOW(app.window)), title))
        gtk_window_set_title(GTK_WINDOW(app.window), title);
}

void focus_pane(Pane *p) {
    if (!p || app.closing) return;
    Pane *old = app.active;
    app.active = p;
    if (app.headless) return;
    if (p->drawer) gtk_widget_show(p->box);
    else g_object_set_data(G_OBJECT(p->page), "main-focus", p);
    pty_resume(p);
    g_object_set_data(G_OBJECT(p->page), "focus", p);
    if (old && old != p) gtk_widget_queue_draw(old->box);
    gtk_widget_grab_focus(p->box);
    gtk_widget_queue_draw(p->box);
    update_title(p);
}

static void switch_page(GtkNotebook *tabs, GtkWidget *page, guint index, gpointer data) {
    (void)tabs; (void)index; (void)data;
    if (page == app.browser_page) {
        app.active = NULL;
        gtk_window_set_title(GTK_WINDOW(app.window), "Haxbrowser — Haxterminal");
        browser_api->focus();
        return;
    }
    focus_pane(g_object_get_data(G_OBJECT(page), "focus"));
}

void cycle_pane(int direction) {
    GList *at = g_list_find(app.panes, app.active);
    if (!at) return;
    for (GList *it = at;;) {
        it = direction > 0 ? it->next : it->prev;
        if (!it) it = direction > 0 ? app.panes : g_list_last(app.panes);
        Pane *p = it->data;
        if (p->page == app.active->page && gtk_widget_get_visible(p->box)) { focus_pane(p); return; }
    }
}

void zoom(double delta) {
    app.cfg.size = delta == 0 ? app.original_size : CLAMP(app.cfg.size + delta, 4, 96);
    for (GList *it = app.panes; it; it = it->next) render_font(it->data);
}

static void pack(GtkWidget *parent, GtkWidget *child, bool second) {
    if (GTK_IS_PANED(parent)) {
        if (second) gtk_paned_pack2(GTK_PANED(parent), child, TRUE, FALSE);
        else gtk_paned_pack1(GTK_PANED(parent), child, TRUE, FALSE);
    } else gtk_box_pack_start(GTK_BOX(parent), child, TRUE, TRUE, 0);
}

static bool is_second(GtkWidget *parent, GtkWidget *child) {
    return GTK_IS_PANED(parent) && gtk_paned_get_child2(GTK_PANED(parent)) == child;
}

static void release(Pane *p) {
    pty_close(p);
    if (p->box) input_free(p);
    render_free(p);
    term_free(&p->term);
    g_free(p);
}

void close_pane(Pane *p) {
    if (p == app.active) app.active = NULL;
    app.panes = g_list_remove(app.panes, p);
    if (app.headless) {
        release(p);
        if (!app.panes) {
            app.closing = true;
            g_main_loop_quit(app.loop);
        } else if (!app.active) focus_pane(app.panes->data);
        return;
    }
    GtkNotebook *tabs = GTK_NOTEBOOK(app.tabs);
    GtkWidget *parent = gtk_widget_get_parent(p->box);
    GObject *page = G_OBJECT(p->page);
    if (p->drawer) {
        g_object_set_data(page, "drawer", NULL);
        gtk_widget_destroy(p->box);
        if (g_object_get_data(page, "focus") == p) {
            Pane *next = g_object_get_data(page, "main-focus");
            g_object_set_data(page, "focus", next);
            if (!app.active && gtk_notebook_get_nth_page(tabs, gtk_notebook_get_current_page(tabs)) == p->page)
                focus_pane(next);
            else update_title(next);
        }
    } else if (GTK_IS_PANED(parent)) {
        GtkWidget *other = is_second(parent, p->box) ? gtk_paned_get_child1(GTK_PANED(parent))
                                                      : gtk_paned_get_child2(GTK_PANED(parent));
        GtkWidget *grand = gtk_widget_get_parent(parent);
        bool second = is_second(grand, parent);
        g_object_ref(other);
        gtk_container_remove(GTK_CONTAINER(parent), other);
        gtk_widget_destroy(parent);
        pack(grand, other, second);
        g_object_unref(other);
        if (g_object_get_data(page, "main-focus") == p) {
            for (GList *it = app.panes; it; it = it->next) {
                Pane *next = it->data;
                if (next->page != p->page || next->drawer) continue;
                g_object_set_data(page, "main-focus", next);
                if (g_object_get_data(page, "focus") != p) break;
                g_object_set_data(G_OBJECT(p->page), "focus", next);
                if (!app.active && gtk_notebook_get_nth_page(tabs, gtk_notebook_get_current_page(tabs)) == p->page)
                    focus_pane(next);
                else update_title(next);
                break;
            }
        }
    } else {
        Pane *drawer = g_object_get_data(page, "drawer");
        if (drawer) {
            // Keep even a hidden shell alive when its last companion exits.
            gtk_widget_destroy(p->box);
            drawer->drawer = false;
            g_object_set_data(page, "drawer", NULL);
            g_object_set_data(page, "main-focus", drawer);
            g_object_set_data(page, "focus", drawer);
            gtk_widget_set_size_request(drawer->box, 36, 36);
            gtk_box_set_child_packing(GTK_BOX(page), drawer->box, TRUE, TRUE, 0, GTK_PACK_START);
            gtk_widget_show(drawer->box);
            if (gtk_notebook_get_nth_page(tabs, gtk_notebook_get_current_page(tabs)) == p->page)
                focus_pane(drawer);
            else update_title(drawer);
            release(p);
            return;
        }
        gtk_widget_destroy(p->page);
        gtk_notebook_set_show_tabs(tabs, gtk_notebook_get_n_pages(tabs) > 1);
    }
    release(p);
    if (!app.panes && !app.browser_page) gtk_widget_destroy(app.window);
}

static void attach_widgets(Pane *p, bool tab, GtkOrientation orientation) {
    p->box = gtk_event_box_new();
    gtk_widget_set_can_focus(p->box, TRUE);
    gtk_widget_set_size_request(p->box, 36, 36);
    render_init(p);
    input_init(p);
    GtkNotebook *tabs = GTK_NOTEBOOK(app.tabs);
    if (!app.panes) {
        gtk_window_set_default_size(GTK_WINDOW(app.window),
            p->term.cw * p->term.cols + 2*app.cfg.padding,
            p->term.ch * p->term.rows + 2*app.cfg.padding);
    }
    if (p->drawer) {
        p->page = app.active->page;
        g_object_set_data(G_OBJECT(p->page), "drawer", p);
        gtk_box_pack_end(GTK_BOX(p->page), p->box, FALSE, TRUE, 0);
        gtk_widget_show_all(p->box);
        gtk_widget_set_no_show_all(p->box, TRUE);
    } else if (tab) {
        p->page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        pack(p->page, p->box, false);
        GtkWidget *label = gtk_label_new("haxterminal");
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_width_chars(GTK_LABEL(label), 16);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 32);
        int i = gtk_notebook_append_page(tabs, p->page, label);
        gtk_notebook_set_tab_reorderable(tabs, p->page, TRUE);
        gtk_notebook_set_show_tabs(tabs, gtk_notebook_get_n_pages(tabs) > 1);
        gtk_widget_show_all(p->page);
        gtk_notebook_set_current_page(tabs, i);
    } else {
        Pane *main = g_object_get_data(G_OBJECT(app.active->page), "main-focus");
        GtkWidget *old = main->box;
        p->page = app.active->page;
        GtkWidget *parent = gtk_widget_get_parent(old);
        bool second = is_second(parent, old);
        GtkWidget *split = gtk_paned_new(orientation);
        int span = orientation == GTK_ORIENTATION_HORIZONTAL ?
                   gtk_widget_get_allocated_width(old) : gtk_widget_get_allocated_height(old);
        gtk_paned_set_position(GTK_PANED(split), span/2);
        g_object_ref(old);
        gtk_container_remove(GTK_CONTAINER(parent), old);
        pack(parent, split, second);
        pack(split, old, false);
        pack(split, p->box, true);
        g_object_unref(old);
        gtk_widget_show_all(split);
    }
}

static Pane *create_pane(bool tab, GtkOrientation orientation, char **cmd, bool drawer) {
    Pane *p = g_new0(Pane, 1);
    p->drawer = drawer;
    p->fd = p->tab_fd = -1;
    p->id = ++app.next_id;
    p->held = app.hold && !app.panes;
    term_init(&p->term, &app.cfg, pty_output, p);
    if (app.headless) render_init(p);
    else attach_widgets(p, tab, orientation);
    app.panes = g_list_append(app.panes, p);
    focus_pane(p);
    if (!pty_start(p, cmd)) {
        app.status = 1;
        close_pane(p);
        return NULL;
    }
    return p;
}

Pane *new_pane(bool tab, GtkOrientation orientation, char **cmd) {
    return create_pane(tab, orientation, cmd, false);
}

void toggle_drawer(Pane *p) {
    if (!p || app.headless || p != app.active) return;
    GObject *page = G_OBJECT(p->page);
    Pane *drawer = g_object_get_data(page, "drawer");
    if (!drawer) create_pane(false, GTK_ORIENTATION_VERTICAL, NULL, true);
    else if (!gtk_widget_get_visible(drawer->box)) focus_pane(drawer);
    else {
        if (p == drawer) focus_pane(g_object_get_data(page, "main-focus"));
        gtk_widget_hide(drawer->box);
    }
}

static void shutdown_window(GtkWidget *widget, gpointer data) {
    (void)widget; (void)data;
    app.closing = true;
    if (gtk_main_level()) gtk_main_quit();
}

static gboolean stop_signal(gpointer data) {
    (void)data;
    if (app.headless) g_main_loop_quit(app.loop);
    else gtk_widget_destroy(app.window);
    return G_SOURCE_REMOVE;
}

static gboolean bridge_closed(int fd, GIOCondition events, gpointer data) {
    (void)fd; (void)events;
    return stop_signal(data);
}

static void usage(void) {
    g_print("Usage: haxterminal [options] [-- | -e] [command [args...]]\n"
            "       haxterminal ctl [--session NAME] [--pane ID] COMMAND ...\n"
            "       haxterminal mcp [--session NAME | --spawn]\n"
            "      --agent           Enable same-user local control\n"
            "      --session NAME    Enable control with a named session\n"
            "      --headless        Enable control without a desktop\n"
            "      --browser-profile NAME   Share a persistent Haxbrowser profile (no agents)\n"
            "      --browser         Open a Haxbrowser tab alongside the shell\n"
            "  -c, --config FILE     Read kitty.conf settings (NONE skips config)\n"
            "  -o, --override K=V    Override a setting, repeatable\n"
            "  -d, --directory DIR   Start in DIR\n"
            "  -T, --title TEXT      Set a fixed title\n"
            "      --hold            Keep the initial pane after its command exits\n"
#ifdef __APPLE__
            "      --metal           Use Metal for inline images and video\n"
#endif
            "      --software        Use the Cairo renderer\n"
            "  -h, --help            Show this help\n"
            "      --version         Print version\n");
}

static void run_window(char **cmd);

int main(int argc, char **argv) {
    setlocale(LC_ALL, "");
    if (argc > 1 && (!strcmp(argv[1], "ctl") || !strcmp(argv[1], "mcp")))
        return agent_client(argc-2, argv+2, !strcmp(argv[1], "mcp"));
    const char *session = NULL;
    app.cfg = config_defaults();
    const char *config = NULL, *dir = NULL;
    g_autoptr(GPtrArray) overrides = g_ptr_array_new();
    int i;
    for (i=1; i<argc && argv[i][0]=='-'; i++) {
        const char *arg = argv[i];
#define OPT(a) (strcmp(arg, a) == 0)
        if (OPT("--help") || OPT("-h")) { usage(); return 0; }
        if (OPT("--version")) { g_print("haxterminal 0.2.0\n"); return 0; }
        if (OPT("--browser-profile") && i+1 < argc) {
            app.browser_profile = argv[++i];
            app.start_browser = true;
            continue;
        }
        if (OPT("--browser")) { app.start_browser = true; continue; }
        if (OPT("--mcp-child") && i+1 < argc) {
            session = argv[++i];
            app.headless = true;
            g_unix_fd_add(STDIN_FILENO, G_IO_IN | G_IO_HUP | G_IO_ERR, bridge_closed, NULL);
            continue;
        }
        if (OPT("--") || OPT("-e")) { i++; break; }
        if (OPT("--agent") || OPT("--headless")) {
            if (!session) session = "default";
            if (OPT("--headless")) app.headless = true;
        }
        else if (OPT("--hold")) app.hold = true;
#ifdef __APPLE__
        else if (OPT("--metal")) app.metal = true;
#endif
        else if (OPT("--software")) app.software = true;
        else if (i+1 >= argc) { usage(); return 2; }
        else if (OPT("--session")) session = argv[++i];
        else if (OPT("--config") || OPT("-c")) config = argv[++i];
        else if (OPT("--directory") || OPT("-d")) dir = argv[++i];
        else if (OPT("--title") || OPT("-T")) app.title = argv[++i];
        else if (OPT("--override") || OPT("-o")) g_ptr_array_add(overrides, argv[++i]);
        else { g_printerr("Unknown option %s\n", arg); return 2; }
#undef OPT
    }
#ifdef __APPLE__
    if (session && !app.headless) macos_agent_window(argv);
#endif
    if (!config) {
        g_autofree char *own = g_build_filename(g_get_user_config_dir(), "haxterminal", "kitty.conf", NULL);
        g_autofree char *kitty = g_build_filename(g_get_user_config_dir(), "kitty", "kitty.conf", NULL);
        if (!config_load(&app.cfg, own)) config_load(&app.cfg, kitty);
    } else if (strcmp(config, "NONE") && !config_load(&app.cfg, config)) {
        g_printerr("Cannot read %s\n", config);
        return 2;
    }
    for (guint j = 0; j < overrides->len; j++) {
        g_auto(GStrv) kv = g_strsplit(overrides->pdata[j], "=", 2);
        if (!kv[0] || !kv[1] || !config_set(&app.cfg, kv[0], kv[1])) {
            g_printerr("Invalid override %s\n", (char *)overrides->pdata[j]);
            return 2;
        }
    }
    if (app.browser_profile && (session || g_getenv("HAXTERMINAL_AGENT"))) {
        g_printerr("Shared browser profiles require a terminal without agent control.\n");
        return 2;
    }
    if (app.headless && app.start_browser) {
        g_printerr("--browser requires a visible window\n");
        return 2;
    }
#ifdef __APPLE__
    macos_add_tools();
    if (!app.headless && macos_bundle()) {
        app.metal = true;
        app.login_shell = true;
        if (!dir) dir = g_get_home_dir();
    }
#endif
    if (dir && chdir(dir)) { perror(dir); return 2; }
    app.original_size = app.cfg.size;
#ifdef __linux__
    // GTK uses the program name for the Wayland app ID and X11 WM_CLASS.
    // Keep controlled windows out of the regular desktop launcher's group.
    if (session && !app.headless) {
        g_set_prgname("haxtools");
        g_set_application_name("HaxTools");
    } else
#endif
        g_set_prgname("haxterminal");
#ifdef GDK_WINDOWING_QUARTZ
    // GTK 3 Quartz can create a GL context without ever drawing the GL area.
    app.metal = app.metal && !app.software && !app.headless;
    app.software = true;
#endif
    if (!app.headless) gtk_init(NULL, NULL);
    if (session) {
        app.session = session;
        if (!agent_start(session)) return 1;
        g_unix_signal_add(SIGTERM, stop_signal, NULL);
        g_unix_signal_add(SIGINT, stop_signal, NULL);
    }
    if (app.headless) {
        app.loop = g_main_loop_new(NULL, FALSE);
        new_pane(true, 0, argv+i);
        if (!app.closing) g_main_loop_run(app.loop);
        g_main_loop_unref(app.loop);
    } else {
        run_window(argv+i);
        if (browser_api) browser_api->shutdown();
    }
    agent_stop();
    g_list_free_full(app.panes, (GDestroyNotify)release);
    return app.status;
}

static void run_window(char **cmd) {
    app.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GdkVisual *visual = gdk_screen_get_rgba_visual(gtk_widget_get_screen(app.window));
    if (visual) gtk_widget_set_visual(app.window, visual);
    gtk_widget_set_app_paintable(app.window, TRUE);
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "utilities-terminal");
    app.tabs = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(app.tabs), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(app.tabs), FALSE);
    gtk_notebook_set_tab_pos(GTK_NOTEBOOK(app.tabs), GTK_POS_BOTTOM);
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        "notebook, notebook > stack, paned {background-color: transparent;}"
        "notebook header {background: #181a1e; border: 0;}"
        "notebook tab {color: #b8bac1; padding: 3px 12px; min-height: 22px;}"
        "notebook tab:checked {background: #343842; color: white; box-shadow: inset 0 2px #88c0d0;}"
        "paned > separator {background: #687381; min-width: 2px; min-height: 2px;}", -1, NULL);
    gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(app.window),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
    gtk_container_add(GTK_CONTAINER(app.window), app.tabs);
    g_signal_connect(app.window, "destroy", G_CALLBACK(shutdown_window), NULL);
    g_signal_connect(app.window, "key-press-event", G_CALLBACK(key_event), NULL);
    g_signal_connect(app.window, "key-release-event", G_CALLBACK(key_event), NULL);
    g_signal_connect(app.tabs, "switch-page", G_CALLBACK(switch_page), NULL);
    new_pane(true, 0, cmd);
    if (!app.closing) {
        gtk_widget_show_all(app.window);
#ifdef __APPLE__
        macos_setup();
#endif
        focus_pane(app.active);
        if (app.start_browser) show_browser();
        gtk_main();
    }
}
