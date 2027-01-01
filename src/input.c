#include "app.h"
#include <math.h>
#include <string.h>

static void scroll(Pane *p, int delta) {
    Term *t = &p->term;
    if (t->alt) return;
    t->offset = CLAMP(t->offset + delta, 0, t->count);
    p->revision++;
    p->selected = p->dragging = false;
    gtk_widget_queue_draw(p->box);
}

static void copy(Pane *p, GdkAtom atom) {
    if (!p->selected) return;
    g_autofree char *s = term_selection(&p->term, p->anchor, p->end);
    gtk_clipboard_set_text(gtk_clipboard_get(atom), s, -1);
}

static void receive(GtkClipboard *clipboard, const char *s, gpointer data) {
    (void)clipboard;
    GtkWidget *box = data;
    Pane *p = g_object_get_data(G_OBJECT(box), "pane");
    if (s && p && g_list_find(app.panes, p) && p->box == box) {
        term_paste(&p->term, s);
        gtk_widget_queue_draw(box);
    }
    g_object_unref(box);
}

static void paste(Pane *p, GdkAtom atom) {
    gtk_clipboard_request_text(gtk_clipboard_get(atom), receive, g_object_ref(p->box));
}

static unsigned mods(guint state) {
    return ((state & GDK_SHIFT_MASK) ? SHIFT : 0) |
           ((state & GDK_CONTROL_MASK) ? CTRL : 0) |
           ((state & GDK_MOD1_MASK) ? ALT : 0) |
#ifdef GDK_WINDOWING_QUARTZ
           ((state & (GDK_META_MASK | GDK_MOD2_MASK)) ? SUPER : 0) |
           ((state & GDK_LOCK_MASK) ? CAPS_LOCK : 0);
#else
           ((state & (GDK_SUPER_MASK | GDK_MOD4_MASK)) ? SUPER : 0) |
           ((state & GDK_LOCK_MASK) ? CAPS_LOCK : 0) |
           ((state & GDK_MOD2_MASK) ? NUM_LOCK : 0);
#endif
}

bool pane_action(Pane *p, guint key) {
    if (key == GDK_KEY_b) { show_browser(); return true; }
    if (!p && app.browser_page && browser_api->action(key)) return true;
    if (!p && key != GDK_KEY_t && key != GDK_KEY_Left && key != GDK_KEY_Right) return false;
    GtkNotebook *tabs = GTK_NOTEBOOK(app.tabs);
    int n = gtk_notebook_get_n_pages(tabs);
    int i = gtk_notebook_get_current_page(tabs);
    switch (key) {
    case GDK_KEY_c: copy(p, GDK_SELECTION_CLIPBOARD); break;
    case GDK_KEY_v: paste(p, GDK_SELECTION_CLIPBOARD); break;
#ifdef __linux__
    case GDK_KEY_g: toggle_renderer(); break;
#endif
    case GDK_KEY_t: new_pane(true, 0, NULL); break;
    case GDK_KEY_Return: new_pane(false, GTK_ORIENTATION_HORIZONTAL, NULL); break;
    case GDK_KEY_s: new_pane(false, GTK_ORIENTATION_VERTICAL, NULL); break;
    case GDK_KEY_j: toggle_drawer(p); break;
    case GDK_KEY_w: close_pane(p); break;
    case GDK_KEY_Left: gtk_notebook_set_current_page(tabs, (i+n-1)%n); break;
    case GDK_KEY_Right: gtk_notebook_set_current_page(tabs, (i+1)%n); break;
    case GDK_KEY_bracketleft: cycle_pane(-1); break;
    case GDK_KEY_bracketright: cycle_pane(1); break;
    case GDK_KEY_equal: case GDK_KEY_plus: case GDK_KEY_KP_Add: zoom(1); break;
    case GDK_KEY_minus: case GDK_KEY_KP_Subtract: zoom(-1); break;
    case GDK_KEY_backslash: case GDK_KEY_0: zoom(0); break;
    case GDK_KEY_Up: scroll(p, 1); break;
    case GDK_KEY_Down: scroll(p, -1); break;
    case GDK_KEY_Page_Up: scroll(p, p->term.rows); break;
    case GDK_KEY_Page_Down: scroll(p, -p->term.rows); break;
    case GDK_KEY_Home: scroll(p, p->term.count); break;
    case GDK_KEY_End: scroll(p, -p->term.count); break;
    default: return false;
    }
    return true;
}

static guint keycode(guint val) {
    if (val >= GDK_KEY_F1 && val <= GDK_KEY_F35) return GLFW_FKEY_F1 + val - GDK_KEY_F1;
    if (val >= GDK_KEY_KP_0 && val <= GDK_KEY_KP_9) return GLFW_FKEY_KP_0 + val - GDK_KEY_KP_0;
    switch (val) {
#define K(gdk,kitty) case GDK_KEY_##gdk: return GLFW_FKEY_##kitty
    K(Escape,ESCAPE); K(Return,ENTER); K(Tab,TAB); K(ISO_Left_Tab,TAB);
    K(BackSpace,BACKSPACE); K(Insert,INSERT); K(Delete,DELETE);
    K(Left,LEFT); K(Right,RIGHT); K(Up,UP); K(Down,DOWN);
    K(Home,HOME); K(End,END); K(Page_Up,PAGE_UP); K(Page_Down,PAGE_DOWN);
    K(KP_Enter,KP_ENTER); K(KP_Insert,KP_INSERT); K(KP_Delete,KP_DELETE);
    K(KP_Left,KP_LEFT); K(KP_Right,KP_RIGHT); K(KP_Up,KP_UP); K(KP_Down,KP_DOWN);
    K(KP_Home,KP_HOME); K(KP_End,KP_END); K(KP_Begin,KP_BEGIN);
    K(KP_Page_Up,KP_PAGE_UP); K(KP_Page_Down,KP_PAGE_DOWN);
    K(KP_Add,KP_ADD); K(KP_Subtract,KP_SUBTRACT); K(KP_Divide,KP_DIVIDE);
    K(KP_Decimal,KP_DECIMAL); K(KP_Multiply,KP_MULTIPLY); K(KP_Equal,KP_EQUAL);
    K(Shift_L,LEFT_SHIFT); K(Shift_R,RIGHT_SHIFT); K(Control_L,LEFT_CONTROL);
    K(Control_R,RIGHT_CONTROL); K(Alt_L,LEFT_ALT); K(Alt_R,RIGHT_ALT);
    K(Super_L,LEFT_SUPER); K(Super_R,RIGHT_SUPER); K(Menu,MENU);
#ifdef GDK_WINDOWING_QUARTZ
    K(Meta_L,LEFT_SUPER); K(Meta_R,RIGHT_SUPER);
#endif
    K(Num_Lock,NUM_LOCK); K(Caps_Lock,CAPS_LOCK); K(Scroll_Lock,SCROLL_LOCK);
    K(ISO_Level3_Shift,ISO_LEVEL3_SHIFT); K(ISO_Level5_Shift,ISO_LEVEL5_SHIFT);
    K(Pause,PAUSE); K(Print,PRINT_SCREEN);
#undef K
    default: return gdk_keyval_to_unicode(val);
    }
}

static void commit(GtkIMContext *im, const char *text, Pane *p) {
    (void)im;
    p->term.offset = 0;
    p->selected = p->dragging = false;
    pty_output(text, strlen(text), p);
    gtk_widget_queue_draw(p->box);
}

gboolean key_event(GtkWidget *widget, GdkEventKey *ev, gpointer data) {
    (void)data;
    Pane *p = app.active;
#ifdef GDK_WINDOWING_QUARTZ
    if (ev->type == GDK_KEY_PRESS && (mods(ev->state) & SUPER) && macos_key(ev)) return TRUE;
#endif
    if (!p && app.browser_page) {
        if (ev->type == GDK_KEY_PRESS && (mods(ev->state) & 63) == (CTRL | SHIFT) &&
            pane_action(NULL, gdk_keyval_to_lower(ev->keyval))) return TRUE;
        return browser_api->key(ev);
    }
    if (!p) return FALSE;
    GdkKeymap *map = gdk_keymap_get_for_display(gtk_widget_get_display(widget));
    guint base = ev->keyval, alternate = 0;
    gdk_keymap_translate_keyboard_state(map, ev->hardware_keycode, ev->state & GDK_MOD2_MASK,
                                        ev->group, &base, NULL, NULL, NULL);
    if (!base) base = ev->keyval;
    unsigned mod = mods(ev->state);
    bool up = ev->type == GDK_KEY_RELEASE;
    if (!up) {
        unsigned shortcut = mod & 63;
        if (shortcut == SHIFT && base == GDK_KEY_Insert) {
            paste(p, GDK_SELECTION_PRIMARY);
            return TRUE;
        }
        if (shortcut == (CTRL | SHIFT) && pane_action(p, base)) return TRUE;
    }
    gpointer code = GUINT_TO_POINTER(ev->hardware_keycode);
    bool held = g_hash_table_contains(p->pressed, code);
    if (up && !held) return TRUE;
    if (up) g_hash_table_remove(p->pressed, code);
    else g_hash_table_add(p->pressed, code);
    Keyboard *k = &p->term.keyboard[p->term.alt];
    guint flags = k->flags[k->index];
    KeyInput input = {.key=keycode(base), .mods=mod, .action=up ? RELEASE : held ? REPEAT : PRESS};
    guint u = gdk_keyval_to_unicode(ev->keyval);
    if (u && u != input.key && (mod & SHIFT)) input.shifted_key = u;
    if (ev->group && gdk_keymap_translate_keyboard_state(map, ev->hardware_keycode, 0, 0,
                                                          &alternate, NULL,NULL,NULL) && alternate != base)
        input.alternate_key = gdk_keyval_to_unicode(alternate);
    bool plain = !(mod & (CTRL | ALT | SUPER));
    if (plain && !(flags & 8) && input.key < GLFW_FKEY_FIRST &&
        gtk_im_context_filter_keypress(p->im, ev)) return TRUE;
    char text[8] = {0};
    if (!up && plain && u >= 32 && u != 127 && (input.key < GLFW_FKEY_FIRST ||
        (input.key >= GLFW_FKEY_KP_0 && input.key <= GLFW_FKEY_KP_SEPARATOR && !(flags & 1)))) {
        g_unichar_to_utf8(u, text);
        input.text = text;
    }
    if (!up && !ev->is_modifier) p->selected = p->dragging = false;
    term_key(&p->term, &input);
    gtk_widget_queue_draw(p->box);
    return TRUE;
}

static VTermPos cell(Pane *p, double x, double y) {
    Term *t = &p->term;
    int pad = app.cfg.padding;
    return (VTermPos){CLAMP((int)(y-pad)/t->ch, 0, t->rows-1),
                      CLAMP((int)(x-pad)/t->cw, 0, t->cols-1)};
}

static void report_pointer(Pane *p, double x, double y, VTermModifier mod) {
    Term *t = &p->term;
    VTermPos pos = cell(p, x, y);
    if (vterm_mouse_pixels(t->vt)) {
        pos.col = CLAMP((int)x - app.cfg.padding, 0, t->cols*t->cw - 1);
        pos.row = CLAMP((int)y - app.cfg.padding, 0, t->rows*t->ch - 1);
    }
    vterm_mouse_move(t->vt, pos.row, pos.col, mod);
}

static gboolean button(GtkWidget *widget, GdkEventButton *e, Pane *p) {
    focus_pane(p);
    VTermPos pos = cell(p, e->x, e->y);
    bool down = e->type != GDK_BUTTON_RELEASE;
    if (p->term.mouse && !(e->state & GDK_SHIFT_MASK) && !p->dragging) {
        VTermModifier mod = mods(e->state) & 7;
        report_pointer(p, e->x, e->y, mod);
        vterm_mouse_button(p->term.vt, e->button, down, mod);
    } else if (e->button == 2 && down) paste(p, GDK_SELECTION_PRIMARY);
    else if (e->button == 1) {
        if (down) {
            p->anchor = p->end = pos;
            p->dragging = true;
            p->selected = false;
            if (e->type == GDK_3BUTTON_PRESS) {
                p->anchor.col = 0;
                p->end.col = p->term.cols-1;
                p->selected = true;
            } else if (e->type == GDK_2BUTTON_PRESS) {
                while (p->anchor.col && g_unichar_isgraph(term_cell(&p->term,pos.row,p->anchor.col-1).chars[0]))
                    p->anchor.col--;
                while (p->end.col+1 < p->term.cols &&
                       g_unichar_isgraph(term_cell(&p->term,pos.row,p->end.col+1).chars[0]))
                    p->end.col++;
                p->selected = true;
            }
        } else {
            p->dragging = false;
            copy(p, GDK_SELECTION_PRIMARY);
        }
        gtk_widget_queue_draw(widget);
    }
    return TRUE;
}

static gboolean motion(GtkWidget *widget, GdkEventMotion *e, Pane *p) {
    VTermPos pos = cell(p, e->x, e->y);
    if (p->dragging) {
        p->end = pos;
        p->selected = true;
        gtk_widget_queue_draw(widget);
    } else if (p->term.mouse && !(e->state & GDK_SHIFT_MASK))
        report_pointer(p, e->x, e->y, mods(e->state) & 7);
    return TRUE;
}

static gboolean wheel(GtkWidget *widget, GdkEventScroll *e, Pane *p) {
    (void)widget;
    if (e->direction == GDK_SCROLL_SMOOTH) p->wheel -= e->delta_y;
    else if (e->direction == GDK_SCROLL_UP) p->wheel++;
    else if (e->direction == GDK_SCROLL_DOWN) p->wheel--;
    int steps = (int)p->wheel;
    p->wheel -= steps;
    if (p->term.mouse && !(e->state & GDK_SHIFT_MASK)) {
        VTermModifier mod = mods(e->state) & 7;
        report_pointer(p, e->x, e->y, mod);
        for (int i = 0; i < abs(steps); i++) vterm_mouse_button(p->term.vt, steps>0 ? 4 : 5, true, mod);
    } else if (p->term.alt) {
        KeyInput k = {.key=steps>0 ? GLFW_FKEY_UP : GLFW_FKEY_DOWN};
        for (int i=0; i<abs(steps)*3; i++) term_key(&p->term, &k);
    } else scroll(p, steps*3);
    return TRUE;
}

static gboolean focus(GtkWidget *widget, GdkEventFocus *e, Pane *p) {
#ifdef __linux__
    if (p->term.mouse) pty_report_focus(p, e->in);
#endif
    if (e->in) {
        gtk_im_context_set_client_window(p->im, gtk_widget_get_window(widget));
        gtk_im_context_focus_in(p->im);
        vterm_state_focus_in(p->term.state);
    } else {
        g_hash_table_remove_all(p->pressed);
        gtk_im_context_focus_out(p->im);
        gtk_im_context_set_client_window(p->im, NULL);
        vterm_state_focus_out(p->term.state);
    }
    gtk_widget_queue_draw(widget);
    return FALSE;
}

void input_init(Pane *p) {
    p->im = gtk_im_multicontext_new();
    p->pressed = g_hash_table_new(g_direct_hash, g_direct_equal);
    gtk_im_context_set_use_preedit(p->im, FALSE);
    g_signal_connect(p->im, "commit", G_CALLBACK(commit), p);
    g_object_set_data(G_OBJECT(p->box), "pane", p);
    gtk_event_box_set_above_child(GTK_EVENT_BOX(p->box), TRUE);
    gtk_widget_add_events(p->box, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
        GDK_POINTER_MOTION_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK | GDK_FOCUS_CHANGE_MASK);
    g_signal_connect(p->box, "button-press-event", G_CALLBACK(button), p);
    g_signal_connect(p->box, "button-release-event", G_CALLBACK(button), p);
    g_signal_connect(p->box, "motion-notify-event", G_CALLBACK(motion), p);
    g_signal_connect(p->box, "scroll-event", G_CALLBACK(wheel), p);
    g_signal_connect(p->box, "focus-in-event", G_CALLBACK(focus), p);
    g_signal_connect(p->box, "focus-out-event", G_CALLBACK(focus), p);
}

void input_free(Pane *p) {
    g_object_unref(p->im);
    g_hash_table_unref(p->pressed);
}
