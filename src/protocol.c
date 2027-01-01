#define _GNU_SOURCE
#include "protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define TEXT(name) {name, G_TYPE_STRING, false}
#define INT(name) {name, G_TYPE_INT64, false}
#define OPT(name) {name, G_TYPE_INT64, true}
const Operation operations[] = {
    {"browser", "Open or focus the embedded Haxbrowser tab. Returns the profile for haxctl and haxmcp.", false, {{0}}},
    {"list", "List panes with IDs, dimensions, titles, cursor, process and exit status.", false, {{0}}},
    {"status", "Inspect one pane. Coordinates start at zero.", true, {{0}}},
    {"read", "Read visible text, optionally including up to 5000 preceding rows.", true, {OPT("history")}},
    {"screenshot", "Capture this pane as PNG, including inline graphics.", true, {{0}}},
    {"screenshot-tab", "Capture the terminal panes in one tab as PNG with a map of pane locations.", true, {{0}}},
    {"send", "Send literal UTF-8 bytes without appending Enter.", true, {TEXT("text")}},
    {"paste", "Paste text using the application's bracketed paste mode.", true, {TEXT("text")}},
    {"run", "Type one command and press Enter in an existing shell. Returns after enqueueing.", true, {TEXT("command")}},
    {"key", "Press a key, e.g. enter, escape, ctrl+c, alt+x, up, shift+tab, f5.", true, {TEXT("key")}},
    {"click", "Click a cell in a mouse-aware application. Buttons 1 to 3, default left.", true,
        {INT("col"), INT("row"), OPT("button")}},
    {"scroll", "Scroll the viewport by lines, positive towards history, negative towards live output.", true,
        {INT("lines")}},
    {"wait", "Wait for literal visible text, returning the matched screen. Timeout defaults to 5000 ms.", true,
        {TEXT("text"), OPT("timeout_ms")}},
    {"wait-exit", "Wait for an exec or held pane to exit and return its exit code. Default 5000 ms.", true,
        {OPT("timeout_ms")}},
    {"exec", "Start a program in a new held pane using an argv array. No shell expansion. Use wait-exit then read.", false,
        {{"argv", G_TYPE_POINTER, false}}},
    {"new-tab", "Create and focus a new shell pane in its own tab.", false, {{0}}},
    {"split", "Split the selected GUI pane right or down and focus a new shell.", true, {TEXT("direction")}},
    {"resize", "Resize a headless PTY in cells. Range 2..500 columns and 2..300 rows.", true,
        {INT("cols"), INT("rows")}},
    {"focus", "Select a pane and show its tab.", true, {{0}}},
    {"close", "Close a pane and hang up its process. Closing the last pane ends the session.", true, {{0}}},
    {0}
};

const Operation *operation(const char *name) {
    for (const Operation *op=operations; op->name; op++)
        if (!g_strcmp0(op->name, name)) return op;
    return NULL;
}

bool endpoint(const char *session, struct sockaddr_un *addr) {
    if (!*session || strlen(session) > 40 || strspn(session,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(session)) {
        g_printerr("Session must be 1-40 letters, digits, underscores or hyphens\n");
        return false;
    }
    g_autofree char *dir = g_build_filename(g_get_user_runtime_dir(), "haxterminal", NULL);
    if (g_mkdir_with_parents(dir, 0700) < 0) {
        g_printerr("Cannot create %s: %s\n", dir, g_strerror(errno));
        return false;
    }
    struct stat st;
    if (lstat(dir,&st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077)) {
        g_printerr("Expected a private directory owned by this user at %s\n", dir);
        return false;
    }
    *addr = (struct sockaddr_un){.sun_family=AF_UNIX};
#ifdef __APPLE__
    addr->sun_len = sizeof *addr;
#endif
    if (g_snprintf(addr->sun_path, sizeof addr->sun_path, "%s/%s.sock", dir, session)
            >= (int)sizeof addr->sun_path) {
        g_printerr("Socket path too long\n");
        return false;
    }
    return true;
}

#ifdef __APPLE__
// Darwin lacks accept4 and socket creation flags. Set these before handing
// the descriptor to the main loop, where a new pane could inherit it.
static int configure_socket(int fd, bool nonblocking) {
    if (fd < 0) return -1;
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 ||
        (nonblocking && fcntl(fd, F_SETFL, O_NONBLOCK) < 0)) {
        int err = errno;
        close(fd);
        errno = err;
        return -1;
    }
    return fd;
}

int control_socket(bool nonblocking) {
    return configure_socket(socket(AF_UNIX, SOCK_STREAM, 0), nonblocking);
}

int accept_control(int listener) {
    return configure_socket(accept(listener, NULL, NULL), true);
}

bool same_user(int fd) {
    uid_t uid;
    gid_t gid;
    return !getpeereid(fd, &uid, &gid) && uid == geteuid();
}
#else
int control_socket(bool nonblocking) {
    return socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | (nonblocking ? SOCK_NONBLOCK : 0), 0);
}

int accept_control(int listener) {
    return accept4(listener, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
}

bool same_user(int fd) {
    struct ucred peer;
    socklen_t size = sizeof peer;
    return !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) && peer.uid == geteuid();
}
#endif

char *serialize(JsonObject *object) {
    g_autoptr(JsonNode) root = json_node_new(JSON_NODE_OBJECT);
    json_node_set_object(root, object);
    return json_to_string(root, FALSE);
}

JsonObject *parse_object(const char *line) {
    g_autoptr(JsonNode) root = json_from_string(line, NULL);
    if (!root || !JSON_NODE_HOLDS_OBJECT(root)) return NULL;
    return json_node_dup_object(root);
}

JsonObject *reply(const char *error) {
    JsonObject *o = json_object_new();
    json_object_set_boolean_member(o,"ok",!error);
    if (error) json_object_set_string_member(o,"error",error);
    return o;
}

const char *validate(JsonObject *req) {
    if (!req) return "Expected one JSON object";
    JsonNode *name = json_object_get_member(req,"op");
    if (!name || json_node_get_value_type(name) != G_TYPE_STRING) return "Missing operation";
    const Operation *op = operation(json_node_get_string(name));
    if (!op) return "Unknown operation";
    unsigned count = 1;
    JsonNode *pane = json_object_get_member(req,"pane");
    if (pane) {
        if (!op->target || json_node_get_value_type(pane) != G_TYPE_INT64 ||
            json_node_get_int(pane) < 1 || json_node_get_int(pane) > G_MAXUINT)
            return "Invalid pane ID for this operation";
        count++;
    }
    for (unsigned i=0; i<G_N_ELEMENTS(op->fields) && op->fields[i].name; i++) {
        const Field *f = &op->fields[i];
        JsonNode *n = json_object_get_member(req,f->name);
        if (!n && f->optional) continue;
        if (!n) return "Missing required argument";
        count++;
        if (f->type == G_TYPE_POINTER) {
            if (!JSON_NODE_HOLDS_ARRAY(n)) return "Expected argv array";
            JsonArray *a = json_node_get_array(n);
            if (!json_array_get_length(a) || json_array_get_length(a)>1024) return "Invalid argv length";
            for (guint j=0; j<json_array_get_length(a); j++)
                if (json_node_get_value_type(json_array_get_element(a,j)) != G_TYPE_STRING)
                    return "Arguments must be strings";
            if (!*json_array_get_string_element(a,0)) return "Empty executable name";
        } else if (json_node_get_value_type(n) != f->type) return "Incorrect argument type";
        else if (f->type == G_TYPE_INT64 && (json_node_get_int(n) < -1000000 || json_node_get_int(n)>1000000))
            return "Argument out of range";
    }
    if (json_object_get_size(req) != count) return "Unexpected field";
    return NULL;
}
