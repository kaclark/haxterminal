#include "term.h"
#include <stdarg.h>
#include <string.h>

void term_reply(Term *t, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *s = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    t->send(s, strlen(s), t->user);
    g_free(s);
}

static int csi(const char *leader, const long args[], int n, const char *inter,
               char command, void *user) {
    Term *t = user;
    unsigned arg = CSI_ARG_OR(args[0], 0);
    if (inter) return 0;
    if (!leader && command == 'J' && arg == 2) {
        graphics_clear(&t->graphics[t->alt]);
        return 1;
    }
    if (!leader && command == 't') {
        if (arg == 14) term_reply(t, "\033[4;%d;%dt", t->ch*t->rows, t->cw*t->cols);
        else if (arg == 16) term_reply(t, "\033[6;%d;%dt", t->ch, t->cw);
        else if (arg == 18) term_reply(t, "\033[8;%d;%dt", t->rows, t->cols);
        return 1;
    }
    if (!leader || command != 'u') return 0;
    Keyboard *k = &t->keyboard[t->alt];
    unsigned char *current = &k->flags[k->index];
    unsigned mode = n > 1 ? CSI_ARG_OR(args[1], 1) : 1;
    switch (*leader) {
    case '?':
        term_reply(t, "\033[?%uu", (unsigned)*current);
        break;
    case '=':
        if (mode == 1) *current = arg & 31;
        if (mode == 2) *current |= arg & 31;
        if (mode == 3) *current &= ~arg;
        break;
    case '>':
        if (k->index + 1 == sizeof k->flags)
            memmove(k->flags, k->flags + 1, k->index);
        else k->index++;
        k->flags[k->index] = arg & 31;
        break;
    case '<':
        arg = MAX(arg, 1);
        if (arg > k->index) k->flags[0] = k->index = 0;
        else k->index -= arg;
        break;
    default: return 0;
    }
    return 1;
}

static int osc(int command, VTermStringFragment frag, void *user) {
    Term *t = user;
    if ((command != 10 && command != 11) || !frag.len || frag.str[0] != '?') return 0;
    VTermColor fg, bg;
    vterm_state_get_default_colors(t->state, &fg, &bg);
    VTermColor c = command == 10 ? fg : bg;
    term_reply(t, "\033]%d;rgb:%04x/%04x/%04x\033\\", command,
               c.rgb.red*257, c.rgb.green*257, c.rgb.blue*257);
    return 1;
}

static int property(VTermProp prop, VTermValue *v, void *user) {
    Term *t = user;
    switch (prop) {
    case VTERM_PROP_CURSORVISIBLE: t->cursor = v->boolean; break;
    case VTERM_PROP_CURSORSHAPE: t->shape = v->number; break;
    case VTERM_PROP_MOUSE: t->mouse = v->number; break;
    case VTERM_PROP_ALTSCREEN:
        t->alt = v->boolean;
        t->offset = 0;
        if (t->alt) graphics_clear(&t->graphics[1]);
        break;
    case VTERM_PROP_TITLE:
        if (v->string.initial) g_string_truncate(t->title, 0);
        if (t->title->len + v->string.len <= 4096 && v->string.len)
            g_string_append_len(t->title, v->string.str, v->string.len);
        break;
    default: break;
    }
    return 1;
}

static int push(int cols, const VTermScreenCell *cells, bool continued, void *user) {
    Term *t = user;
    if (!t->capacity) return 1;
    if (t->count == t->capacity) {
        g_free(t->history[t->start]);
        t->start = (t->start + 1) % t->capacity;
        t->count--;
    }
    Line *l = g_malloc(sizeof *l + cols*sizeof *cells);
    l->cols = cols;
    l->continued = continued;
    memcpy(l->cells, cells, cols*sizeof *cells);
    t->history[(t->start + t->count++) % t->capacity] = l;
    if (t->offset && t->offset < t->count) t->offset++;
    return 1;
}

static VTermScreenCell blank(Term *t) {
    VTermScreenCell cell = {.width = 1};
    vterm_state_get_default_colors(t->state, &cell.fg, &cell.bg);
    return cell;
}

static int pop(int cols, VTermScreenCell *cells, void *user) {
    Term *t = user;
    if (!t->count) return 0;
    Line *l = t->history[(t->start + --t->count) % t->capacity];
    if (t->offset) t->offset--;
    memcpy(cells, l->cells, MIN(l->cols,cols)*sizeof *cells);
    for (int i = l->cols; i < cols; i++) cells[i] = blank(t);
    g_free(l);
    return 1;
}

static int clear_history(void *user) {
    Term *t = user;
    while (t->count) g_free(t->history[(t->start + --t->count) % t->capacity]);
    t->offset = 0;
    return 1;
}

static int move_rect(VTermRect dst, VTermRect src, void *user) {
    Term *t = user;
    GPtrArray *images = t->graphics[t->alt].images;
    int dy = dst.start_row - src.start_row;
    if (!dy || dst.start_col || dst.end_col != t->cols) return 0;
    for (unsigned i = 0; i < images->len; i++) {
        Image *im = images->pdata[i];
        if (im->row < MAX(src.end_row, dst.end_row) &&
            im->row + im->rows > MIN(src.start_row, dst.start_row))
            im->row += dy;
    }
    return 0;
}

static void reset(void *user) {
    Term *t = user;
    memset(t->keyboard, 0, sizeof t->keyboard);
    graphics_clear(&t->graphics[0]);
    graphics_clear(&t->graphics[1]);
    VTermValue shape = {.number=t->default_shape};
    vterm_state_set_termprop(t->state, VTERM_PROP_CURSORSHAPE, &shape);
    t->offset = 0;
}

void term_init(Term *t, const Config *cfg, VTermOutputCallback *send, void *user) {
    static const VTermScreenCallbacks callbacks = {
        .settermprop = property, .moverect = move_rect, .sb_pushline4 = push,
        .sb_popline = pop, .sb_clear = clear_history
    };
    static const VTermStateFallbacks fallback = {.csi = csi, .apc = graphics_apc, .osc = osc, .reset = reset};
    *t = (Term){.rows = cfg->rows, .cols = cfg->cols, .cw = 8, .ch = 16,
                .send = send, .user = user, .capacity = cfg->scrollback, .frame_fd = -1};
    t->history = g_new0(Line *, t->capacity);
    t->title = g_string_new(NULL);
    graphics_init(&t->graphics[0]);
    graphics_init(&t->graphics[1]);
    t->vt = vterm_new(t->rows, t->cols);
    vterm_set_utf8(t->vt, 1);
    vterm_output_set_callback(t->vt, send, user);
    t->state = vterm_obtain_state(t->vt);
    t->screen = vterm_obtain_screen(t->vt);
    vterm_screen_enable_altscreen(t->screen, 1);
    vterm_screen_enable_reflow(t->screen, true);
    vterm_screen_set_callbacks(t->screen, &callbacks, t);
    vterm_screen_callbacks_has_pushline4(t->screen);
    vterm_screen_set_unrecognised_fallbacks(t->screen, &fallback, t);
    vterm_screen_set_damage_merge(t->screen, VTERM_DAMAGE_SCREEN);
    vterm_screen_set_default_colors(t->screen, &cfg->fg, &cfg->bg);
    for (int i = 0; i < 16; i++) vterm_state_set_palette_color(t->state, i, &cfg->palette[i]);
    t->default_shape = cfg->shape;
    vterm_screen_reset(t->screen, 1);
}

void term_free(Term *t) {
    vterm_free(t->vt);
    clear_history(t);
    g_free(t->history);
    g_string_free(t->title, TRUE);
    graphics_free(&t->graphics[0]);
    graphics_free(&t->graphics[1]);
}

void term_resize(Term *t, int rows, int cols) {
    if (rows == t->rows && cols == t->cols) return;
    vterm_set_size(t->vt, rows, cols);
    t->rows = rows;
    t->cols = cols;
}

void term_feed(Term *t, const char *s, size_t n) {
    vterm_input_write(t->vt, s, n);
    vterm_screen_flush_damage(t->screen);
}

void term_key(Term *t, const KeyInput *input) {
    char data[KEY_BUFFER_SIZE];
    Keyboard *k = &t->keyboard[t->alt];
    int n = encode_key_event(input, vterm_state_cursor_keys(t->state), k->flags[k->index], data);
    if (n == SEND_TEXT_TO_CHILD) t->send(input->text, strlen(input->text), t->user);
    else if (n > 0) t->send(data, n, t->user);
    if (n) t->offset = 0;
}

void term_paste(Term *t, const char *s) {
    GString *clean = g_string_new(NULL);
    for (; *s; s++) {
        if (*s == '\r' && s[1] == '\n') continue;
        if (*s != '\033') g_string_append_c(clean, *s == '\n' ? '\r' : *s);
    }
    t->offset = 0;
    vterm_keyboard_start_paste(t->vt);
    t->send(clean->str, clean->len, t->user);
    vterm_keyboard_end_paste(t->vt);
    g_string_free(clean, TRUE);
}

static Line *history_line(Term *t, int row) {
    return t->history[(t->start + t->count + row) % t->capacity];
}

VTermScreenCell term_cell(Term *t, int row, int col) {
    row -= t->offset;
    if (row < 0) {
        Line *l = history_line(t, row);
        return col < l->cols ? l->cells[col] : blank(t);
    }
    VTermScreenCell c = {0};
    vterm_screen_get_cell(t->screen, (VTermPos){row, col}, &c);
    return c;
}

char *term_selection(Term *t, VTermPos a, VTermPos b) {
    if (vterm_pos_cmp(a,b) > 0) { VTermPos tmp = a; a = b; b = tmp; }
    GString *s = g_string_new(NULL);
    for (int r = a.row; r <= b.row; r++) {
        if (r > a.row) {
            int y = r - t->offset;
            bool wrapped = y < 0 ? history_line(t, y)->continued :
                           vterm_state_get_lineinfo(t->state, y)->continuation;
            if (!wrapped) g_string_append_c(s, '\n');
        }
        int end = r == b.row ? b.col : t->cols-1;
        for (int i = r == a.row ? a.col : 0; i <= end; i++) {
            VTermScreenCell c = term_cell(t, r, i);
            if (!c.chars[0]) g_string_append_c(s, ' ');
            if (c.chars[0] == UINT32_MAX) continue;
            for (int j = 0; j < VTERM_MAX_CHARS_PER_CELL && c.chars[j]; j++)
                g_string_append_unichar(s, c.chars[j]);
        }
        while (s->len && s->str[s->len-1] == ' ') g_string_truncate(s, s->len-1);
    }
    return g_string_free(s, FALSE);
}
