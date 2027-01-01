// SPDX-License-Identifier: GPL-3.0-or-later
#include <dlfcn.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <limits.h>

typedef GString *(*FrameEncoder)(const guint8 *, int, int, int, int, int, guint);
GString *hax_frame(const guint8 *, int, int, int, int, int, guint);

// A tmux pane can retain and repaint colored cells without image passthrough.
static GString *hax_symbols(const guint8 *pixels, int w, int h, int stride, int cols, int rows, guint id) {
    (void)id;
    ChafaCanvasConfig *config = chafa_canvas_config_new();
    chafa_canvas_config_set_geometry(config, cols, rows);
    chafa_canvas_config_set_pixel_mode(config, CHAFA_PIXEL_MODE_SYMBOLS);
    ChafaCanvas *canvas = chafa_canvas_new(config);
    chafa_canvas_draw_all_pixels(canvas, CHAFA_PIXEL_BGRA8_PREMULTIPLIED, pixels, w, h, stride);
    GString *result = chafa_canvas_print(canvas, NULL);
    chafa_canvas_unref(canvas);
    chafa_canvas_config_unref(config);
    return result;
}

static int hax_html(int argc, char **argv) {
#ifdef __APPLE__
    char exe[PATH_MAX], path[PATH_MAX];
    uint32_t size = sizeof exe;
    if (_NSGetExecutablePath(exe, &size) || !realpath(exe, path)) return 1;
    g_autofree char *dir = g_path_get_dirname(path);
    g_autofree char *module = g_build_filename(dir, "..", "Frameworks", "Haxbrowser.dylib", NULL);
    g_autofree char *demo = g_build_filename(dir, "..", "Resources", "signal.html", NULL);
#else
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (!exe) return 1;
    g_autofree char *dir = g_path_get_dirname(exe);
    g_autofree char *module = g_build_filename(dir, "..", "lib", "haxterminal", "Haxbrowser.so", NULL);
    g_autofree char *demo = g_build_filename(dir, "..", "share", "haxterminal", "signal.html", NULL);
#endif
    if (!strcmp(argv[0], "--html") && argc >= 2 && !strcmp(argv[argc-1], "--demo")) argv[argc-1] = demo;
    void *handle = dlopen(module, RTLD_LOCAL | RTLD_NOW);
    int (*run_v2)(int, char **, FrameEncoder, FrameEncoder) = handle ? dlsym(handle, "hax_html_v2") : NULL;
    if (run_v2) return run_v2(argc, argv, hax_frame, hax_symbols);
    int (*run)(int, char **, FrameEncoder) = handle ? dlsym(handle, "hax_html_v1") : NULL;
    if (!run) {
        g_printerr("haxchafa: %s\n", dlerror());
        return 1;
    }
    return run(argc, argv, hax_frame);
}
