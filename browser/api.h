#pragma once
#include <gtk/gtk.h>
#include <json-glib/json-glib.h>

// GTK and WebKit stay on the application's main thread. Only the module
// includes Haxbrowser headers or links against WebKitGTK.
typedef struct {
    gboolean (*attach)(GtkWidget *window, GtkWidget *page, const char *profile, gboolean paused,
                       gboolean default_catalog);
    void (*focus)(void);
    gboolean (*key)(GdkEventKey *event);
    gboolean (*action)(guint key);
    JsonObject *(*state)(void);
    void (*shutdown)(void);
} BrowserAPI;

typedef GString *(*FrameEncoder)(const guint8 *, int, int, int, int, int, guint);
void print_apps(JsonObject *catalog, FrameEncoder encode_frame, FrameEncoder encode_symbols);
