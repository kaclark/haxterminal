// SPDX-License-Identifier: GPL-3.0-or-later
// Private GStreamer extension for Haxchafa's WebKit media process.
#include <gst/gst.h>
#include <string.h>

typedef GstTracer HaxBuffer;
typedef GstTracerClass HaxBufferClass;
G_DEFINE_TYPE(HaxBuffer, hax_buffer, GST_TYPE_TRACER)

// WebKitGTK sets this on downloadbuffer after creating it. Android has no
// writable /var/tmp. Keep temporary files inside Termux's private storage.
static void redirect_cache(GObject *object, GParamSpec *spec, gpointer data) {
    (void)spec;
    (void)data;
    g_autofree char *path = NULL;
    g_object_get(object, "temp-template", &path, NULL);
    if (g_strcmp0(path, "/var/tmp/WebKit-Media-XXXXXX")) return;
    g_autofree char *target = g_build_filename(g_get_tmp_dir(), "WebKit-Media-XXXXXX", NULL);
    if (strcmp(target, path)) g_object_set(object, "temp-template", target, NULL);
}

static void watch_buffer(GstTracer *tracer, guint64 ts, GstElement *element) {
    (void)tracer;
    (void)ts;
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(element), "temp-template"))
        g_signal_connect(element, "notify::temp-template", G_CALLBACK(redirect_cache), NULL);
}

static void hax_buffer_init(HaxBuffer *self) {
    gst_tracing_register_hook(GST_TRACER(self), "element-new", G_CALLBACK(watch_buffer));
}

static void hax_buffer_class_init(HaxBufferClass *klass) { (void)klass; }

GType hax_decoder_get_type(void);

static gboolean plugin_init(GstPlugin *plugin) {
    if (!gst_element_register(plugin, "haxmediacodec", GST_RANK_NONE, hax_decoder_get_type())) return FALSE;
    return gst_tracer_register(plugin, "haxbuffer", hax_buffer_get_type());
}

#define PACKAGE "haxterminal"
GST_PLUGIN_DEFINE(GST_VERSION_MAJOR, GST_VERSION_MINOR, hax, "Haxchafa Termux playback",
                  plugin_init, "1.0", "GPL", PACKAGE, "https://github.com/kaclark/haxterminal")
