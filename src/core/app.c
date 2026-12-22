/* Application: event loop, frame pacing, focus routing, layers (overlay, modal,
 * toasts), pointer routing, timers, the cross-thread post queue, and headless
 * mode. */
#include "internal.h"

static const char *k_sync_begin = "\x1b[?2026h";   /* synchronized output: no tearing */
static const char *k_sync_end   = "\x1b[?2026l";
static const char *k_mouse_on   = "\x1b[?1000h\x1b[?1003h\x1b[?1006h";   /* clicks, any motion, SGR */
static const char *k_mouse_off  = "\x1b[?1006l\x1b[?1003l\x1b[?1000l";
static const char *k_feat_on    = "\x1b[?2004h\x1b[?1004h\x1b[>1u";      /* paste, focus, kitty keys */
static const char *k_feat_off   = "\x1b[<u\x1b[?1004l\x1b[?2004l";

/* ---- lifecycle ----------------------------------------------------------- */

static int detect_color_depth(void) {
    const char *term = getenv("TERM");
    const char *ct = getenv("COLORTERM");
    if (ct && (strstr(ct, "truecolor") || strstr(ct, "24bit"))) return 2;
    if (term && (strcmp(term, "linux") == 0 || strcmp(term, "vt100") == 0 ||
                 strcmp(term, "xterm") == 0 || strcmp(term, "ansi") == 0 ||
                 strstr(term, "16color"))) return 0;
    return 1;
}

static void app_init(fp_app *app, int w, int h, int headless) {
    app->theme = fp_theme_dark();
    app->w = w > 0 ? w : 80;
    app->h = h > 0 ? h : 24;
    app->headless = headless;
    app->cur = fp__buffer_new(app->w, app->h);
    app->prev = fp__buffer_new(app->w, app->h);
    app->root = fp__widget_new_root(app);
    app->root->dir = FP_COL;
    app->root->border_color = app->theme.border;

    /* Overlay layer: above the root, hit-tested first. The toast layer fills it
     * and stacks toasts at the bottom, right-aligned, behind a flexible spacer. */
    app->overlay = fp__widget_new_root(app);
    app->overlay->dir = FP_COL;
    app->toast_layer = fp_box_new(app->overlay);
    app->toast_layer->dir = FP_COL;
    app->toast_layer->grow = 1;
    fp_box_new(app->toast_layer)->grow = 1;

    app->first_frame = 1;
    app->truecolor = 1;
    app->next_timer_id = 1;
    app->color_depth = detect_color_depth();
    fp__color_depth = app->color_depth;
}

fp_app *fp_app_new(void) {
    fp_app *app = (fp_app *)calloc(1, sizeof *app);
    if (!app) return NULL;
    int w = 0, h = 0;
    if (fp__plat_size(&w, &h) != 0 || w <= 0 || h <= 0) { w = 80; h = 24; }
    app_init(app, w, h, 0);
    return app;
}

fp_app *fp_app_new_headless(int width, int height) {
    fp_app *app = (fp_app *)calloc(1, sizeof *app);
    if (!app) return NULL;
    app_init(app, width, height, 1);
    return app;
}

void fp_app_free(fp_app *app) {
    if (!app) return;
    if (app->terminal_active) fp__plat_shutdown();
    if (app->overlay) fp__widget_free_subtree(app->overlay);
    if (app->root) fp__widget_free_subtree(app->root);
    fp__buffer_free(app->cur);
    fp__buffer_free(app->prev);
    free(app->outbuf);
    free(app);
}

fp_widget *fp_app_root(fp_app *app) { return app->root; }
fp_widget *fp_app_focused(fp_app *app) { return app->focus; }
fp_theme *fp_app_theme(fp_app *app) { return &app->theme; }

void fp_app_set_theme(fp_app *app, fp_theme t) {
    app->theme = t;
    fp__retheme_subtree(app->root, &t);
    fp__redraw_flag = 1;
}

void fp_app_size(fp_app *app, int *w, int *h) {
    if (w) *w = app->w;
    if (h) *h = app->h;
}
void fp_app_request_frame(fp_app *app) {
    (void)app;
    fp__redraw_flag = 1;
}

void fp_widget_invalidate(fp_widget *w) {
    if (!w) return;
    fp__redraw_flag = 1;
    if (w->app) w->app->dirty = 1;
}

void fp_app_quit(fp_app *app) { app->quit_requested = 1; }
double fp_app_time(fp_app *app) { return app->clock_ms / 1000.0; }
int fp_app_frames(fp_app *app) { return app->frames; }

void fp_app_on_key(fp_app *app, bool (*fn)(fp_app *, const fp_event *, void *), void *ctx) {
    app->on_key = fn;
    app->on_key_ctx = ctx;
}

void fp_app_set_color_depth(fp_app *app, int depth) {
    app->color_depth = FP_CLAMP(depth, 0, 2);
    fp__color_depth = app->color_depth;
    fp__redraw_flag = 1;
}

int fp_app_color_depth(const fp_app *app) { return app->color_depth; }

/* ---- layers and focus scope --------------------------------------------- */

fp_widget *fp__focus_root(fp_app *app) { return app->modal ? app->modal : app->root; }

fp_widget *fp_app_overlay(fp_app *app) { return app->overlay; }

static bool is_shown(const fp_widget *w) {
    for (; w; w = w->parent)
        if (!w->visible) return false;
    return true;
}

static bool in_focus_scope(const fp_app *app, const fp_widget *w) {
    if (!app->modal) return true;
    for (const fp_widget *p = w; p; p = p->parent)
        if (p == app->modal) return true;
    return false;
}

static void ensure_focus(fp_app *app) {
    if (app->focus && is_shown(app->focus) && in_focus_scope(app, app->focus)) return;
    fp_widget *first = fp__widget_next_focus(fp__focus_root(app), NULL, 1);
    if (first) fp__set_focus(app, first);
    else app->focus = NULL;
}

void fp_app_set_modal(fp_app *app, fp_widget *w) {
    if (w == app->modal) return;
    if (w && !app->modal) app->modal_return = app->focus;   /* remember where focus was */
    app->modal = w;
    if (w) {
        fp_widget *f = fp__widget_next_focus(w, NULL, 1);
        if (f) fp__set_focus(app, f);
    }
    fp__redraw_flag = 1;
}

fp_widget *fp_app_modal(fp_app *app) { return app->modal; }

void fp_app_dismiss_modal(fp_app *app) {
    fp_widget *m = app->modal;
    if (!m) return;
    fp_widget *ret = app->modal_return;
    app->modal = NULL;
    app->modal_return = NULL;
    fp_widget_destroy(m);
    if (ret && is_shown(ret) && in_focus_scope(app, ret)) fp__set_focus(app, ret);
    fp__redraw_flag = 1;
}

/* ---- toasts -------------------------------------------------------------- */

static void toast_remove(void *ctx) {
    fp_widget_destroy((fp_widget *)ctx);
}

static void toast_fade_out(void *ctx) {
    fp_widget *t = (fp_widget *)ctx;
    fp_tween(&t->alpha, 0.0, 300, FP_EASE_IN_QUAD);
    fp_timer_after(t->app, 320, toast_remove, t);
}

void fp_app_toast(fp_app *app, const char *text, int ms) {
    if (!app || !app->toast_layer) return;
    int tw = fp_text_width(text);
    int width = FP_CLAMP(tw + 4, 24, FP_MAX(24, app->w - 4));
    fp_widget *t = fp_box_new(app->toast_layer);
    fp_widget_set_size(t, width, 3);
    fp_widget_set_align(t, FP_ALIGN_END);
    fp_widget_set_border(t, FP_BORDER_ROUNDED, app->theme.accent);
    t->bg = app->theme.surface;
    t->alpha = 0.0;
    fp_widget_set_padding(t, 0, 1, 0, 1);
    fp_label_new(t, text);
    fp_tween(&t->alpha, 1.0, 200, FP_EASE_OUT_CUBIC);
    fp_timer_after(app, ms > 0 ? ms : 2500, toast_fade_out, t);
}

/* ---- cross-thread post queue --------------------------------------------- */

bool fp_app_post(fp_app *app, void (*fn)(fp_app *app, void *ctx), void *ctx) {
    if (!app || !fn) return false;
    bool ok = false;
    fp__plat_lock();
    if (app->posted_len < 64) {
        app->posted[app->posted_len].fn = fn;
        app->posted[app->posted_len].ctx = ctx;
        app->posted_len++;
        ok = true;
    }
    fp__plat_unlock();
    fp__plat_wake();
    return ok;
}

static void drain_posted(fp_app *app) {
    fp__post_item items[64];
    int n;
    fp__plat_lock();
    n = app->posted_len;
    memcpy(items, app->posted, sizeof(fp__post_item) * (size_t)n);
    app->posted_len = 0;
    fp__plat_unlock();
    for (int i = 0; i < n; i++) items[i].fn(app, items[i].ctx);
    if (n > 0) fp__redraw_flag = 1;
}

/* ---- timers -------------------------------------------------------------- */

static int timer_add(fp_app *app, int ms, fp_timer_fn fn, void *ctx, int periodic) {
    for (int i = 0; i < 64; i++) {
        fp_timer *t = &app->timers[i];
        if (t->used) continue;
        memset(t, 0, sizeof *t);
        t->used = 1;
        t->id = app->next_timer_id++;
        t->period_ms = periodic ? (ms > 0 ? ms : 1) : 0;
        t->due_ms = app->clock_ms + (ms > 0 ? ms : 0);
        t->fn = fn;
        t->ctx = ctx;
        return t->id;
    }
    return 0;
}

int fp_timer_every(fp_app *app, int ms, fp_timer_fn fn, void *ctx) {
    return timer_add(app, ms, fn, ctx, 1);
}

int fp_timer_after(fp_app *app, int ms, fp_timer_fn fn, void *ctx) {
    return timer_add(app, ms, fn, ctx, 0);
}

void fp_timer_cancel(fp_app *app, int id) {
    for (int i = 0; i < 64; i++)
        if (app->timers[i].used && app->timers[i].id == id) app->timers[i].used = 0;
}

void fp__timers_run(fp_app *app, double now) {
    for (int i = 0; i < 64; i++) {
        fp_timer *t = &app->timers[i];
        if (!t->used || t->due_ms > now) continue;
        fp_timer_fn fn = t->fn;
        void *ctx = t->ctx;
        if (t->period_ms > 0) {
            t->due_ms += t->period_ms;
            if (t->due_ms <= now) t->due_ms = now + t->period_ms;
        } else {
            t->used = 0;
        }
        fn(ctx);                       /* may add or cancel timers */
    }
}

static double next_timer_delay(fp_app *app) {
    double best = -1;
    for (int i = 0; i < 64; i++) {
        fp_timer *t = &app->timers[i];
        if (!t->used) continue;
        double d = t->due_ms - app->clock_ms;
        if (d < 0) d = 0;
        if (best < 0 || d < best) best = d;
    }
    return best;
}

/* ---- frame --------------------------------------------------------------- */

static void dim_buffer(fp_buffer *b, fp_color theme_bg) {
    fp_color black = FP_RGB(0, 0, 0);
    for (int i = 0; i < b->w * b->h; i++) {
        fp_cell *c = &b->cells[i];
        c->fg = fp_color_lerp(c->fg, black, 0.6);
        c->bg = fp_color_lerp(c->bg.set ? c->bg : theme_bg, black, 0.6);
    }
}

static void draw_frame(fp_app *app) {
    app->dirty = 0;
    fp__redraw_flag = 0;
    fp_buffer *b = app->cur;
    if (b->w != app->w || b->h != app->h) fp__buffer_resize(b, app->w, app->h);
    fp__buffer_clear(b, app->theme.bg);
    for (int i = 0; i < b->w * b->h; i++) b->cells[i].fg = app->theme.text;

    ensure_focus(app);
    app->want_frames = 0;
    fp_rect full = {0, 0, app->w, app->h};
    fp_canvas c = {b, full, 1.0};
    if (app->root) {
        fp__widget_layout(app->root, full);
        fp__widget_draw(app->root, &c);
    }
    if (app->modal) dim_buffer(b, app->theme.bg);   /* the modal sits on a dimmed screen */
    if (app->overlay) {
        fp__widget_layout(app->overlay, full);
        fp__widget_draw(app->overlay, &c);
    }
    app->frames++;
    /* Clear before the draw pass, so a widget that invalidates itself from
     * on_draw (layout switches, animation kick-offs) still gets another frame. */
}

static void present(fp_app *app) {
    int force = app->first_frame;
    size_t len = fp__render_diff(app->prev, app->cur, app->truecolor, force,
                                 &app->outbuf, &app->outcap);
    if (len > 0 || force) {
        fp__plat_write(k_sync_begin, strlen(k_sync_begin));
        fp__plat_write(app->outbuf, len);
        fp__plat_write(k_sync_end, strlen(k_sync_end));
    }
    fp__buffer_copy(app->prev, app->cur);
    app->first_frame = 0;
}

static void apply_size(fp_app *app, int w, int h) {
    app->w = w > 0 ? w : 1;
    app->h = h > 0 ? h : 1;
    fp__buffer_resize(app->cur, app->w, app->h);
    fp__buffer_resize(app->prev, app->w, app->h);
    app->first_frame = 1;
    fp__redraw_flag = 1;
}

/* ---- events -------------------------------------------------------------- */

static bool is_interactive(fp_widget *w) {
    return w->focusable || w->on_action || w->kind == FP_W_LIST || w->on_mouse;
}

/* Nearest widget from hit upward that wants pointer events. */
static fp_widget *pointer_target(fp_widget *hit) {
    for (fp_widget *t = hit; t; t = t->parent)
        if (is_interactive(t) || t->scrollable) return t;
    return NULL;
}

static void set_hover(fp_app *app, fp_widget *w) {
    if (app->hover == w) return;
    if (app->hover) app->hover->hovered = false;
    app->hover = w;
    if (w) w->hovered = true;
    fp__redraw_flag = 1;
}

static void scroll_keys(fp_app *app, const fp_event *ev) {
    fp_widget *s = NULL;
    for (fp_widget *p = app->focus; p && !s; p = p->parent)
        if (p->scrollable) s = p;
    if (!s) return;
    int page = s->inner.h > 1 ? s->inner.h - 1 : 1;
    switch (ev->key) {
    case FP_KEY_UP:   fp_widget_scroll_by(s, -1); break;
    case FP_KEY_DOWN: fp_widget_scroll_by(s, 1); break;
    case FP_KEY_PGUP: fp_widget_scroll_by(s, -page); break;
    case FP_KEY_PGDN: fp_widget_scroll_by(s, page); break;
    case FP_KEY_HOME: fp_widget_scroll_by(s, -(1 << 29)); break;
    case FP_KEY_END:  fp_widget_scroll_end(s); break;
    default: break;
    }
}

static void dispatch(fp_app *app, const fp_event *ev) {
    fp__redraw_flag = 1;
    if (ev->type == FP_EV_KEY) {
        /* Ctrl+Q and Ctrl+C quit unless the global key hook consumes them
         * (e.g. to ask for confirmation before discarding unsaved work). */
        if (ev->key == FP_KEY_CHAR && (ev->mods & FP_MOD_CTRL) && (ev->cp == 'q' || ev->cp == 'c')) {
            if (app->on_key && app->on_key(app, ev, app->on_key_ctx)) return;
            app->quit_requested = 1;
            return;
        }
        bool handled = false;
        fp_widget *f = app->focus;
        if (f) {
            handled = fp__widget_key(f, ev);
            for (fp_widget *p = f->parent; p && !handled; p = p->parent)
                if (p->on_key) handled = p->on_key(p, ev);
        }
        if (!handled && ev->key == FP_KEY_TAB) {
            fp__set_focus(app, fp__widget_next_focus(fp__focus_root(app), app->focus, 1));
            handled = true;
        } else if (!handled && ev->key == FP_KEY_BACKTAB) {
            fp__set_focus(app, fp__widget_next_focus(fp__focus_root(app), app->focus, -1));
            handled = true;
        }
        if (!handled && (ev->key == FP_KEY_UP || ev->key == FP_KEY_DOWN || ev->key == FP_KEY_PGUP ||
                         ev->key == FP_KEY_PGDN || ev->key == FP_KEY_HOME || ev->key == FP_KEY_END)) {
            scroll_keys(app, ev);
            handled = true;
        }
        if (!handled && ev->key == FP_KEY_ESC && app->modal) {
            fp_app_dismiss_modal(app);
            return;
        }
        if (!handled && app->on_key) app->on_key(app, ev, app->on_key_ctx);
        return;
    }
    if (ev->type == FP_EV_MOUSE) {
        fp_widget *hit = NULL, *target = NULL;
        if (app->overlay) {
            hit = fp__widget_hit(app->overlay, ev->mx, ev->my);
            target = pointer_target(hit);
            if (!target && app->modal) return;       /* clicks outside a modal are swallowed */
        }
        if (!target && !app->modal && app->root) {
            hit = fp__widget_hit(app->root, ev->mx, ev->my);
            target = pointer_target(hit);
        }
        set_hover(app, target);
        if (!target) return;

        /* Widgets with on_mouse see the raw event first, deepest first. */
        for (fp_widget *t = hit; t; t = t->parent) {
            if (t->on_mouse && t->on_mouse(t, ev)) { fp__redraw_flag = 1; return; }
        }
        if (ev->motion) return;

        if (ev->pressed && (ev->button == FP_MOUSE_WHEEL_UP || ev->button == FP_MOUSE_WHEEL_DOWN)) {
            for (fp_widget *t = target; t; t = t->parent) {
                if (t->scrollable) {
                    fp_widget_scroll_by(t, ev->button == FP_MOUSE_WHEEL_UP ? -3 : 3);
                    return;
                }
            }
        }
        if (ev->pressed && ev->button == FP_MOUSE_LEFT && target->focusable) fp__set_focus(app, target);
        fp__widget_click(target, ev);
        return;
    }
    /* FP_EV_FOCUS and FP_EV_RESIZE only need a redraw (set above). */
}

/* Advances animations and timers by dt_ms of app time. */
static void advance(fp_app *app, double dt_ms) {
    app->clock_ms += dt_ms;
    fp__anim_tick(dt_ms);
    fp__timers_run(app, app->clock_ms);
}

/* ---- headless ------------------------------------------------------------ */

void fp_app_step(fp_app *app, int dt_ms, const fp_event *ev) {
    drain_posted(app);
    if (ev) dispatch(app, ev);
    advance(app, dt_ms > 0 ? dt_ms : 0);
    draw_frame(app);
}

uint32_t fp_app_cell(fp_app *app, int x, int y, fp_style *st) {
    if (x < 0 || y < 0 || x >= app->cur->w || y >= app->cur->h) return 0;
    fp_cell *c = &app->cur->cells[y * app->cur->w + x];
    if (st) {
        st->fg = c->fg;
        st->bg = c->bg;
        st->attrs = c->attrs;
    }
    return c->cp;
}

char *fp_app_dump_text(fp_app *app) {
    size_t cap = (size_t)app->w * (size_t)app->h * 8 + app->h + 1;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    size_t n = 0;
    for (int y = 0; y < app->h; y++) {
        size_t rowstart = n;
        for (int x = 0; x < app->w; x++) {
            fp_cell *c = &app->cur->cells[y * app->cur->w + x];
            if (c->width == 0) continue;
            n += fp_utf8_encode(c->cp == 0 ? ' ' : c->cp, out + n);
            if (c->mark) n += fp_utf8_encode(c->mark, out + n);
        }
        while (n > rowstart && out[n - 1] == ' ') n--;   /* trim trailing blanks */
        out[n++] = '\n';
    }
    out[n] = '\0';
    return out;
}

/* ---- interactive loop ---------------------------------------------------- */

int fp_app_run(fp_app *app) {
    if (app->headless) return -1;
    if (fp__plat_init() != 0) return -1;
    app->terminal_active = 1;
    app->truecolor = fp__plat_truecolor();
    int w = 0, h = 0;
    if (fp__plat_size(&w, &h) == 0 && w > 0 && h > 0) apply_size(app, w, h);
    fp__plat_feature(k_mouse_on);
    app->mouse_on = 1;
    fp__plat_feature(k_feat_on);
    app->features_on = 1;
    app->kitty_pushed = 1;

    app->running = 1;
    double last = fp__plat_now_ms();
    uint8_t buf[1024];
    fp_event evs[64];

    while (app->running && !app->quit_requested) {
        double now = fp__plat_now_ms();
        double dt = now - last;
        last = now;
        if (dt < 0) dt = 0;
        if (dt > 100) dt = 100;   /* after a suspend, don't jump the animations */

        /* How long may we block? Frames while animating, otherwise until the next timer. */
        int timeout = 250;
        if (fp_tween_active() || app->want_frames || fp__redraw_flag) timeout = 16;
        double td = next_timer_delay(app);
        if (td >= 0 && td < timeout) timeout = (int)td;
        if (app->input.len > 0 && timeout > 50) timeout = 50;   /* pending lone ESC */

        int n = fp__plat_read(buf, sizeof buf, timeout);
        bool eof = n < 0;             /* input closed: draw what is pending, then leave */
        if (eof) n = 0;
        if (n > 0) {
            int count = fp__input_feed(&app->input, buf, (size_t)n, evs, 64);
            for (int i = 0; i < count; i++) dispatch(app, &evs[i]);
        } else if (app->input.len > 0) {
            int count = fp__input_flush(&app->input, evs, 64);
            for (int i = 0; i < count; i++) dispatch(app, &evs[i]);
        }

        drain_posted(app);

        if (fp__plat_take_resize()) {
            if (fp__plat_size(&w, &h) == 0) apply_size(app, w, h);
        }

        advance(app, dt);
        if (fp__redraw_flag || app->want_frames || app->dirty || app->first_frame) {
            draw_frame(app);
            present(app);
        }
        if (eof) break;
    }

    if (app->features_on) {
        fp__plat_feature(k_feat_off);
        app->features_on = 0;
    }
    if (app->mouse_on) {
        fp__plat_feature(k_mouse_off);
        app->mouse_on = 0;
    }
    fp__plat_shutdown();
    app->terminal_active = 0;
    return 0;
}
