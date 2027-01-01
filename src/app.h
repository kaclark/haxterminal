#pragma once
#include "term.h"
#include <gtk/gtk.h>

typedef struct Renderer Renderer;
typedef struct {
    Term term;
    GtkWidget *box, *page;
    Renderer *render;
    GtkIMContext *im;
    GByteArray *queue;
    guint read_id, write_id, child_id;
    guint tab_watch, shell_id;
    int tab_fd;
    char *background_title;
    int fd, status;
    unsigned id;
    guint64 revision;
    guint64 drawn_frames, drawn_serial;
    char *gpu_name;
#ifdef __APPLE__
    void *metal_view;
#endif
    GPid pid;
    bool held, selected, dragging, drawer;
    VTermPos anchor, end;
    double wheel;
    GHashTable *pressed;
} Pane;

typedef struct {
    Config cfg;
    GtkWidget *window, *tabs, *browser_page;
    GList *panes;
    Pane *active;
    const char *title;
    const char *session, *browser_profile;
    double original_size;
    int status;
    unsigned next_id;
    bool headless;
    GMainLoop *loop;
    bool hold, software, metal, closing, login_shell, start_browser;
} App;

extern App app;

Pane *new_pane(bool tab, GtkOrientation orientation, char **cmd);
void pane_redraw(Pane *p);
cairo_surface_t *render_snapshot(Pane *p);
void close_pane(Pane *p);
void focus_pane(Pane *p);
void update_title(Pane *p);
void zoom(double delta);
void cycle_pane(int direction);
void toggle_drawer(Pane *p);

bool pty_start(Pane *p, char **cmd);
void pty_output(const char *s, size_t len, void *user);
void pty_resize(Pane *p);
void pty_resume(Pane *p);
void pty_close(Pane *p);
void input_init(Pane *p);
void input_free(Pane *p);
gboolean key_event(GtkWidget *widget, GdkEventKey *ev, gpointer data);
bool pane_action(Pane *p, guint key);
#include "../browser/api.h"
char *browser_module_path(void);
extern const BrowserAPI *browser_api;
const char *open_browser(void);
void show_browser(void);
#ifdef __APPLE__
bool metal_present(Pane *p, GtkWidget *widget, Image *im, int x, int y, int width, int height);
void metal_hide(Pane *p);
void metal_free(Pane *p);
bool macos_bundle(void);
void macos_agent_window(char **argv);
void macos_add_tools(void);
void macos_setup(void);
bool macos_key(GdkEventKey *event);
#endif
#ifdef __linux__
void pty_report_renderer(Pane *p);
void pty_report_focus(Pane *p, bool focused);
void toggle_renderer(void);
#endif
const char *render_name(Pane *p);
void render_init(Pane *p);
void render_font(Pane *p);
void render_free(Pane *p);
