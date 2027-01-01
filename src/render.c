#include "app.h"
#include <epoxy/gl.h>
#include <math.h>
#include <string.h>

#define ATLAS 2048

typedef struct {
    float x,y,u,v,r,g,b,a;
} Vertex;

typedef struct {
    int x, y;
} Glyph;

struct Renderer {
    GtkWidget *stack, *gl, *software;
    PangoLayout *layout;
    PangoFontDescription *fonts[4];
    cairo_surface_t *atlas;
    GHashTable *glyphs;
    int x, y, scale;
    cairo_t *cr;
    GArray *vertices;
    GLuint vao, vbo, program, texture, image_texture;
    int image_width, image_height;
    guint64 image_serial;
};

static GLuint shader(GLenum kind, const char *source) {
    GLuint id = glCreateShader(kind);
    glShaderSource(id, 1, &source, NULL);
    glCompileShader(id);
    GLint ok;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(id, sizeof log, NULL, log);
        g_printerr("OpenGL shader error: %s\n", log);
        glDeleteShader(id);
        return 0;
    }
    return id;
}

static void texture_params(void) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static bool gpu_init(Renderer *r) {
    GLuint vs = shader(GL_VERTEX_SHADER,
        "#version 330 core\n"
        "layout(location=0) in vec4 pos; layout(location=1) in vec4 color;"
        "uniform vec2 size; out vec2 uv; out vec4 tint;"
        "void main() { uv=pos.zw; tint=color;"
        "gl_Position=vec4(pos.xy/size*vec2(2,-2)+vec2(-1,1),0,1); }");
    GLuint fs = shader(GL_FRAGMENT_SHADER,
        "#version 330 core\n"
        "in vec2 uv; in vec4 tint; uniform sampler2D tex; out vec4 pixel;"
        "void main() { pixel=tint*texture(tex,uv); }");
    r->program = glCreateProgram();
    if (vs) glAttachShader(r->program,vs);
    if (fs) glAttachShader(r->program,fs);
    glLinkProgram(r->program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok;
    glGetProgramiv(r->program, GL_LINK_STATUS, &ok);
    if (!ok) return false;
    glGenVertexArrays(1, &r->vao);
    glBindVertexArray(r->vao);
    glGenBuffers(1, &r->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), NULL);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)(4*sizeof(float)));
    glGenTextures(1, &r->texture);
    glBindTexture(GL_TEXTURE_2D, r->texture);
    texture_params();
    cairo_surface_flush(r->atlas);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ATLAS, ATLAS, 0,
                 GL_BGRA, GL_UNSIGNED_BYTE, cairo_image_surface_get_data(r->atlas));
    return true;
}

static void realize(GtkGLArea *area, Pane *p) {
    Renderer *r = p->render;
    gtk_gl_area_make_current(area);
    if (gtk_gl_area_get_error(area) || !gpu_init(r)) {
        g_printerr("OpenGL unavailable, using Cairo\n");
        gtk_stack_set_visible_child(GTK_STACK(r->stack), r->software);
    } else p->gpu_name = g_strdup((const char *)glGetString(GL_RENDERER));
#ifdef __linux__
    // Hidden tabs may only realize their new GL area when selected.
    if (p->term.mouse) pty_report_renderer(p);
#endif
}

static void unrealize(GtkGLArea *area, Pane *p) {
    Renderer *r = p->render;
    g_clear_pointer(&p->gpu_name, g_free);
    gtk_gl_area_make_current(area);
    if (gtk_gl_area_get_error(area)) return;
    glDeleteProgram(r->program);
    glDeleteTextures(1, &r->texture);
    glDeleteTextures(1, &r->image_texture);
    r->image_texture = 0;
    r->image_serial = 0;
    r->image_width = r->image_height = 0;
    glDeleteBuffers(1, &r->vbo);
    glDeleteVertexArrays(1, &r->vao);
    r->program = r->texture = r->vbo = r->vao = 0;
}

static void flush(Renderer *r) {
    if (!r->vertices->len) return;
    glBufferData(GL_ARRAY_BUFFER, r->vertices->len * sizeof(Vertex), r->vertices->data, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, r->vertices->len);
    g_array_set_size(r->vertices, 0);
}

static void quad(Renderer *r, int x, int y, int w, int h, float u, float v,
                 float du, float dv, VTermColor c) {
    Vertex a = {x, y, u, v, c.rgb.red/255.f, c.rgb.green/255.f, c.rgb.blue/255.f, 1};
    Vertex b = a, d = a;
    b.x += w; b.u += du;
    d.y += h; d.v += dv;
    Vertex e = b;
    e.y += h; e.v += dv;
    Vertex points[] = {a,b,d,d,b,e};
    g_array_append_vals(r->vertices, points, 6);
    if (r->vertices->len > 65536) flush(r);
}

static void source(cairo_t *cr, VTermColor c, double alpha) {
    cairo_set_source_rgba(cr, c.rgb.red/255., c.rgb.green/255., c.rgb.blue/255., alpha);
}

static void rect(Renderer *r, int x, int y, int w, int h, VTermColor c) {
    if (r->cr) {
        source(r->cr, c, 1);
        cairo_rectangle(r->cr, x,y,w,h);
        cairo_fill(r->cr);
    } else quad(r, x,y,w,h, .5f/ATLAS,.5f/ATLAS,0,0,c);
}

static void reset_atlas(Renderer *r) {
    g_hash_table_remove_all(r->glyphs);
    r->x = 0;
    r->y = 2; // pixel (0,0) is opaque white for solid rectangles
}

static Glyph *raster(Pane *p, VTermScreenCell *c) {
    Renderer *r = p->render;
    Term *t = &p->term;
    char key[4*VTERM_MAX_CHARS_PER_CELL+4];
    int style = c->attrs.bold + 2*c->attrs.italic;
    key[0] = '0' + style;
    key[1] = '0' + c->width;
    int n = 2;
    for (int i=0; i<VTERM_MAX_CHARS_PER_CELL && c->chars[i]; i++) {
        gunichar u = c->chars[i];
        n += g_unichar_to_utf8(g_unichar_validate(u) ? u : 0xfffd, key+n);
    }
    key[n] = 0;
    Glyph *glyph = g_hash_table_lookup(r->glyphs, key);
    if (glyph) return glyph;
    int w = t->cw*c->width, h = t->ch;
    int size = ATLAS / r->scale;
    if (r->x + w > size) { r->x = 0; r->y += h+1; }
    if (r->y + h > size) { flush(r); reset_atlas(r); }
    glyph = g_new(Glyph, 1);
    *glyph = (Glyph){r->x,r->y};
    r->x += w+1;
    g_hash_table_insert(r->glyphs, g_strdup(key), glyph);
    cairo_t *cr = cairo_create(r->atlas);
    cairo_translate(cr, glyph->x, glyph->y);
    cairo_rectangle(cr, 0,0,w,h);
    cairo_clip(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    pango_layout_set_font_description(r->layout, r->fonts[style]);
    pango_layout_set_text(r->layout, key+2, n-2);
    int width, height;
    pango_layout_get_pixel_size(r->layout, &width, &height);
    cairo_move_to(cr, (w-width)/2, (h-height)/2);
    cairo_set_source_rgb(cr,1,1,1);
    pango_cairo_show_layout(cr, r->layout);
    cairo_destroy(cr);
    if (!r->cr) {
        cairo_surface_flush(r->atlas);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, ATLAS);
        glTexSubImage2D(GL_TEXTURE_2D, 0, glyph->x,glyph->y,w,h,GL_BGRA,GL_UNSIGNED_BYTE,
            cairo_image_surface_get_data(r->atlas) + 4*(glyph->y*ATLAS + glyph->x));
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }
    return glyph;
}

static void draw_text(Pane *p, VTermScreenCell *c, int x, int y, VTermColor color) {
    Renderer *r = p->render;
    int w = p->term.cw*c->width, h = p->term.ch;
    if (c->chars[0] && c->chars[0] != ' ' && c->chars[0] != UINT32_MAX) {
        Glyph *g = raster(p, c);
        if (r->cr) {
            cairo_save(r->cr);
            cairo_rectangle(r->cr,x,y,w,h);
            cairo_clip(r->cr);
            source(r->cr, color, 1);
            cairo_mask_surface(r->cr, r->atlas, x-g->x, y-g->y);
            cairo_restore(r->cr);
        } else quad(r,x,y,w,h,(float)g->x/ATLAS,(float)g->y/ATLAS,
                    (float)w/ATLAS,(float)h/ATLAS,color);
    }
    if (c->attrs.underline) rect(r,x,y+h-2,w,1,color);
    if (c->attrs.underline == VTERM_UNDERLINE_DOUBLE) rect(r,x,y+h-4,w,1,color);
    if (c->attrs.strike) rect(r,x,y+h/2,w,1,color);
}

static void draw_images(Pane *p) {
    Term *t = &p->term;
    Renderer *r = p->render;
    GPtrArray *list = t->graphics[t->alt].images;
    guint64 latest = p->drawn_serial;
#ifdef __APPLE__
    bool presented = false;
#endif
    for (unsigned i=0; i<list->len; i++) {
        Image *im = list->pdata[i];
        int row = im->row + t->offset;
        if (!im->visible || row+im->rows <= 0 || row >= t->rows) continue;
        latest = MAX(latest, im->serial);
        int x = app.cfg.padding + im->col*t->cw, y = app.cfg.padding + row*t->ch;
        int w = im->cols*t->cw, h = im->rows*t->ch;
        int sw = cairo_image_surface_get_width(im->surface), sh = cairo_image_surface_get_height(im->surface);
        if (r->cr) {
#ifdef __APPLE__
            // A native view can cover the final placement only. Keep earlier
            // layers in Cairo for correct overlap, and always rasterize snapshots.
            if (app.metal && r->stack && i+1 == list->len &&
                metal_present(p, r->software, im, x, y, w, h)) {
                presented = true;
                continue;
            }
#endif
            cairo_save(r->cr);
            cairo_translate(r->cr, x,y);
            cairo_scale(r->cr, (double)w/sw, (double)h/sh);
            cairo_set_source_surface(r->cr, im->surface, 0,0);
            cairo_pattern_set_extend(cairo_get_source(r->cr), CAIRO_EXTEND_PAD);
            cairo_rectangle(r->cr, 0,0,sw,sh);
            cairo_fill(r->cr);
            cairo_restore(r->cr);
        } else {
            flush(r);
            // Stream successive frames into one allocation. Cursor updates
            // and window redraws can reuse the pixels already on the GPU.
            if (!r->image_texture) {
                glGenTextures(1, &r->image_texture);
                glBindTexture(GL_TEXTURE_2D, r->image_texture);
                texture_params();
            } else glBindTexture(GL_TEXTURE_2D, r->image_texture);
            if (r->image_serial != im->serial) {
                cairo_surface_flush(im->surface);
                const void *data = cairo_image_surface_get_data(im->surface);
                if (sw != r->image_width || sh != r->image_height) {
                    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,sw,sh,0,GL_BGRA,GL_UNSIGNED_BYTE,data);
                    r->image_width = sw;
                    r->image_height = sh;
                } else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,sw,sh,GL_BGRA,GL_UNSIGNED_BYTE,data);
                r->image_serial = im->serial;
            }
            VTermColor white;
            vterm_color_rgb(&white,255,255,255);
            quad(r,x,y,w,h,0,0,1,1,white);
            flush(r);
            glBindTexture(GL_TEXTURE_2D,r->texture);
        }
    }
#ifdef __APPLE__
    if (r->stack && !presented && p->metal_view) metal_hide(p);
#endif
    // Snapshot rendering uses a temporary renderer and must not count as presentation.
    if (latest != p->drawn_serial && r->stack) {
        p->drawn_serial = latest;
        p->drawn_frames++;
    }
}

static void draw(Pane *p, int scale) {
    Renderer *r = p->render;
    Term *t = &p->term;
    // Keep PTY geometry in logical pixels and cache glyphs at display resolution.
    // The atlas must always fit a double-width cell, even at maximum zoom.
    scale = MIN(scale, 2);
    if (r->scale != scale) {
        r->scale = scale;
        cairo_surface_set_device_scale(r->atlas, scale, scale);
        reset_atlas(r);
    }
    int pad = app.cfg.padding;
    VTermPos cursor;
    vterm_state_get_cursorpos(t->state, &cursor);
    bool focused = app.active == p && (app.headless || gtk_window_is_active(GTK_WINDOW(app.window)));
    VTermPos a = p->anchor, b = p->end;
    if (vterm_pos_cmp(a,b) > 0) { a = p->end; b = p->anchor; }
    for (int row=0; row<t->rows; row++) {
        int y = pad + row*t->ch;
        for (int col=0; col<t->cols; col++) {
            VTermScreenCell c = term_cell(t,row,col);
            if (c.chars[0] == UINT32_MAX) continue;
            VTermPos pos = {row,col};
            bool sel = p->selected && vterm_pos_cmp(pos,a)>=0 && vterm_pos_cmp(pos,b)<=0;
            bool caret = t->cursor && !t->offset && !vterm_pos_cmp(cursor,pos);
            VTermColor fg = c.attrs.reverse ? c.bg : c.fg;
            VTermColor bg = c.attrs.reverse ? c.fg : c.bg;
            if (sel) { fg = app.cfg.sel_fg; bg = app.cfg.sel_bg; }
            if (caret && focused && t->shape == VTERM_PROP_CURSORSHAPE_BLOCK) {
                fg = app.cfg.bg;
                bg = app.cfg.cursor;
            }
            int x = pad + col*t->cw, w = t->cw*c.width, h = t->ch;
            if (!VTERM_COLOR_IS_DEFAULT_BG(&bg)) {
                vterm_screen_convert_color_to_rgb(t->screen,&bg);
                rect(r,x,y,w,h,bg);
            }
            if (!c.attrs.conceal) {
                vterm_screen_convert_color_to_rgb(t->screen,&fg);
                draw_text(p,&c,x,y,fg);
            }
            if (caret) {
                VTermColor cc = app.cfg.cursor;
                if (!focused) {
                    rect(r,x,y,w,1,cc); rect(r,x,y+h-1,w,1,cc);
                    rect(r,x,y,1,h,cc); rect(r,x+w-1,y,1,h,cc);
                } else if (t->shape == VTERM_PROP_CURSORSHAPE_BAR_LEFT) rect(r,x,y,2,h,cc);
                else if (t->shape == VTERM_PROP_CURSORSHAPE_UNDERLINE) rect(r,x,y+h-2,w,2,cc);
            }
        }
    }
    draw_images(p);
    flush(r);
}

static gboolean gpu_draw(GtkGLArea *area, GdkGLContext *ctx, Pane *p) {
    (void)ctx;
    Renderer *r = p->render;
    GtkWidget *widget = GTK_WIDGET(area);
    int w = gtk_widget_get_allocated_width(widget), h = gtk_widget_get_allocated_height(widget);
    int scale = gtk_widget_get_scale_factor(widget);
    glViewport(0,0,w*scale,h*scale);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    VTermColor bg = app.cfg.bg;
    float a = app.cfg.opacity;
    glClearColor(bg.rgb.red*a/255, bg.rgb.green*a/255, bg.rgb.blue*a/255, a);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(r->program);
    glUniform2f(glGetUniformLocation(r->program,"size"),w,h);
    glBindVertexArray(r->vao);
    glBindBuffer(GL_ARRAY_BUFFER,r->vbo);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,r->texture);
    draw(p, 1);
    glBindVertexArray(0);
    glUseProgram(0);
    return TRUE;
}

static gboolean software_draw(GtkWidget *widget, cairo_t *cr, Pane *p) {
    p->render->cr = cr;
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    source(cr, app.cfg.bg, app.cfg.opacity);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    draw(p, widget ? gtk_widget_get_scale_factor(widget) : 1);
    p->render->cr = NULL;
    return TRUE;
}

// Capture directly from terminal state, including hidden tabs and inline images.
// Keep the live GL atlas untouched when the capture rasterizes a new glyph.
cairo_surface_t *render_snapshot(Pane *p) {
    Term *t = &p->term;
    int w = t->cw*t->cols + 2*app.cfg.padding;
    int h = t->ch*t->rows + 2*app.cfg.padding;
    if ((gint64)w*h > 16000000 || w > 16384 || h > 16384) return NULL;
    cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(image)) { cairo_surface_destroy(image); return NULL; }
    Renderer *live = p->render;
    Renderer temp = *live;
    temp.stack = NULL;
    temp.scale = 1;
    temp.atlas = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ATLAS, ATLAS);
    temp.glyphs = g_hash_table_new_full(g_str_hash,g_str_equal,g_free,g_free);
    reset_atlas(&temp);
    p->render = &temp;
    cairo_t *cr = cairo_create(image);
    software_draw(NULL, cr, p);
    cairo_destroy(cr);
    p->render = live;
    g_hash_table_unref(temp.glyphs);
    cairo_surface_destroy(temp.atlas);
    return image;
}

static void resize(GtkWidget *widget, GtkAllocation *a, Pane *p) {
    (void)widget;
    Term *t = &p->term;
    int pad = app.cfg.padding;
    int cols = CLAMP((a->width - 2*pad)/t->cw, 2, 2048);
    int rows = CLAMP((a->height - 2*pad)/t->ch, 2, 1024);
    if (cols != t->cols || rows != t->rows) {
        p->selected = p->dragging = false;
        term_resize(t,rows,cols);
        p->revision++;
        pty_resize(p);
    }
}

void render_font(Pane *p) {
    Renderer *r = p->render;
    for (int i=0; i<4; i++) {
        if (r->fonts[i]) pango_font_description_free(r->fonts[i]);
        r->fonts[i] = pango_font_description_new();
        pango_font_description_set_family(r->fonts[i], app.cfg.family);
        pango_font_description_set_size(r->fonts[i], app.cfg.size*PANGO_SCALE);
        if (i&1) pango_font_description_set_weight(r->fonts[i], PANGO_WEIGHT_BOLD);
        if (i&2) pango_font_description_set_style(r->fonts[i], PANGO_STYLE_ITALIC);
    }
    pango_layout_set_font_description(r->layout,r->fonts[0]);
    pango_layout_set_text(r->layout,"M",1);
    pango_layout_get_pixel_size(r->layout,&p->term.cw,&p->term.ch);
    p->term.cw = CLAMP(p->term.cw, 2, 512);
    p->term.ch = CLAMP(p->term.ch, 4, 512);
    reset_atlas(r);
    if (app.headless) return;
    if (p->drawer) gtk_widget_set_size_request(p->box, 36, 5*p->term.ch + 2*app.cfg.padding);
    gtk_widget_queue_resize(p->box);
    gtk_widget_queue_draw(p->box);
}

static void enable_gl(Pane *p) {
    Renderer *r = p->render;
    r->gl = gtk_gl_area_new();
    gtk_gl_area_set_required_version(GTK_GL_AREA(r->gl),3,3);
    gtk_gl_area_set_has_alpha(GTK_GL_AREA(r->gl),TRUE);
    g_signal_connect(r->gl,"realize",G_CALLBACK(realize),p);
    g_signal_connect(r->gl,"unrealize",G_CALLBACK(unrealize),p);
    g_signal_connect(r->gl,"render",G_CALLBACK(gpu_draw),p);
    gtk_container_add(GTK_CONTAINER(r->stack),r->gl);
    gtk_widget_show(r->gl);
    gtk_stack_set_visible_child(GTK_STACK(r->stack),r->gl);
}

#ifdef __linux__
void toggle_renderer(void) {
    if (app.headless || app.closing) return;
    app.software = !app.software;
    for (GList *it = app.panes; it; it = it->next) {
        Pane *p = it->data;
        Renderer *r = p->render;
        if (app.software) {
            // Keep the GL area alive. Destroying a live context during a
            // switch can leave X11 displaying its last frame over Cairo.
            gtk_stack_set_visible_child(GTK_STACK(r->stack), r->software);
            if (p->term.mouse) pty_report_renderer(p);
        } else if (!r->gl) enable_gl(p);
        else if (!gtk_widget_get_realized(r->gl) || p->gpu_name) {
            // Cairo may have cached glyphs that were never uploaded to GL.
            reset_atlas(r);
            gtk_stack_set_visible_child(GTK_STACK(r->stack), r->gl);
            gtk_gl_area_queue_render(GTK_GL_AREA(r->gl));
            if (p->term.mouse) pty_report_renderer(p);
        }
        pane_redraw(p);
    }
}
#endif

const char *render_name(Pane *p) {
    if (app.headless) return "headless";
#ifdef __linux__
    if (app.software) return "Cairo";
#endif
    return p->gpu_name ? p->gpu_name : "Cairo";
}

void render_init(Pane *p) {
    Renderer *r = p->render = g_new0(Renderer,1);
    r->vertices = g_array_new(FALSE,FALSE,sizeof(Vertex));
    r->atlas = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ATLAS, ATLAS);
    *(uint32_t *)cairo_image_surface_get_data(r->atlas) = 0xffffffff;
    cairo_surface_mark_dirty(r->atlas);
    r->glyphs = g_hash_table_new_full(g_str_hash,g_str_equal,g_free,g_free);
    if (app.headless) {
        PangoContext *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
        r->layout = pango_layout_new(context);
        g_object_unref(context);
    } else r->layout = gtk_widget_create_pango_layout(p->box, NULL);
    pango_layout_set_auto_dir(r->layout,FALSE);
    render_font(p);
    if (app.headless) return;
    r->stack = gtk_stack_new();
    gtk_container_add(GTK_CONTAINER(p->box),r->stack);
    r->software = gtk_drawing_area_new();
    g_signal_connect(r->software,"draw",G_CALLBACK(software_draw),p);
#ifdef __APPLE__
    g_signal_connect_swapped(r->software, "unmap", G_CALLBACK(metal_hide), p);
#endif
    gtk_container_add(GTK_CONTAINER(r->stack),r->software);
    gtk_widget_show(r->software);
    if (!app.software) enable_gl(p);
    g_signal_connect(p->box,"size-allocate",G_CALLBACK(resize),p);
}

void render_free(Pane *p) {
#ifdef __APPLE__
    metal_free(p);
#endif
    g_free(p->gpu_name);
    Renderer *r = p->render;
    g_object_unref(r->layout);
    for (int i=0; i<4; i++) pango_font_description_free(r->fonts[i]);
    cairo_surface_destroy(r->atlas);
    g_hash_table_unref(r->glyphs);
    g_array_unref(r->vertices);
    g_free(r);
}
