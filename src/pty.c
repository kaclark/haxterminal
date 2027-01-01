#define _GNU_SOURCE
#include "app.h"
#include <errno.h>
#include <fcntl.h>
#include <glib-unix.h>
#ifdef __APPLE__
#include <crt_externs.h>
#include <util.h>
#else
#include <pty.h>
#endif
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static struct winsize winsize(Term *t) {
    return (struct winsize){.ws_row=t->rows, .ws_col=t->cols,
        .ws_xpixel=t->cols*t->cw, .ws_ypixel=t->rows*t->ch};
}

void pty_resize(Pane *p) {
    struct winsize size = winsize(&p->term);
    if (p->fd >= 0) ioctl(p->fd, TIOCSWINSZ, &size);
}

static gboolean writable(int fd, GIOCondition cond, gpointer data) {
    Pane *p = data;
    size_t sent = 0;
    while (sent < p->queue->len && !(cond & (G_IO_ERR | G_IO_HUP))) {
        ssize_t n = write(fd, p->queue->data + sent, p->queue->len - sent);
        if (n > 0) sent += n;
        else if (n < 0 && errno == EINTR) continue;
        else if (n < 0 && errno == EAGAIN) {
            g_byte_array_remove_range(p->queue, 0, sent);
            return G_SOURCE_CONTINUE;
        } else break;
    }
    g_byte_array_set_size(p->queue, 0);
    p->write_id = 0;
    return G_SOURCE_REMOVE;
}

void pty_output(const char *s, size_t len, void *user) {
    Pane *p = user;
    if (p->fd < 0 || !len) return;
    if (len > 32u*1024*1024 - p->queue->len) return;
    g_byte_array_append(p->queue, (const guint8 *)s, len);
    if (!p->write_id)
        p->write_id = g_unix_fd_add(p->fd, G_IO_OUT | G_IO_ERR | G_IO_HUP, writable, p);
}

static gboolean readable(int fd, GIOCondition cond, gpointer data) {
    Pane *p = data;
    char buf[16384];
    bool done = false;
    // Yield to the UI between bursts, even if a process writes continuously.
    for (int i = 0; i < 16; i++) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n > 0) term_feed(&p->term, buf, n);
        else if (n < 0 && errno == EINTR) continue;
        else {
            done = n == 0 || errno != EAGAIN || (cond & (G_IO_HUP | G_IO_ERR));
            break;
        }
    }
    p->revision++;
    if (!p->term.mouse) g_clear_pointer(&p->background_title, g_free);
    update_title(p);
    pane_redraw(p);
    if (done) p->read_id = 0;
    return !done;
}

static void exited(GPid pid, int status, gpointer data) {
    Pane *p = data;
    p->pid = p->child_id = 0;
    g_spawn_close_pid(pid);
    p->status = app.status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    if (p->read_id) {
        g_source_remove(p->read_id);
        p->read_id = 0;
        readable(p->fd, G_IO_HUP, p);
    }
    if (p->held) {
        pty_close(p);
        update_title(p);
    } else close_pane(p);
}

static void reap(GPid pid, int status, gpointer data) {
    (void)status;
    (void)data;
    g_spawn_close_pid(pid);
}

// Only a local child with the inherited socket can request a shell tab.
// Never interpret a page title or escape sequence as a request to spawn.
void pty_resume(Pane *p) {
    if (!p->background_title) return;
    send(p->tab_fd, "R", 1, MSG_DONTWAIT);
    g_clear_pointer(&p->background_title, g_free);
}

#ifdef __linux__
void pty_report_focus(Pane *p, bool focused) {
    if (p->tab_fd >= 0)
        send(p->tab_fd, focused ? "F" : "U", 1, MSG_DONTWAIT);
}

void pty_report_renderer(Pane *p) {
    if (p->tab_fd >= 0)
        send(p->tab_fd, !app.software && p->gpu_name ? "G" : "C", 1, MSG_DONTWAIT);
}
#endif

static gboolean tab_request(int fd, GIOCondition cond, gpointer data) {
    Pane *p = data;
    if (cond & (G_IO_HUP | G_IO_ERR)) {
        p->tab_watch = 0;
        return G_SOURCE_REMOVE;
    }
    char request[51];
    ssize_t n = recv(fd, request, sizeof request, MSG_DONTWAIT);
    if (n == 1 && *request == 'D' && app.active == p && !p->background_title) {
        toggle_drawer(p);
        return G_SOURCE_CONTINUE;
    }
#ifdef __linux__
    if (n == 1 && *request == '?') {
        pty_report_renderer(p);
        pty_report_focus(p, gtk_widget_has_focus(p->box));
        return G_SOURCE_CONTINUE;
    }
    if (n == 1 && *request == 'G' && app.active == p && p->term.mouse) {
        toggle_renderer();
        return G_SOURCE_CONTINUE;
    }
#endif
    if (n < 2 || n > 49 || (*request != 'B' && *request != 'S')) return G_SOURCE_CONTINUE;
    request[n] = 0;
    const char *name = request + 1;
    if (strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789-") != (size_t)n-1)
        return G_SOURCE_CONTINUE;
    if (p->background_title) return G_SOURCE_CONTINUE;
    // The user may already have switched away while the request was in flight.
    if (app.active == p) {
        Pane *shell = NULL;
        for (GList *it = app.panes; it; it = it->next) {
            Pane *candidate = it->data;
            if (candidate->id == p->shell_id && candidate->fd >= 0 &&
                tcgetpgrp(candidate->fd) == candidate->pid &&
                !candidate->background_title && !candidate->term.mouse && !candidate->term.alt)
                shell = candidate;
        }
        GtkNotebook *tabs = GTK_NOTEBOOK(app.tabs);
        if (shell) {
            gtk_notebook_set_current_page(tabs, gtk_notebook_page_num(tabs, shell->page));
            focus_pane(shell);
        } else {
            shell = new_pane(true, 0, NULL);
            if (shell) {
                p->shell_id = shell->id;
                gtk_notebook_reorder_child(tabs, shell->page, gtk_notebook_page_num(tabs, p->page)+1);
            }
        }
    }
    p->background_title = *request == 'S' ? g_strdup_printf("[Suspended] %s", name) : g_strdup(name);
    if (app.active == p) pty_resume(p);
    update_title(p);
    return G_SOURCE_CONTINUE;
}

void pty_close(Pane *p) {
    if (p->tab_watch) g_source_remove(p->tab_watch);
    p->tab_watch = 0;
    if (p->tab_fd >= 0) close(p->tab_fd);
    p->tab_fd = -1;
    g_clear_pointer(&p->background_title, g_free);
    if (p->term.frame_fd >= 0) close(p->term.frame_fd);
    p->term.frame_fd = -1;
    if (p->read_id) g_source_remove(p->read_id);
    if (p->write_id) g_source_remove(p->write_id);
    if (p->child_id) {
        g_source_remove(p->child_id);
        g_child_watch_add(p->pid, reap, NULL);
        kill(p->pid, SIGHUP);
    }
    if (p->fd >= 0) close(p->fd);
    p->fd = -1;
    p->read_id = p->write_id = p->child_id = 0;
    g_clear_pointer(&p->queue, g_byte_array_unref);
}

bool pty_start(Pane *p, char **cmd) {
    const char *shell = g_getenv("SHELL");
    if (!shell || !*shell) {
        struct passwd *pw = getpwuid(getuid());
        shell = pw && *pw->pw_shell ? pw->pw_shell : "/bin/sh";
    }
    char *fallback[] = {(char *)shell, app.login_shell ? "-l" : NULL, NULL};
    if (!cmd || !*cmd) cmd = fallback;
    struct winsize size = winsize(&p->term);
    char **env = g_get_environ();
    env = g_environ_setenv(env, "TERM", "xterm-256color", TRUE);
    env = g_environ_setenv(env, "COLORTERM", "truecolor", TRUE);
    env = g_environ_setenv(env, "TERM_PROGRAM", "haxterminal", TRUE);
    if (app.browser_profile)
        env = g_environ_setenv(env, "HAXCHAFA_PROFILE", app.browser_profile, TRUE);
    if (app.session) env = g_environ_setenv(env, "HAXTERMINAL_AGENT", "1", TRUE);
    // Chafa detects the Kitty graphics protocol from the terminal PID.
    // Keep TERM usable on systems without the xterm-kitty terminfo entry.
    g_autofree char *pid = g_strdup_printf("%ld", (long)getpid());
    env = g_environ_setenv(env, "KITTY_PID", pid, TRUE);
    // A new PTY is outside any multiplexer that launched this window.
    env = g_environ_unsetenv(env, "TMUX");
    env = g_environ_unsetenv(env, "TMUX_PANE");
    env = g_environ_unsetenv(env, "STY");
    env = g_environ_unsetenv(env, "KITTY_LISTEN_ON");
    env = g_environ_unsetenv(env, "KITTY_WINDOW_ID");
    env = g_environ_unsetenv(env, "LINES");
    env = g_environ_unsetenv(env, "COLUMNS");
    env = g_environ_unsetenv(env, "HAXTERMINAL_TAB_FD");
    int tabs[2] = {-1, -1};
    if (!app.headless && socketpair(AF_UNIX, SOCK_DGRAM, 0, tabs) == 0) {
        p->tab_fd = tabs[0];
        fcntl(p->tab_fd, F_SETFD, FD_CLOEXEC);
        g_autofree char *value = g_strdup_printf("%d", tabs[1]);
        env = g_environ_setenv(env, "HAXTERMINAL_TAB_FD", value, TRUE);
    }
    env = g_environ_unsetenv(env, "HAXTERMINAL_FRAME_FD");
#if defined(__linux__) || defined(__APPLE__)
    // A private channel per PTY for frame handles and release notifications.
    int channel[2];
    int sender = -1;
#ifdef __APPLE__
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, channel) == 0) {
        fcntl(channel[0], F_SETFD, FD_CLOEXEC);
        fcntl(channel[1], F_SETFD, FD_CLOEXEC);
#else
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, channel) == 0) {
#endif
        p->term.frame_fd = channel[0];
        sender = channel[1];
        int limit = 4096;
        setsockopt(sender, SOL_SOCKET, SO_SNDBUF, &limit, sizeof limit);
        g_autofree char *value = g_strdup_printf("%d", sender);
        env = g_environ_setenv(env, "HAXTERMINAL_FRAME_FD", value, TRUE);
    }
#endif
    p->pid = forkpty(&p->fd, NULL, NULL, &size);
    if (p->pid == 0) {
#if defined(__linux__) || defined(__APPLE__)
        if (sender >= 0) fcntl(sender, F_SETFD, 0);
#endif
        signal(SIGPIPE, SIG_DFL);
        signal(SIGHUP, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        signal(SIGQUIT, SIG_DFL);
#ifdef __APPLE__
        // Darwin's execvp searches PATH using the child's own environment.
        *_NSGetEnviron() = env;
        execvp(cmd[0], cmd);
#else
        execvpe(cmd[0], cmd, env);
#endif
        const char msg[] = "haxterminal: cannot execute command\n";
        ssize_t ignored = write(2, msg, sizeof msg - 1);
        (void)ignored;
        _exit(127);
    }
    int err = errno;
    if (tabs[1] >= 0) close(tabs[1]);
#if defined(__linux__) || defined(__APPLE__)
    if (sender >= 0) close(sender);
#endif
    g_strfreev(env);
    if (p->pid < 0) {
        p->fd = -1;
        g_printerr("forkpty failed: %s\n", g_strerror(err));
        return false;
    }
    fcntl(p->fd, F_SETFD, FD_CLOEXEC);
    fcntl(p->fd, F_SETFL, O_NONBLOCK);
    p->queue = g_byte_array_new();
    if (p->tab_fd >= 0)
        p->tab_watch = g_unix_fd_add(p->tab_fd, G_IO_IN | G_IO_ERR | G_IO_HUP, tab_request, p);
    p->read_id = g_unix_fd_add_full(G_PRIORITY_DEFAULT_IDLE, p->fd, G_IO_IN | G_IO_HUP | G_IO_ERR, readable, p, NULL);
    p->child_id = g_child_watch_add(p->pid, exited, p);
    return true;
}
