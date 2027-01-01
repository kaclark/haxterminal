#define _GNU_SOURCE
#include "agent.h"
#include "app.h"
#include "protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    int fd;
    guint source;
    gint64 deadline;
    GString *input;
    JsonObject *request;
    char *output;
    size_t size, sent;
    bool waiting;
    guint64 revision;
} Peer;

static struct {
    int fd, lock;
    struct sockaddr_un addr;
    guint listener, timer;
    GList *peers;
    const char *name;
} server = {.fd=-1, .lock=-1};

static Pane *lookup(unsigned id) {
    if (!id) return app.active;
    for (GList *it=app.panes; it; it=it->next) {
        Pane *p = it->data;
        if (p->id == id) return p;
    }
    return NULL;
}

static void describe(JsonObject *o, Pane *p) {
    Term *t = &p->term;
    VTermPos cur;
    vterm_state_get_cursorpos(t->state, &cur);
    g_autofree char *title = g_utf8_make_valid(app.title ? app.title : t->title->str, -1);
    json_object_set_int_member(o, "pane", p->id);
    json_object_set_int_member(o, "tab", app.headless ? g_list_index(app.panes,p)+1 :
        gtk_notebook_page_num(GTK_NOTEBOOK(app.tabs),p->page)+1);
    json_object_set_boolean_member(o,"active",app.active==p);
    if (p->drawer) json_object_set_string_member(o,"drawer",gtk_widget_get_visible(p->box) ? "open" : "hidden");
    json_object_set_string_member(o,"title",title);
    if (p->background_title) json_object_set_string_member(o,"background",p->background_title);
    json_object_set_int_member(o,"pid",p->pid);
    json_object_set_boolean_member(o,"running",p->pid>0);
    if (!p->pid) json_object_set_int_member(o,"exit_code",p->status);
    json_object_set_int_member(o,"cols",t->cols);
    json_object_set_int_member(o,"rows",t->rows);
    json_object_set_int_member(o,"cell_width",t->cw);
    json_object_set_int_member(o,"cell_height",t->ch);
    json_object_set_string_member(o,"renderer",render_name(p));
    json_object_set_int_member(o,"image_frames",t->frame_serial);
    json_object_set_int_member(o,"shared_frames",t->shared_frames);
    json_object_set_int_member(o,"drawn_frames",p->drawn_frames);
    json_object_set_int_member(o,"padding",app.cfg.padding);
    json_object_set_int_member(o,"history",t->alt ? 0 : t->count);
    json_object_set_int_member(o,"offset",t->offset);
    json_object_set_boolean_member(o,"alternate",t->alt);
    json_object_set_boolean_member(o,"mouse",t->mouse!=0);
    json_object_set_int_member(o,"cursor_col",cur.col);
    json_object_set_int_member(o,"cursor_row",cur.row);
    json_object_set_boolean_member(o,"cursor_visible",t->cursor && !t->offset);
}

static char *screen_text(Term *t, int history) {
    int extra = t->alt ? 0 : MIN(history,t->count-t->offset);
    GString *s = g_string_new(NULL);
    for (int y=-extra; y<t->rows; y++) {
        if (y != -extra) g_string_append_c(s,'\n');
        for (int x=0; x<t->cols; x++) {
            VTermScreenCell c = term_cell(t,y,x);
            if (c.chars[0] == UINT32_MAX) continue;
            if (!c.chars[0] || c.attrs.conceal) {
                g_string_append_c(s,' ');
                if (c.width == 2) g_string_append_c(s,' ');
                continue;
            }
            for (int i=0; i<VTERM_MAX_CHARS_PER_CELL && c.chars[i]; i++)
                g_string_append_unichar(s,g_unichar_validate(c.chars[i]) ? c.chars[i] : 0xfffd);
        }
        while (s->len && s->str[s->len-1]==' ') g_string_truncate(s,s->len-1);
        if (s->len > 4*1024*1024) { g_string_free(s,TRUE); return NULL; }
    }
    return g_string_free(s,FALSE);
}

static cairo_status_t png_write(void *user, const unsigned char *data, unsigned len) {
    GByteArray *bytes = user;
    if (bytes->len + len > 20*1024*1024) return CAIRO_STATUS_WRITE_ERROR;
    g_byte_array_append(bytes,data,len);
    return CAIRO_STATUS_SUCCESS;
}

static cairo_surface_t *tab_snapshot(Pane *target, JsonObject *o) {
    GtkWidget *page = target->page;
    int w = gtk_widget_get_allocated_width(page);
    int h = gtk_widget_get_allocated_height(page);
    if (w<2 || h<2 || (gint64)w*h>16000000 || w>16384 || h>16384) return NULL;
    cairo_surface_t *tab = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,w,h);
    cairo_t *cr = cairo_create(tab);
    cairo_set_source_rgb(cr,0.41,0.45,0.51);
    cairo_paint(cr);
    cairo_set_operator(cr,CAIRO_OPERATOR_SOURCE);
    JsonArray *regions = json_array_new();
    json_object_set_array_member(o,"regions",regions);
    for (GList *it=app.panes; it; it=it->next) {
        Pane *p = it->data;
        if (p->page != page || !gtk_widget_get_visible(p->box)) continue;
        int x, y;
        cairo_surface_t *part = render_snapshot(p);
        if (!part || !gtk_widget_translate_coordinates(p->box,page,0,0,&x,&y)) {
            if (part) cairo_surface_destroy(part);
            cairo_destroy(cr);
            cairo_surface_destroy(tab);
            return NULL;
        }
        int width = gtk_widget_get_allocated_width(p->box);
        int height = gtk_widget_get_allocated_height(p->box);
        cairo_set_source_surface(cr,part,x,y);
        cairo_pattern_set_extend(cairo_get_source(cr),CAIRO_EXTEND_PAD);
        cairo_rectangle(cr,x,y,width,height);
        cairo_fill(cr);
        cairo_surface_destroy(part);
        JsonObject *region = json_object_new();
        json_object_set_int_member(region,"pane",p->id);
        json_object_set_int_member(region,"x",x);
        json_object_set_int_member(region,"y",y);
        json_object_set_int_member(region,"width",width);
        json_object_set_int_member(region,"height",height);
        json_array_add_object_element(regions,region);
    }
    cairo_destroy(cr);
    return tab;
}

static bool capture(Pane *p, JsonObject *o, bool tab) {
    cairo_surface_t *image = tab && !app.headless ? tab_snapshot(p,o) : render_snapshot(p);
    if (!image) return false;
    json_object_set_int_member(o,"width",cairo_image_surface_get_width(image));
    json_object_set_int_member(o,"height",cairo_image_surface_get_height(image));
    g_autoptr(GByteArray) bytes = g_byte_array_new();
    cairo_status_t status = cairo_surface_write_to_png_stream(image,png_write,bytes);
    cairo_surface_destroy(image);
    if (status != CAIRO_STATUS_SUCCESS) return false;
    g_autofree char *data = g_base64_encode(bytes->data,bytes->len);
    json_object_set_string_member(o,"png",data);
    return true;
}

static bool press(Term *t, const char *key) {
    static const struct { const char *name; guint code; } keys[] = {
        {"enter",GLFW_FKEY_ENTER}, {"return",GLFW_FKEY_ENTER}, {"escape",GLFW_FKEY_ESCAPE},
        {"esc",GLFW_FKEY_ESCAPE}, {"tab",GLFW_FKEY_TAB}, {"backspace",GLFW_FKEY_BACKSPACE},
        {"delete",GLFW_FKEY_DELETE}, {"insert",GLFW_FKEY_INSERT}, {"space",' '},
        {"up",GLFW_FKEY_UP}, {"down",GLFW_FKEY_DOWN}, {"left",GLFW_FKEY_LEFT},
        {"right",GLFW_FKEY_RIGHT}, {"home",GLFW_FKEY_HOME}, {"end",GLFW_FKEY_END},
        {"pageup",GLFW_FKEY_PAGE_UP}, {"pagedown",GLFW_FKEY_PAGE_DOWN}
    };
    KeyInput k = {0};
    while (key[0] && key[1] && strchr(key,'+')) {
        if (!g_ascii_strncasecmp(key,"ctrl+",5)) { k.mods |= CTRL; key+=5; }
        else if (!g_ascii_strncasecmp(key,"shift+",6)) { k.mods |= SHIFT; key+=6; }
        else if (!g_ascii_strncasecmp(key,"alt+",4)) { k.mods |= ALT; key+=4; }
        else return false;
    }
    for (size_t i=0; i<G_N_ELEMENTS(keys); i++)
        if (!g_ascii_strcasecmp(key,keys[i].name)) k.key = keys[i].code;
    if (!k.key && *key && !*g_utf8_next_char(key)) {
        gunichar c = g_utf8_get_char(key);
        if (!g_unichar_isprint(c)) return false;
        k.key = g_unichar_tolower(c);
        if (k.key != c) k.mods |= SHIFT;
    }
    if (!k.key && (*key=='f' || *key=='F')) {
        char *end;
        long n = strtol(key+1,&end,10);
        if (!*end && n>=1 && n<=35) k.key = GLFW_FKEY_F1+n-1;
    }
    if (!k.key) return false;
    char text[8] = {0};
    if (k.key < GLFW_FKEY_FIRST || k.key > GLFW_FKEY_LAST) {
        if (k.mods & SHIFT) k.shifted_key = g_unichar_toupper(k.key);
        if (!(k.mods & (CTRL | ALT))) {
            g_unichar_to_utf8(k.shifted_key ? k.shifted_key : k.key,text);
            k.text = text;
        }
    }
    term_key(t,&k);
    k.action = RELEASE;
    k.text = NULL;
    term_key(t,&k);
    return true;
}

static void activate(Pane *p) {
    if (!app.headless) {
        GtkNotebook *tabs = GTK_NOTEBOOK(app.tabs);
        gtk_notebook_set_current_page(tabs,gtk_notebook_page_num(tabs,p->page));
    }
    focus_pane(p);
}

// NULL means a wait is pending. Resolve IDs again on every wakeup because a
// user or another client may close a pane or change focus while we wait.
static JsonObject *dispatch(Peer *peer) {
    JsonObject *q = peer->request;
    const char *op = json_object_get_string_member(q,"op");
    g_autoptr(JsonObject) o = reply(NULL);
    json_object_set_string_member(o,"session",server.name);
    json_object_set_boolean_member(o,"headless",app.headless);
#define IS(name) (!strcmp(op,name))
#define INT(name,def) json_object_get_int_member_with_default(q,name,def)
#define STR(name) json_object_get_string_member(q,name)
    if (IS("browser")) {
        const char *error = open_browser();
        if (error) return reply(error);
    }
    if (app.browser_page && (IS("list") || IS("browser"))) {
        JsonObject *state = browser_api->state();
        json_object_set_boolean_member(state, "active", !app.active);
        json_object_set_int_member(state, "tab", gtk_notebook_page_num(GTK_NOTEBOOK(app.tabs), app.browser_page)+1);
        json_object_set_object_member(o, "browser", state);
        if (IS("browser")) return g_steal_pointer(&o);
    }
    if (IS("list")) {
        JsonArray *list = json_array_new();
        for (GList *it=app.panes; it; it=it->next) {
            JsonObject *item = json_object_new();
            describe(item,it->data);
            json_array_add_object_element(list,item);
        }
        json_object_set_array_member(o,"panes",list);
        return g_steal_pointer(&o);
    }
    Pane *p = lookup(INT("pane",0));
    if (!p && !IS("new-tab") && !IS("exec"))
        return reply(!INT("pane",0) && app.browser_page ? "Browser active. Specify a terminal pane ID" : "Pane no longer exists");
    if (IS("new-tab") || IS("split") || IS("exec")) {
        if (IS("split") && app.headless) return reply("Headless sessions use new-tab instead of splits");
        GtkOrientation orientation = GTK_ORIENTATION_HORIZONTAL;
        if (IS("split")) {
            if (!strcmp(STR("direction"),"down")) orientation = GTK_ORIENTATION_VERTICAL;
            else if (strcmp(STR("direction"),"right")) return reply("Expected right or down");
            activate(p);
        }
        g_autofree char **argv = NULL;
        if (IS("exec")) {
            JsonArray *a = json_object_get_array_member(q,"argv");
            argv = g_new0(char *,json_array_get_length(a)+1);
            for (guint i=0; i<json_array_get_length(a); i++)
                argv[i] = (char *)json_array_get_string_element(a,i);
        }
        Pane *previous = app.active;
        p = new_pane(!IS("split"),orientation,argv);
        if (!p) return reply("Cannot start PTY");
        if (IS("exec")) {
            p->held = true;
            if (previous) activate(previous);
            else if (app.browser_page) open_browser();
        }
    } else if (IS("close")) {
        json_object_set_int_member(o,"pane",p->id);
        close_pane(p);
        return g_steal_pointer(&o);
    } else if (IS("focus")) activate(p);
    else if (IS("resize")) {
        int cols = INT("cols",0), rows = INT("rows",0);
        if (!app.headless) return reply("resize is for headless sessions");
        if (cols<2 || cols>500 || rows<2 || rows>300) return reply("Invalid dimensions");
        term_resize(&p->term,rows,cols);
        pty_resize(p);
        p->revision++;
    } else if (IS("scroll")) {
        Term *t = &p->term;
        if (t->alt) return reply("Alternate screen has no history");
        t->offset = CLAMP(t->offset + INT("lines",0),0,t->count);
        p->selected = p->dragging = false;
        p->revision++;
        pane_redraw(p);
    } else if (IS("screenshot") || IS("screenshot-tab")) {
        if (!capture(p,o,IS("screenshot-tab"))) return reply("Layout unavailable or PNG exceeds size limit");
    } else if (IS("read") || IS("wait") || IS("wait-exit")) {
        int history = INT("history",0);
        if (history<0 || history>5000) return reply("History must be 0 to 5000 lines");
        if (!IS("read")) {
            int ms = INT("timeout_ms",5000);
            if (ms<0 || ms>WAIT_MAX) return reply("Timeout must be 0 to 120000 ms");
            if (IS("wait") && !*STR("text")) return reply("Missing search text");
            if (!peer->waiting) {
                json_object_set_int_member(q,"pane",p->id);
                peer->deadline = g_get_monotonic_time() + 1000LL*ms;
            }
            if (peer->waiting && peer->revision == p->revision && p->pid &&
                g_get_monotonic_time() < peer->deadline) return NULL;
            peer->revision = p->revision;
        }
        bool ready = !p->pid;
        if (!IS("wait-exit")) {
            g_autofree char *text = screen_text(&p->term,history);
            if (!text) return reply("Text exceeds 4 MiB, request fewer lines");
            ready = IS("read") || strstr(text,STR("text"));
            if (ready) json_object_set_string_member(o,"text",text);
        }
        if (!ready) {
            if (g_get_monotonic_time() >= peer->deadline) return reply("Wait timed out");
            if (!p->pid) return reply("Pane exited without a match");
            return NULL;
        }
    } else if (!IS("status")) {
        if (p->fd < 0) return reply("Pane has exited");
        if (p->queue->len > 32u*1024*1024 - REQUEST_MAX - 1024) return reply("PTY input queue full");
        Term *t = &p->term;
        if (IS("key")) {
            if (!press(t,STR("key"))) return reply("Unknown key");
        } else if (IS("click")) {
            int col = INT("col",0), row = INT("row",0), button = INT("button",1);
            if (col<0 || col>=t->cols || row<0 || row>=t->rows || button<1 || button>3)
                return reply("Invalid cell or button");
            if (!t->mouse || t->offset) return reply("Mouse reporting is inactive or scrolled back");
            if (vterm_mouse_pixels(t->vt)) {
                row = row*t->ch + t->ch/2;
                col = col*t->cw + t->cw/2;
            }
            vterm_mouse_move(t->vt,row,col,0);
            vterm_mouse_button(t->vt,button,true,0);
            vterm_mouse_button(t->vt,button,false,0);
        } else if (IS("paste")) term_paste(t,STR("text"));
        else if (IS("send") || IS("run")) {
            const char *s = IS("run") ? STR("command") : STR("text");
            if (IS("run") && strpbrk(s,"\r\n")) return reply("run takes one line");
            pty_output(s,strlen(s),p);
            if (IS("run")) press(t,"enter");
        } else return reply("Unknown operation");
        t->offset = 0;
        p->selected = p->dragging = false;
        p->revision++;
        pane_redraw(p);
    }
    describe(o,p);
    return g_steal_pointer(&o);
#undef IS
#undef INT
#undef STR
}

static void disconnect_peer(Peer *p) {
    server.peers = g_list_remove(server.peers,p);
    if (p->source) g_source_remove(p->source);
    close(p->fd);
    g_string_free(p->input,TRUE);
    if (p->request) json_object_unref(p->request);
    g_free(p->output);
    g_free(p);
}

static gboolean write_response(int fd, GIOCondition events, gpointer data) {
    (void)events;
    Peer *p = data;
    while (p->sent < p->size) {
        ssize_t n = send(fd,p->output+p->sent,p->size-p->sent,MSG_NOSIGNAL);
        if (n>0) p->sent += n;
        else if (n<0 && errno==EINTR) continue;
        else if (n<0 && errno==EAGAIN) return G_SOURCE_CONTINUE;
        else break;
    }
    p->source = 0;
    disconnect_peer(p);
    return G_SOURCE_REMOVE;
}

static void respond(Peer *p, JsonObject *result) {
    if (!result) { p->waiting = true; return; }
    p->waiting = false;
    p->deadline = g_get_monotonic_time() + 10000000;
    char *s = serialize(result);
    json_object_unref(result);
    p->size = strlen(s)+1;
    p->output = g_realloc(s,p->size+1);
    p->output[p->size-1] = '\n';
    p->output[p->size] = 0;
    // Write small replies immediately, including the final pane's close acknowledgement.
    if (write_response(p->fd,0,p))
        p->source = g_unix_fd_add(p->fd,G_IO_OUT,write_response,p);
}

static gboolean read_request(int fd, GIOCondition events, gpointer data) {
    (void)events;
    Peer *p = data;
    char buf[8192];
    ssize_t n = recv(fd,buf,sizeof buf,0);
    if (n<0 && (errno==EINTR || errno==EAGAIN)) return G_SOURCE_CONTINUE;
    if (n<=0) {
        p->source = 0;
        disconnect_peer(p);
        return G_SOURCE_REMOVE;
    }
    char *end = memchr(buf,'\n',n);
    g_string_append_len(p->input,buf,end ? end-buf : n);
    if (p->input->len<=REQUEST_MAX && !end) return G_SOURCE_CONTINUE;
    p->source = 0;
    if (p->input->len>REQUEST_MAX) respond(p,reply("Request too large"));
    else {
        if (g_utf8_validate(p->input->str,p->input->len,NULL))
            p->request = parse_object(p->input->str);
        const char *error = validate(p->request);
        respond(p,error ? reply(error) : dispatch(p));
    }
    return G_SOURCE_REMOVE;
}

static gboolean check_clients(gpointer data) {
    (void)data;
    gint64 now = g_get_monotonic_time();
    for (GList *it=server.peers, *next; it; it=next) {
        next = it->next;
        Peer *p = it->data;
        if (p->waiting) respond(p,dispatch(p));
        else if (now >= p->deadline) disconnect_peer(p);
    }
    if (!server.peers) {
        server.timer = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean incoming(int fd, GIOCondition events, gpointer data) {
    (void)events; (void)data;
    int conn = accept_control(fd);
    if (conn<0) return G_SOURCE_CONTINUE;
    if (!same_user(conn) || g_list_length(server.peers)>=16) {
        close(conn);
        return G_SOURCE_CONTINUE;
    }
    Peer *p = g_new0(Peer,1);
    p->fd = conn;
    p->input = g_string_new(NULL);
    p->deadline = g_get_monotonic_time()+5000000;
    p->source = g_unix_fd_add(conn,G_IO_IN,read_request,p);
    server.peers = g_list_prepend(server.peers,p);
    if (!server.timer) server.timer = g_timeout_add(50,check_clients,NULL);
    return G_SOURCE_CONTINUE;
}

bool agent_start(const char *session) {
    if (!endpoint(session,&server.addr)) return false;
    const char *path = server.addr.sun_path;
    g_autofree char *lock = g_strconcat(path,".lock",NULL);
    server.lock = open(lock,O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (server.lock<0 || flock(server.lock,LOCK_EX|LOCK_NB)) {
        g_printerr("Cannot lock session %s: %s\n",session,g_strerror(errno));
        return false;
    }
    // Only remove stale sockets while holding this session's exclusive lock.
    struct stat st;
    if (!lstat(path,&st) && S_ISSOCK(st.st_mode) && st.st_uid==geteuid()) unlink(path);
    server.fd = control_socket(true);
    if (server.fd<0 || bind(server.fd,(struct sockaddr *)&server.addr,sizeof server.addr) ||
        chmod(path,0600) || listen(server.fd,16)) {
        g_printerr("Cannot listen at %s: %s\n",path,g_strerror(errno));
        return false;
    }
    server.name = session;
    server.listener = g_unix_fd_add(server.fd,G_IO_IN,incoming,NULL);
    g_printerr("Agent session %s listening at %s (same-user control enabled)\n",session,path);
    return true;
}

void agent_stop(void) {
    if (server.fd<0) return;
    g_source_remove(server.listener);
    if (server.timer) g_source_remove(server.timer);
    while (server.peers) disconnect_peer(server.peers->data);
    close(server.fd);
    unlink(server.addr.sun_path);
    g_autofree char *lock = g_strconcat(server.addr.sun_path,".lock",NULL);
    unlink(lock);
    close(server.lock);
}
