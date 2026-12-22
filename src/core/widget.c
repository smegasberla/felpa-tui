/* Widget tree: creation, flex layout, drawing, input handling, focus. */
#include "internal.h"
#include <math.h>
#include <stdio.h>

static fp_widget *widget_new(fp_widget *parent, fp_kind kind);

/* ---- helpers ------------------------------------------------------------- */

static size_t next_boundary(const char *s, size_t len, size_t i);

static int border_thickness(const fp_widget *w) {
    return w->border != FP_BORDER_NONE ? 1 : 0;
}

static int extra_w(const fp_widget *w) { return 2 * border_thickness(w) + w->pad_l + w->pad_r; }
static int extra_h(const fp_widget *w) { return 2 * border_thickness(w) + w->pad_t + w->pad_b; }

static fp_color effective_fg(const fp_widget *w) {
    return w->fg.set ? w->fg : w->app->theme.text;
}

static fp_color effective_accent(const fp_widget *w) {
    return w->app->theme.accent;
}

/* Iterates lines of s without allocating: calls fn for each (ptr,len). */
static int count_lines(const char *s) {
    int n = 1;
    for (const char *p = s; *p; p++) if (*p == '\n') n++;
    return n;
}

static int max_line_width(const char *s) {
    int best = 0;
    const char *p = s;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char *tmp = fp__strndup(p, len);
        if (tmp) {
            int w = fp_text_width(tmp);
            if (w > best) best = w;
            free(tmp);
        }
        if (!nl) break;
        p = nl + 1;
    }
    return best;
}

/* Draws one text line clipped to maxw; returns cells used. */
static void draw_line(fp_canvas *c, int x, int y, int w, const char *s, size_t len,
                      fp_style st, fp_text_align align) {
    char *tmp = fp__strndup(s, len);
    if (!tmp) return;
    int tw = fp_text_width(tmp);
    int off = 0;
    if (align == FP_TEXT_CENTER && tw < w) off = (w - tw) / 2;
    else if (align == FP_TEXT_RIGHT && tw < w) off = w - tw;
    fp_canvas_text(c, x + off, y, tmp, st, w);
    free(tmp);
}

static void draw_text_block(fp_canvas *c, fp_rect r, const char *text, fp_style st,
                            fp_text_align align) {
    const char *p = text;
    int row = 0;
    while (*p && row < r.h) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        draw_line(c, r.x, r.y + row, r.w, p, len, st, align);
        row++;
        if (!nl) break;
        p = nl + 1;
    }
}

/* ---- creation ------------------------------------------------------------ */

fp_widget *fp__widget_new_root(fp_app *app) {
    fp_widget *w = widget_new(NULL, FP_W_BOX);
    if (!w) return NULL;
    w->app = app;
    w->border_color = app->theme.border;
    return w;
}

static fp_widget *widget_new(fp_widget *parent, fp_kind kind) {
    fp_widget *w = (fp_widget *)calloc(1, sizeof *w);
    if (!w) return NULL;
    w->kind = kind;
    w->dir = FP_COL;
    w->visible = 1;
    w->alpha = 1.0;
    w->align = FP_ALIGN_STRETCH;
    w->border = FP_BORDER_NONE;
    w->parent = parent;
    if (parent) {
        w->app = parent->app;
        if (parent->last) {
            parent->last->next = w;
            w->prev = parent->last;
        } else {
            parent->first = w;
        }
        parent->last = w;
        parent->nchildren++;
    }
    if (w->app) w->border_color = w->app->theme.border;
    return w;
}

fp_widget *fp_box_new(fp_widget *parent) {
    return widget_new(parent, FP_W_BOX);
}

fp_widget *fp_label_new(fp_widget *parent, const char *text) {
    fp_widget *w = widget_new(parent, FP_W_LABEL);
    if (!w) return NULL;
    w->as.label.text = fp__strdup(text ? text : "");
    w->as.label.align = FP_TEXT_LEFT;
    return w;
}

void fp_label_set(fp_widget *w, const char *text) {
    if (!w || w->kind != FP_W_LABEL) return;
    char *n = fp__strdup(text ? text : "");
    if (!n) return;
    free(w->as.label.text);
    w->as.label.text = n;
    fp__redraw_flag = 1;
}

static void style_focusable_chrome(fp_widget *w) {
    w->focusable = 1;
    w->border = FP_BORDER_ROUNDED;
    w->border_color = w->app->theme.border;
}

fp_widget *fp_button_new(fp_widget *parent, const char *label) {
    fp_widget *w = widget_new(parent, FP_W_BUTTON);
    if (!w) return NULL;
    style_focusable_chrome(w);
    w->bg = w->app->theme.surface;
    w->pad_l = w->pad_r = 1;
    w->as.button.label = fp__strdup(label ? label : "");
    return w;
}

fp_widget *fp_input_new(fp_widget *parent, const char *placeholder) {
    fp_widget *w = widget_new(parent, FP_W_INPUT);
    if (!w) return NULL;
    style_focusable_chrome(w);
    w->pad_l = w->pad_r = 1;
    w->bg = w->app->theme.surface;
    w->as.input.cap = 16;
    w->as.input.text = (char *)calloc(w->as.input.cap, 1);
    w->as.input.placeholder = fp__strdup(placeholder ? placeholder : "");
    return w;
}

const char *fp_input_get(fp_widget *w) {
    return (w && w->kind == FP_W_INPUT && w->as.input.text) ? w->as.input.text : "";
}

static void input_reserve(fp_widget *w, size_t need) {
    if (need + 1 <= w->as.input.cap) return;
    size_t nc = w->as.input.cap * 2;
    while (nc < need + 1) nc *= 2;
    char *n = (char *)realloc(w->as.input.text, nc);
    if (!n) abort();
    w->as.input.text = n;
    w->as.input.cap = nc;
}

void fp_input_set(fp_widget *w, const char *text) {
    if (!w || w->kind != FP_W_INPUT) return;
    size_t n = strlen(text ? text : "");
    input_reserve(w, n);
    memcpy(w->as.input.text, text ? text : "", n + 1);
    w->as.input.len = n;
    w->as.input.cursor = n;
    fp__redraw_flag = 1;
}

fp_widget *fp_list_new(fp_widget *parent, const char **items, int count) {
    fp_widget *w = widget_new(parent, FP_W_LIST);
    if (!w) return NULL;
    style_focusable_chrome(w);
    w->as.list.items = items;
    w->as.list.count = count;
    return w;
}

void fp_list_set_items(fp_widget *w, const char **items, int count) {
    if (!w || w->kind != FP_W_LIST) return;
    w->as.list.items = items;
    w->as.list.count = count;
    if (w->as.list.selected >= count) w->as.list.selected = count > 0 ? count - 1 : 0;
    fp__redraw_flag = 1;
}

fp_widget *fp_progress_new(fp_widget *parent) {
    fp_widget *w = widget_new(parent, FP_W_PROGRESS);
    if (!w) return NULL;
    w->height = 1;
    return w;
}

void fp_progress_set(fp_widget *w, double value) {
    if (!w || w->kind != FP_W_PROGRESS) return;
    w->as.progress.value = FP_CLAMP(value, 0.0, 1.0);
    fp__redraw_flag = 1;
}

void fp_progress_animate(fp_widget *w, double value, int ms) {
    if (!w || w->kind != FP_W_PROGRESS) return;
    fp_tween(&w->as.progress.value, FP_CLAMP(value, 0.0, 1.0), ms, FP_EASE_OUT_CUBIC);
}

fp_widget *fp_spinner_new(fp_widget *parent, int style) {
    fp_widget *w = widget_new(parent, FP_W_SPINNER);
    if (!w) return NULL;
    w->as.spinner.style = style;
    return w;
}

fp_widget *fp_checkbox_new(fp_widget *parent, const char *label) {
    fp_widget *w = widget_new(parent, FP_W_CHECKBOX);
    if (!w) return NULL;
    w->focusable = 1;
    w->as.checkbox.label = fp__strdup(label ? label : "");
    return w;
}

fp_widget *fp_sparkline_new(fp_widget *parent) {
    fp_widget *w = widget_new(parent, FP_W_SPARKLINE);
    w->as.spark.n = 0;
    w->as.spark.reveal = 0.0;
    w->shrink = 1;
    return w;
}

void fp_sparkline_set(fp_widget *w, const double *data, int n) {
    if (!w) return;
    if (w->as.spark.n == 0) w->as.spark.reveal = 0.0;   /* draw-in on first data */
    w->as.spark.data = data;
    w->as.spark.n = n;
    fp__redraw_flag = 1;
}

void fp_sparkline_set_range(fp_widget *w, double lo, double hi) {
    if (!w) return;
    w->as.spark.lo = lo;
    w->as.spark.hi = hi;
    fp__redraw_flag = 1;
}

fp_widget *fp_gauge_new(fp_widget *parent) {
    fp_widget *w = widget_new(parent, FP_W_GAUGE);
    w->height = 5;
    w->width = 15;
    w->alpha = 1.0;
    return w;
}

void fp_gauge_set(fp_widget *w, double value) {
    if (!w) return;
    w->as.gauge.value = FP_CLAMP(value, 0.0, 1.0);
    fp__redraw_flag = 1;
}

void fp_gauge_set_caption(fp_widget *w, const char *caption) {
    if (!w) return;
    snprintf(w->as.gauge.caption, sizeof w->as.gauge.caption, "%s", caption ? caption : "");
    fp__redraw_flag = 1;
}

fp_widget *fp_chart_new(fp_widget *parent) {
    fp_widget *w = widget_new(parent, FP_W_CHART);
    w->as.chart.nseries = 0;
    w->as.chart.reveal = 0.0;
    w->grow = 1;
    return w;
}

void fp_chart_set(fp_widget *w, const double *const *series, const int *lengths, int nseries) {
    if (!w) return;
    if (w->as.chart.nseries == 0) w->as.chart.reveal = 0.0;
    if (nseries > FP_CHART_MAX) nseries = FP_CHART_MAX;
    w->as.chart.series = series;
    w->as.chart.lengths = lengths;
    w->as.chart.nseries = nseries;
    fp__redraw_flag = 1;
}

void fp_chart_set_range(fp_widget *w, double lo, double hi) {
    if (!w) return;
    w->as.chart.lo = lo;
    w->as.chart.hi = hi;
    fp__redraw_flag = 1;
}

void fp_widget_set_bg_gradient(fp_widget *w, fp_color b) {
    if (!w) return;
    w->bg_grad = b;
    fp__redraw_flag = 1;
}

void fp_widget_set_border_gradient(fp_widget *w, fp_color b) {
    if (!w) return;
    w->border_grad = b;
    fp__redraw_flag = 1;
}

void fp_widget_set_shadow(fp_widget *w, int on) {
    if (!w) return;
    w->shadow = on;
    fp__redraw_flag = 1;
}

fp_widget *fp_custom_new(fp_widget *parent,
                         void (*on_draw)(fp_widget *, fp_canvas *, fp_rect),
                         void (*on_measure)(fp_widget *, int *, int *)) {
    fp_widget *w = widget_new(parent, FP_W_CUSTOM);
    if (!w) return NULL;
    w->on_draw = (void (*)(fp_widget *, fp_canvas *, fp_rect))on_draw;
    w->on_measure = (void (*)(fp_widget *, int *, int *))on_measure;
    return w;
}

void fp__widget_free_subtree(fp_widget *w) {
    /* Pending tweens hold pointers into the widget: cancel them first. */
    fp_tween_cancel(&w->bg);
    fp_tween_cancel(&w->fg);
    fp_tween_cancel(&w->border_color);
    fp_tween_cancel(&w->alpha);
    if (w->kind == FP_W_PROGRESS) fp_tween_cancel(&w->as.progress.value);

    if (w->on_destroy) w->on_destroy(w);
    fp_widget *c = w->first;
    while (c) {
        fp_widget *next = c->next;
        fp__widget_free_subtree(c);
        c = next;
    }
    if (w->scope) fp_scope_free(w->scope);
    fp_braille_free((fp_braille *)w->bb_cache);
    switch (w->kind) {
    case FP_W_LABEL:    free(w->as.label.text); break;
    case FP_W_BUTTON:   free(w->as.button.label); break;
    case FP_W_INPUT:    free(w->as.input.text); free(w->as.input.placeholder); break;
    case FP_W_CHECKBOX: free(w->as.checkbox.label); break;
    default: break;
    }
    free(w);
}

void fp_widget_destroy(fp_widget *w) {
    if (!w) return;
    fp_app *app = w->app;
    if (app) {
        /* If the focus lives in this subtree, drop it; the app re-picks next frame. */
        for (fp_widget *f = app->focus; f; f = f->parent) {
            if (f == w) { app->focus = NULL; break; }
        }
        if (app->root == w) app->root = NULL;
        if (app->modal == w) app->modal = NULL;
        for (fp_widget *r = app->modal_return; r; r = r->parent) {
            if (r == w) { app->modal_return = NULL; break; }
        }
        if (app->hover == w) app->hover = NULL;
    }
    if (w->parent) {
        fp_widget *p = w->parent;
        if (w->prev) w->prev->next = w->next; else p->first = w->next;
        if (w->next) w->next->prev = w->prev; else p->last = w->prev;
        p->nchildren--;
    }
    fp__widget_free_subtree(w);
    fp__redraw_flag = 1;
}

/* ---- setters ------------------------------------------------------------- */

void fp_widget_set_size(fp_widget *w, int width, int height) { w->width = width; w->height = height; fp__redraw_flag = 1; }
void fp_widget_set_grow(fp_widget *w, int grow) { w->grow = grow; fp__redraw_flag = 1; }
void fp_widget_set_padding(fp_widget *w, int t, int r, int b, int l) {
    w->pad_t = t; w->pad_r = r; w->pad_b = b; w->pad_l = l; fp__redraw_flag = 1;
}
void fp_widget_set_gap(fp_widget *w, int gap) { w->gap = gap; fp__redraw_flag = 1; }
void fp_widget_set_border(fp_widget *w, fp_border border, fp_color color) {
    w->border = border;
    if (color.set) w->border_color = color;
    fp__redraw_flag = 1;
}
void fp_widget_set_colors(fp_widget *w, fp_color fg, fp_color bg) {
    w->fg = fg;
    w->bg = bg;
    fp__redraw_flag = 1;
}
void fp_widget_set_visible(fp_widget *w, bool visible) {
    w->visible = visible ? 1 : 0;
    fp__redraw_flag = 1;
}
void fp_widget_set_align(fp_widget *w, fp_align align) { w->align = align; fp__redraw_flag = 1; }

/* ---- focus --------------------------------------------------------------- */

/* Target colours for a widget in a given state. Used both for focus
 * transitions and for theme changes, so a widget always converges on the
 * colours its current state calls for, even if it was mid-transition. */
static void state_colors(fp_widget *w, bool focused, const fp_theme *t,
                         fp_color *border, fp_color *bg, fp_color *fg, bool *has_bg, bool *has_fg) {
    *border = focused ? t->accent : t->border;
    *has_bg = (w->kind == FP_W_BUTTON || w->kind == FP_W_INPUT || w->kind == FP_W_LIST);
    *bg = focused ? fp_color_lerp(t->surface, t->accent, 0.30) : t->surface;
    *has_fg = (w->kind == FP_W_CHECKBOX);
    *fg = focused ? t->accent : t->text;
}

static void animate_state(fp_widget *w, bool focused, const fp_theme *t, int ms) {
    fp_color border, bg, fg;
    bool has_bg, has_fg;
    state_colors(w, focused, t, &border, &bg, &fg, &has_bg, &has_fg);
    if (w->border != FP_BORDER_NONE) fp_tween_color(&w->border_color, border, ms, FP_EASE_OUT_CUBIC);
    if (has_bg) fp_tween_color(&w->bg, bg, ms, FP_EASE_OUT_CUBIC);
    if (has_fg) fp_tween_color(&w->fg, fg, ms, FP_EASE_OUT_CUBIC);
}

/* Re-targets every widget of a subtree to the colours of a new theme. */
void fp__retheme_subtree(fp_widget *w, const fp_theme *t) {
    animate_state(w, w->focused != 0, t, 400);
    for (fp_widget *c = w->first; c; c = c->next) fp__retheme_subtree(c, t);
}

void fp__set_focus(fp_app *app, fp_widget *w) {
    if (app->focus == w) return;
    fp_widget *old = app->focus;
    app->focus = w;
    if (old) {
        old->focused = 0;
        animate_state(old, false, &app->theme, 220);
        if (old->on_focus) old->on_focus(old, false);
    }
    if (w) {
        w->focused = 1;
        animate_state(w, true, &app->theme, 220);
        if (w->on_focus) w->on_focus(w, true);
    }
    fp__redraw_flag = 1;
}

void fp_widget_focus(fp_widget *w) {
    if (w && w->app && w->focusable && w->visible) fp__set_focus(w->app, w);
}

/* Depth-first, tree-order list of focusable widgets; wraps around. */
static void collect_focusable(fp_widget *w, fp_widget **out, int *n, int max) {
    if (!w->visible) return;
    if (w->focusable && *n < max) out[(*n)++] = w;
    for (fp_widget *c = w->first; c; c = c->next) collect_focusable(c, out, n, max);
}

fp_widget *fp__widget_next_focus(fp_widget *root, fp_widget *from, int dir) {
    enum { MAXF = 1024 };
    fp_widget *list[MAXF];
    int n = 0;
    if (!root) return NULL;
    collect_focusable(root, list, &n, MAXF);
    if (n == 0) return NULL;
    int idx = -1;
    for (int i = 0; i < n; i++) if (list[i] == from) { idx = i; break; }
    if (idx < 0) return dir >= 0 ? list[0] : list[n - 1];
    idx = (idx + (dir >= 0 ? 1 : -1) + n) % n;
    return list[idx];
}

/* ---- measuring ----------------------------------------------------------- */

static void content_natural(fp_widget *w, int *cw, int *ch);

static void outer_natural(fp_widget *c, int *ow, int *oh) {
    int cw, ch;
    content_natural(c, &cw, &ch);
    *ow = c->width > 0 ? c->width : cw + extra_w(c);
    *oh = c->height > 0 ? c->height : ch + extra_h(c);
}

static void children_natural(fp_widget *w, int *cw, int *ch) {
    int n = 0;
    int main = 0, cross = 0;
    for (fp_widget *c = w->first; c; c = c->next) {
        if (!c->visible || c->absolute) continue;
        int ow, oh;
        outer_natural(c, &ow, &oh);
        if (w->dir == FP_ROW) { main += ow; cross = FP_MAX(cross, oh); }
        else                  { main += oh; cross = FP_MAX(cross, ow); }
        n++;
    }
    if (n > 1) main += w->gap * (n - 1);
    if (w->dir == FP_ROW) { *cw = main; *ch = cross; }
    else                  { *cw = cross; *ch = main; }
}

static void content_natural(fp_widget *w, int *cw, int *ch) {
    *cw = 0;
    *ch = 0;
    switch (w->kind) {
    case FP_W_LABEL:
        *cw = max_line_width(w->as.label.text);
        *ch = count_lines(w->as.label.text);
        break;
    case FP_W_BUTTON:
        *cw = fp_text_width(w->as.button.label);
        *ch = 1;
        break;
    case FP_W_INPUT: {
        int pw = fp_text_width(w->as.input.placeholder);
        *cw = FP_MAX(20, pw);
        *ch = 1;
        break;
    }
    case FP_W_LIST: {
        int mw = 0;
        for (int i = 0; i < w->as.list.count; i++) {
            int lw = fp_text_width(w->as.list.items[i]);
            if (lw > mw) mw = lw;
        }
        *cw = mw + 2;
        *ch = w->as.list.count;
        break;
    }
    case FP_W_PROGRESS:
        *cw = 24;
        *ch = 1;
        break;
    case FP_W_SPARKLINE:
        *cw = 12;
        *ch = 3;
        break;
    case FP_W_GAUGE:
        *cw = w->width > 0 ? w->width : 15;
        *ch = w->height > 0 ? w->height : 5;
        break;
    case FP_W_CHART:
        *cw = 32;
        *ch = 8;
        break;
    case FP_W_SPINNER:
        *cw = 1;
        *ch = 1;
        break;
    case FP_W_CHECKBOX:
        *cw = 2 + 1 + fp_text_width(w->as.checkbox.label);
        *ch = 1;
        break;
    default:
        break;
    }
    if (w->on_measure) {
        w->on_measure(w, cw, ch);
    }
    if (w->first) {
        int kw, kh;
        children_natural(w, &kw, &kh);
        if (w->kind == FP_W_BOX || w->kind == FP_W_CUSTOM) {
            *cw = kw;
            *ch = kh;
        } else {
            *cw = FP_MAX(*cw, kw);
            *ch = FP_MAX(*ch, kh);
        }
    }
}

void fp__widget_text_natural(fp_widget *w, int *cw, int *ch) {
    content_natural(w, cw, ch);
}

/* ---- layout -------------------------------------------------------------- */

static int clamp_main(const fp_widget *c, bool row, int v) {
    int lo = row ? c->min_w : c->min_h;
    int hi = row ? c->max_w : c->max_h;
    if (lo > 0 && v < lo) v = lo;
    if (hi > 0 && v > hi) v = hi;
    return v;
}

static int clamp_cross(const fp_widget *c, bool row, int v) {
    int lo = row ? c->min_h : c->min_w;
    int hi = row ? c->max_h : c->max_w;
    if (lo > 0 && v < lo) v = lo;
    if (hi > 0 && v > hi) v = hi;
    return v;
}

/* Natural size of a child along the main axis. Wrapped labels in a column
 * take their height from the width they are given. */
static int natural_main(fp_widget *c, bool row, int cross_avail) {
    int ow, oh;
    outer_natural(c, &ow, &oh);
    if (c->kind == FP_W_LABEL && c->wrap && !row && c->height == 0) {
        int avail = cross_avail - extra_w(c);
        int lines = 0;
        char **ls = fp__wrap_text(c->as.label.text, avail > 0 ? avail : 1, &lines);
        fp__free_lines(ls, lines);
        oh = lines + extra_h(c);
    }
    return row ? ow : oh;
}

/* Flex layout of the non-absolute visible children inside `in`. */
static void layout_flow(fp_widget *w, fp_rect in) {
    bool row = w->dir == FP_ROW;
    int main_total = row ? in.w : in.h;
    int cross_total = row ? in.h : in.w;
    int n = 0;
    for (fp_widget *c = w->first; c; c = c->next)
        if (c->visible && !c->absolute) n++;
    if (n == 0) return;

    fp_widget **kids = (fp_widget **)malloc(sizeof(fp_widget *) * (size_t)n);
    int *size = (int *)malloc(sizeof(int) * (size_t)n);
    bool *flex = (bool *)malloc(sizeof(bool) * (size_t)n);
    if (!kids || !size || !flex) { free(kids); free(size); free(flex); return; }

    int fixed = 0, total_grow = 0, i = 0;
    for (fp_widget *c = w->first; c; c = c->next) {
        if (!c->visible || c->absolute) continue;
        kids[i] = c;
        int declared = row ? c->width : c->height;
        if (declared > 0) {
            size[i] = clamp_main(c, row, declared);
            flex[i] = false;
        } else if (c->grow > 0) {
            size[i] = 0;
            flex[i] = true;
            total_grow += c->grow;
        } else {
            size[i] = clamp_main(c, row, natural_main(c, row, cross_total));
            flex[i] = false;
        }
        if (!flex[i]) fixed += size[i];
        i++;
    }

    int avail = main_total - w->gap * (n - 1);
    if (avail < 0) avail = 0;

    /* Flex shrink: when the content does not fit, take space from shrinkable
     * children in proportion to shrink * size, never below their minimum. */
    if (fixed > avail) {
        int over = fixed - avail;
        for (int pass = 0; pass < 8 && over > 0; pass++) {
            /* Only children still above their minimum share the cut. */
            long long wsum = 0;
            for (i = 0; i < n; i++) {
                int lo = row ? kids[i]->min_w : kids[i]->min_h;
                if (!flex[i] && kids[i]->shrink > 0 && size[i] > lo)
                    wsum += (long long)kids[i]->shrink * size[i];
            }
            if (wsum == 0) break;
            int took = 0;
            for (i = 0; i < n; i++) {
                int lo = row ? kids[i]->min_w : kids[i]->min_h;
                if (flex[i] || kids[i]->shrink <= 0 || size[i] <= lo) continue;
                int cut = (int)((long long)over * kids[i]->shrink * size[i] / wsum);
                int target = size[i] - cut;
                if (target < lo) target = lo;
                if (target < 0) target = 0;
                took += size[i] - target;
                size[i] = target;
            }
            if (took == 0) break;
            over -= took;
        }
        fixed = 0;
        for (i = 0; i < n; i++) if (!flex[i]) fixed += size[i];
    }

    int remaining = avail - fixed;
    if (remaining < 0) remaining = 0;
    if (total_grow > 0) {
        /* Share the remaining space by grow weight. A child that hits its
         * min/max is frozen at that size and the rest is shared again. */
        bool frozen[n];
        for (i = 0; i < n; i++) frozen[i] = false;
        for (int pass = 0; pass < 8; pass++) {
            /* remaining already excludes fixed children; subtract only the flex ones frozen by clamping */
            int free_space = remaining, tg = 0;
            for (i = 0; i < n; i++) {
                if (!flex[i]) continue;
                if (frozen[i]) free_space -= size[i];
                else tg += kids[i]->grow;
            }
            if (tg == 0) break;
            if (free_space < 0) free_space = 0;
            int used = 0, last = -1;
            for (i = 0; i < n; i++) {
                if (!flex[i] || frozen[i]) continue;
                int share = (int)((long long)free_space * kids[i]->grow / tg);
                size[i] = share;
                used += share;
                last = i;
            }
            if (last >= 0) size[last] += free_space - used;   /* rounding remainder */
            bool changed = false;
            for (i = 0; i < n; i++) {
                if (!flex[i] || frozen[i]) continue;
                int clamped = clamp_main(kids[i], row, size[i]);
                if (clamped != size[i]) {
                    size[i] = clamped;
                    frozen[i] = true;
                    changed = true;
                }
            }
            if (!changed) break;
        }
    }

    int cursor = row ? in.x : in.y;
    for (i = 0; i < n; i++) {
        fp_widget *c = kids[i];
        int main = size[i];
        int declared_cross = row ? c->height : c->width;
        int cross;
        if (declared_cross > 0) {
            cross = declared_cross;
        } else if (c->align == FP_ALIGN_STRETCH) {
            cross = cross_total;
        } else {
            int ow, oh;
            outer_natural(c, &ow, &oh);
            cross = row ? oh : ow;
        }
        cross = clamp_cross(c, row, cross);
        cross = FP_MIN(cross, cross_total);
        int off = 0;
        if (c->align == FP_ALIGN_CENTER) off = (cross_total - cross) / 2;
        else if (c->align == FP_ALIGN_END) off = cross_total - cross;

        fp_rect cr;
        if (row) {
            cr.x = cursor; cr.y = in.y + off; cr.w = main; cr.h = cross;
        } else {
            cr.x = in.x + off; cr.y = cursor; cr.w = cross; cr.h = main;
        }
        fp__widget_layout(c, cr);
        cursor += main + w->gap;
    }
    free(kids);
    free(size);
    free(flex);
}

void fp__widget_layout(fp_widget *w, fp_rect r) {
    w->rect = r;
    int bw = border_thickness(w);
    fp_rect in = {r.x + bw + w->pad_l, r.y + bw + w->pad_t,
                  r.w - 2 * bw - w->pad_l - w->pad_r, r.h - 2 * bw - w->pad_t - w->pad_b};
    if (in.w < 0) in.w = 0;
    if (in.h < 0) in.h = 0;
    w->inner = in;

    fp_rect flow = in;
    if (w->scrollable && w->dir == FP_COL) {
        int total = 0, cnt = 0;
        for (fp_widget *c = w->first; c; c = c->next) {
            if (!c->visible || c->absolute) continue;
            total += natural_main(c, false, in.w);
            cnt++;
        }
        if (cnt > 1) total += w->gap * (cnt - 1);
        w->content_h = total;
        fp__widget_scroll_clamp(w);
        flow = (fp_rect){in.x, in.y - w->scroll_y, in.w, FP_MAX(in.h, total)};
    } else {
        w->content_h = 0;
    }
    layout_flow(w, flow);

    /* Absolutely positioned children (overlays, dropdowns, toasts). */
    for (fp_widget *c = w->first; c; c = c->next) {
        if (!c->visible || !c->absolute) continue;
        int ow, oh;
        outer_natural(c, &ow, &oh);
        int cw = clamp_main(c, true, ow);
        int ch = clamp_main(c, false, oh);
        if (cw > in.w) cw = in.w;
        if (ch > in.h) ch = in.h;
        int x = c->center ? in.x + (in.w - cw) / 2 : in.x + c->ax;
        int y = c->center ? in.y + (in.h - ch) / 2 : in.y + c->ay;
        fp__widget_layout(c, (fp_rect){x, y, cw, ch});
    }
}

void fp__widget_scroll_clamp(fp_widget *w) {
    int max_scroll = w->content_h - w->inner.h;
    if (max_scroll < 0) max_scroll = 0;
    if (w->scroll_y > max_scroll) w->scroll_y = max_scroll;
    if (w->scroll_y < 0) w->scroll_y = 0;
}

/* ---- drawing ------------------------------------------------------------- */

static const char *k_braille[] = {"\xe2\xa0\x8b", "\xe2\xa0\x99", "\xe2\xa0\xb9", "\xe2\xa0\xb8",
                                  "\xe2\xa0\xbc", "\xe2\xa0\xb4", "\xe2\xa0\xa6", "\xe2\xa0\xa7",
                                  "\xe2\xa0\x87", "\xe2\xa0\x8f"};
static const char *k_bounce[] = {"\xe2\xa0\x81", "\xe2\xa0\x82", "\xe2\xa0\x84", "\xe2\xa0\x82"};

static void draw_progress(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = &w->app->theme;
    double target = FP_CLAMP(w->as.progress.value, 0.0, 1.0);
    /* The bar eases towards its value, so programmatic jumps glide. */
    if (!w->as.progress.has_shown) {
        w->as.progress.shown = target;
        w->as.progress.has_shown = 1;
    }
    double v = w->as.progress.shown;
    if (fabs(target - v) > 0.0015) {
        v += (target - v) * 0.22;
        w->as.progress.shown = v;
        w->app->want_frames = 1;
    } else {
        v = target;
        w->as.progress.shown = v;
    }
    int pct_w = 5;                       /* " 100%" */
    int bar_w = in.w - pct_w;
    if (bar_w < 1 || in.h < 1) return;
    /* A highlight sweeps the filled part while the row has attention, which
     * keeps idle dashboards at zero frames. */
    double phase = -1.0;
    if ((w->focused || w->hovered) && v > 0.02) {
        phase = fmod(w->app->clock_ms / 1100.0, 1.0);
        w->app->want_frames = 1;
    }
    /* eighths of a block, from empty to full */
    static const uint32_t eighths[] = {' ', 0x258F, 0x258E, 0x258D, 0x258C, 0x258B, 0x258A, 0x2589, 0x2588};
    double cells = v * bar_w;
    int full = (int)cells;
    int frac = (int)((cells - full) * 8.0);
    fp_color track_col = fp_color_lerp(t->border, t->muted, 0.45);
    fp_style tr = {track_col, {0}, 0};
    for (int x = 0; x < bar_w; x++) {
        double u = bar_w > 1 ? (double)x / (bar_w - 1) : 0;
        fp_color col = fp_color_lerp(t->accent, t->accent2, u);
        if (phase >= 0.0) {
            double d = u - phase;
            if (d > 0.5) d -= 1.0;
            else if (d < -0.5) d += 1.0;
            double k = 1.0 - fabs(d) / 0.16;
            if (k > 0.0) col = fp_color_lerp(col, FP_RGB(255, 255, 255), 0.55 * k * k);
        }
        fp_style st = {col, {0}, 0};
        if (x < full) {
            fp_canvas_put(c, in.x + x, in.y, 0x2588, st);
        } else if (x == full && frac > 0) {
            fp_canvas_put(c, in.x + x, in.y, eighths[frac], st);
        } else {
            /* Track: a light dotted rail that still reads at a glance. */
            int rest = in.x + x;
            fp_canvas_put(c, rest, in.y, (x % 2) ? 0x2591 : 0x00B7, tr);
        }
    }
    char pct[16];
    snprintf(pct, sizeof pct, "%4d%%", (int)(v * 100.0 + 0.5));
    fp_style ps = {effective_fg(w), {0}, FP_BOLD};
    fp_canvas_text(c, in.x + bar_w, in.y, pct, ps, pct_w);
}

/* ---- rich data widgets --------------------------------------------------- */

static fp_braille *bb_for(fp_widget *w, int cols, int rows) {
    if (!w->bb_cache) w->bb_cache = fp_braille_new(cols, rows);
    else fp_braille_resize((fp_braille *)w->bb_cache, cols, rows);
    fp_braille_clear((fp_braille *)w->bb_cache);
    return (fp_braille *)w->bb_cache;
}

/* Eases a reveal counter towards 1 and asks for more frames while it moves. */
static double advance_reveal(fp_widget *w, double *reveal) {
    if (*reveal < 1.0) {
        *reveal += (1.0 - *reveal) * 0.22;
        if (*reveal > 0.995) *reveal = 1.0;
        else w->app->want_frames = 1;
    }
    return *reveal;
}

/* Range from data when the widget has no explicit one. */
static void auto_range(const double *data, int n, double *lo, double *hi) {
    if (n < 1) { *lo = 0.0; *hi = 1.0; return; }
    double mn = data[0], mx = data[0];
    for (int i = 1; i < n; i++) {
        if (data[i] < mn) mn = data[i];
        if (data[i] > mx) mx = data[i];
    }
    if (mx - mn < 1e-9) { mn -= 0.5; mx += 0.5; }
    double pad = (mx - mn) * 0.12;
    *lo = mn - pad;
    *hi = mx + pad;
}

/* Number formatted for an axis label, at most maxw cells wide. */
static void axis_label(char *out, size_t cap, double v) {
    double a = v < 0 ? -v : v;
    if (a >= 1000.0) snprintf(out, cap, "%.1fk", v / 1000.0);
    else if (a >= 10.0) snprintf(out, cap, "%.0f", v);
    else if (a >= 1.0) snprintf(out, cap, "%.1f", v);
    else snprintf(out, cap, "%.2f", v);
}

static void draw_sparkline(fp_widget *w, fp_canvas *c, fp_rect in) {
    if (in.w < 2 || in.h < 1 || w->as.spark.n < 2) return;
    double reveal = advance_reveal(w, &w->as.spark.reveal);
    int n = w->as.spark.n;
    int shown = (int)((double)n * reveal);
    if (shown < 2) shown = 2;
    if (shown > n) shown = n;

    fp_color a = w->as.spark.color.set ? w->as.spark.color : w->app->theme.accent2;
    fp_color b = w->app->theme.accent;
    double lo = w->as.spark.lo, hi = w->as.spark.hi;
    if (hi <= lo) auto_range(w->as.spark.data, shown, &lo, &hi);
    fp_braille *bb = bb_for(w, in.w, in.h);
    fp_braille_series(bb, w->as.spark.data, shown, lo, hi, a, b);
    fp_braille_render(bb, c, in);

    /* Head marker on the newest sample. */
    if (in.w >= 3 && in.h >= 1) {
        double mx = (double)(in.w * 2 - 1);
        double span = hi - lo;
        double v = span > 0 ? (w->as.spark.data[shown - 1] - lo) / span : 0.5;
        double my = (double)(in.h * 4 - 1) * (1.0 - FP_CLAMP(v, 0.0, 1.0));
        fp_braille_dot(bb, mx, my, w->app->theme.text, 1.0);
        fp_braille_render(bb, c, in);
    }
}

static void draw_gauge(fp_widget *w, fp_canvas *c, fp_rect in) {
    if (in.w < 4 || in.h < 1) return;
    fp_theme *th = &w->app->theme;
    double target = w->as.gauge.value;
    double *shown = &w->as.gauge.shown;
    if (target - *shown > 0.002 || *shown - target > 0.002) {
        *shown += (target - *shown) * 0.2;
        w->app->want_frames = 1;
    } else {
        *shown = target;
    }

    if (in.h < 4 || in.w < 12) {
        /* Too small for an arc: a capped rail with the percentage still reads. */
        char pct[16];
        snprintf(pct, sizeof pct, "%3.0f%%", *shown * 100.0);
        int pw = (int)strlen(pct) + 1;
        int bar_w = in.w - pw;
        if (bar_w < 1) return;
        int cells = (int)(*shown * bar_w * 8.0 + 0.5);
        static const uint32_t eighths[] = {' ', 0x258F, 0x258E, 0x258D, 0x258C,
                                           0x258B, 0x258A, 0x2589, 0x2588};
        for (int x = 0; x < bar_w; x++) {
            int e = cells - x * 8;
            if (e <= 0) break;
            if (e > 8) e = 8;
            fp_color col = fp_color_lerp(th->accent2, th->accent,
                                         bar_w > 1 ? (double)x / (bar_w - 1) : 0);
            fp_style st = {col, {0}, 0};
            fp_canvas_put(c, in.x + x, in.y, eighths[e], st);
        }
        fp_style ps = {th->text, {0}, FP_BOLD};
        fp_canvas_text(c, in.x + bar_w, in.y, pct, ps, pw);
        return;
    }

    int has_cap = w->as.gauge.caption[0] && in.h >= 6;
    fp_braille *bb = bb_for(w, in.w, in.h);
    double cx = (double)in.w * 0.5;
    /* The hub sits on the readout row; the arc opens upwards. */
    double cy = (double)(in.h - 1 - has_cap);
    double rad = (double)in.w * 0.46;
    if (rad * 0.5 > cy - 0.25) rad = (cy - 0.25) * 2.0;
    if (rad < 1.5) rad = 1.5;

    int steps = 72;
    double a0 = 3.14159265358979323846, a1 = 0.0;
    double head = a0 + (a1 - a0) * FP_CLAMP(*shown, 0.0, 1.0);
    for (int i = 0; i < steps; i++) {
        double t0 = a0 + (a1 - a0) * (double)i / steps;
        double t1 = a0 + (a1 - a0) * (double)(i + 1) / steps;
        double fill_t = (t0 - a0) / (a1 - a0);
        fp_color col = t0 >= head ? fp_color_lerp(th->border, th->muted, 0.55)
                                  : fp_color_lerp(th->accent2, th->accent, fill_t);
        double alpha = t0 >= head ? 0.5 : 1.0;
        fp_braille_line(bb, (cx + cos(t0) * rad) * 2.0, (cy - sin(t0) * rad * 0.5) * 4.0,
                        (cx + cos(t1) * rad) * 2.0, (cy - sin(t1) * rad * 0.5) * 4.0, col, alpha);
    }
    /* Needle and hub. */
    fp_braille_line(bb, cx * 2.0, cy * 4.0, (cx + cos(head) * rad * 0.84) * 2.0,
                    (cy - sin(head) * rad * 0.5 * 0.84) * 4.0, th->text, 1.0);
    fp_braille_dot(bb, cx * 2.0, cy * 4.0, th->accent, 1.0);
    fp_braille_render(bb, c, in);

    /* Readout: the percentage under the hub, caption on the last row. */
    char pct[16];
    snprintf(pct, sizeof pct, "%.0f%%", *shown * 100.0);
    fp_style st = {th->text, {0}, 1};
    int pct_row = in.y + (int)cy;
    draw_line(c, in.x, pct_row, in.w, pct, strlen(pct), st, FP_TEXT_CENTER);
    if (has_cap) {
        fp_style cs = {th->muted, {0}, 0};
        draw_line(c, in.x, in.y + in.h - 1, in.w, w->as.gauge.caption, strlen(w->as.gauge.caption), cs,
                  FP_TEXT_CENTER);
    }
}

static void draw_chart(fp_widget *w, fp_canvas *c, fp_rect in) {
    if (in.w < 4 || in.h < 2 || w->as.chart.nseries < 1) return;
    fp_theme *th = &w->app->theme;
    double reveal = advance_reveal(w, &w->as.chart.reveal);
    fp_color pal[FP_CHART_MAX];
    pal[0] = th->accent;
    pal[1] = th->accent2;
    pal[2] = th->warning;
    pal[3] = th->success;

    double lo = w->as.chart.lo, hi = w->as.chart.hi;
    if (hi <= lo) {
        lo = 1e30; hi = -1e30;
        for (int s = 0; s < w->as.chart.nseries; s++) {
            double slo, shi;
            auto_range(w->as.chart.series[s], w->as.chart.lengths[s], &slo, &shi);
            if (slo < lo) lo = slo;
            if (shi > hi) hi = shi;
        }
        if (hi <= lo) { lo = 0.0; hi = 1.0; }
    }

    int labelw = in.w >= 20 ? 5 : 0;
    int plotw = in.w - labelw;
    int ploth = in.h;
    if (plotw < 3) { labelw = 0; plotw = in.w; }
    if (ploth < 1) return;

    fp_rect plot = {in.x + labelw, in.y, plotw, ploth};
    fp_braille *bb = bb_for(w, plot.w, plot.h);

    /* Grid: dotted horizontal rules at quarter heights. */
    for (int g = 0; g <= 4; g++) {
        double gy = (double)(plot.h * 4 - 1) * (double)g / 4.0;
        fp_color grid = fp_color_lerp(th->border, th->muted, 0.35);
        for (int x = 0; x < plot.w * 2; x += 4) fp_braille_dot(bb, (double)x, gy, grid, 1.0);
    }
    for (int s = 0; s < w->as.chart.nseries; s++) {
        const double *data = w->as.chart.series[s];
        int n = w->as.chart.lengths[s];
        if (n < 2) continue;
        int shown = (int)((double)n * reveal);
        if (shown < 2) shown = 2;
        if (shown > n) shown = n;
        fp_braille_series(bb, data, shown, lo, hi, pal[s % FP_CHART_MAX],
                          fp_color_lerp(pal[s % FP_CHART_MAX], th->bg, 0.30));
    }
    fp_braille_render(bb, c, plot);

    /* Y axis labels and baseline. */
    if (labelw) {
        fp_style ls = {th->muted, {0}, 0};
        char buf[16];
        for (int g = 0; g <= 4; g++) {
            int row = in.y + (plot.h - 1) * (4 - g) / 4;
            double v = lo + (hi - lo) * (double)g / 4.0;
            axis_label(buf, sizeof buf, v);
            int len = (int)strlen(buf);
            for (int i = 0; i < len && i < labelw - 1; i++)
                fp_canvas_put(c, in.x + labelw - 1 - len + i, row, (uint32_t)buf[i], ls);
        }
    }
}

static void draw_input(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = &w->app->theme;
    fp_style st = {effective_fg(w), {0}, 0};
    fp_style ph = {t->muted, {0}, FP_ITALIC};
    if (in.w <= 0) return;
    const char *text = w->as.input.text;
    size_t len = w->as.input.len;
    if (len == 0 && !w->focused) {
        fp_canvas_text(c, in.x, in.y, w->as.input.placeholder, ph, in.w);
        return;
    }
    /* Scroll so the caret stays visible: drop leading characters until the
     * text between the start and the caret fits in the field. */
    size_t start = 0;
    size_t cur = w->as.input.cursor;
    while (start < cur) {
        char *sub = fp__strndup(text + start, cur - start);
        int curw = sub ? fp_text_width(sub) : 0;
        free(sub);
        if (curw < in.w - 1) break;
        start = next_boundary(text, len, start);
    }
    char *visible = fp__strndup(text + start, len - start);
    if (!visible) return;
    fp_canvas_text(c, in.x, in.y, visible, st, in.w);
    free(visible);
    if (w->focused) {
        char *before = fp__strndup(text + start, cur - start);
        int cx = before ? fp_text_width(before) : 0;
        free(before);
        if (cx < in.w) {
            /* Block-style cursor: reverse the cell under the caret. */
            fp_style cs = {t->bg, effective_accent(w), 0};
            uint32_t under = ' ';
            if (cur < len) fp_utf8_decode(text + cur, len - cur, &under);
            if (under < 0x20) under = ' ';
            fp_canvas_put(c, in.x + cx, in.y, under, cs);
        }
    }
}

static void draw_list(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = &w->app->theme;
    int count = w->as.list.count;
    if (in.h <= 0 || in.w <= 0) return;
    /* keep selection visible */
    if (w->as.list.selected < w->as.list.scroll) w->as.list.scroll = w->as.list.selected;
    if (w->as.list.selected >= w->as.list.scroll + in.h)
        w->as.list.scroll = w->as.list.selected - in.h + 1;
    if (w->as.list.scroll < 0) w->as.list.scroll = 0;
    for (int row = 0; row < in.h; row++) {
        int idx = w->as.list.scroll + row;
        if (idx >= count) break;
        bool sel = idx == w->as.list.selected;
        fp_color rowbg = sel ? (w->focused ? fp_color_lerp(t->surface, t->accent, 0.55) : t->surface) : FP_NOCOLOR;
        if (sel) fp_canvas_fill(c, (fp_rect){in.x, in.y + row, in.w, 1}, rowbg);
        fp_style st = {sel ? t->text : effective_fg(w), rowbg, (uint8_t)(sel ? FP_BOLD : 0)};
        fp_canvas_text(c, in.x, in.y + row, sel ? "\xe2\x96\xb8 " : "  ", st, 2);
        fp_canvas_text(c, in.x + 2, in.y + row, w->as.list.items[idx], st, in.w - 2);
    }
}

static void draw_button(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = &w->app->theme;
    bool lit = w->focused || w->hovered;
    if (lit && in.w > 0 && in.h > 0) {
        /* A soft fill behind the label reads as pressable without a border. */
        fp_rect fill = {in.x, in.y, in.w, in.h};
        fp_color warm = fp_color_lerp(t->accent, t->surface, w->focused ? 0.72 : 0.86);
        fp_canvas_gradient(c, fill, warm, fp_color_lerp(warm, t->surface, 0.6), 1);
    }
    fp_color fg = lit ? t->text : effective_fg(w);
    uint8_t at = lit ? FP_BOLD : 0;
    fp_style st = {fg, {0}, at};
    int tw = fp_text_width(w->as.button.label);
    int x = in.x + (in.w - tw) / 2;
    int y = in.y + (in.h > 0 ? in.h / 2 : 0);
    fp_canvas_text(c, x, y, w->as.button.label, st, in.w);
}

static void draw_spinner(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = &w->app->theme;
    w->app->want_frames = 1;
    int frame;
    const char *glyph;
    double tsec = w->app->clock_ms / 1000.0;
    if (w->as.spinner.style == 1) {
        static const char *line[] = {"|", "/", "-", "\\"};
        frame = (int)(tsec * 10) % 4;
        glyph = line[frame];
    } else if (w->as.spinner.style == 2) {
        frame = (int)(tsec * 8) % 4;
        glyph = k_bounce[frame];
    } else {
        frame = (int)(tsec * 12) % 10;
        glyph = k_braille[frame];
    }
    if (in.w > 0 && in.h > 0) {
        fp_style st = {t->accent, {0}, 0};
        fp_canvas_text(c, in.x, in.y, glyph, st, in.w);
    }
}

static void draw_checkbox(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = &w->app->theme;
    if (in.h < 1) return;
    const char *box = w->as.checkbox.checked ? "\xe2\x98\x91" : "\xe2\x98\x90";   /* ☑ / ☐ */
    fp_style bs = {w->as.checkbox.checked ? t->success : t->muted, {0}, 0};
    fp_canvas_text(c, in.x, in.y, box, bs, 1);
    fp_style ls = {w->focused ? t->accent : effective_fg(w), {0},
                   (uint8_t)(w->focused ? FP_BOLD : 0)};
    fp_canvas_text(c, in.x + 2, in.y, w->as.checkbox.label, ls, in.w - 2);
}

static void draw_label(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_style st = {effective_fg(w), {0}, w->attrs};
    if (!w->wrap) {
        draw_text_block(c, in, w->as.label.text, st, w->as.label.align);
        return;
    }
    int n = 0;
    char **lines = fp__wrap_text(w->as.label.text, in.w, &n);
    for (int i = 0; lines && i < n && i < in.h; i++) {
        int lw = fp_text_width(lines[i]);
        int x = in.x;
        if (w->as.label.align == FP_TEXT_CENTER) x = in.x + (in.w - lw) / 2;
        else if (w->as.label.align == FP_TEXT_RIGHT) x = in.x + in.w - lw;
        fp_canvas_text(c, x, in.y + i, lines[i], st, in.w);
    }
    fp__free_lines(lines, n);
}

void fp__widget_draw(fp_widget *w, fp_canvas *c) {
    if (!w->visible) return;
    double saved_alpha = fp_canvas_set_alpha(c, c->alpha * w->alpha);
    if (c->alpha <= 0.0001) {
        fp_canvas_set_alpha(c, saved_alpha);
        return;
    }
    fp_rect r = w->rect;
    fp_theme *th = &w->app->theme;
    if (w->shadow) fp_canvas_shadow(c, r, 1, 1, 0.42);
    if (w->bg_grad.set) {
        fp_color base = w->bg.set ? w->bg : fp_canvas_get_bg(c, r.x, r.y);
        fp_canvas_gradient(c, r, base, w->bg_grad, 1);
    } else if (w->bg.set) {
        fp_canvas_fill(c, r, w->bg);
    }
    if (w->border != FP_BORDER_NONE) {
        fp_color bc = w->border_color.set ? w->border_color : th->border;
        double glow = w->pad_glow > 0 && (w->focused || w->hovered)
                          ? 0.55 + 0.45 * (double)w->pad_glow : 0.0;
        if (glow > 0.0) {
            /* Emphasised widgets lift their border and tint the inside edge. */
            bc = fp_color_lerp(bc, th->accent, glow);
            fp_rect inner_ring = {r.x + 1, r.y + 1, r.w - 2, r.h - 2};
            if (inner_ring.w > 0 && inner_ring.h > 0)
                fp_canvas_dim(c, inner_ring, th->accent, 0.10 * glow);
        }
        if (w->border_grad.set) {
            fp_canvas_box_gradient(c, r, w->border, bc, w->border_grad, w->title);
        } else {
            fp_canvas_box(c, r, w->border, bc, w->title);
        }
    }

    fp_rect in = w->inner;
    switch (w->kind) {
    case FP_W_LABEL:    draw_label(w, c, in); break;
    case FP_W_BUTTON:   draw_button(w, c, in); break;
    case FP_W_INPUT:    draw_input(w, c, in); break;
    case FP_W_LIST:     draw_list(w, c, in); break;
    case FP_W_PROGRESS: draw_progress(w, c, in); break;
    case FP_W_SPINNER:  draw_spinner(w, c, in); break;
    case FP_W_CHECKBOX: draw_checkbox(w, c, in); break;
    case FP_W_SPARKLINE: draw_sparkline(w, c, in); break;
    case FP_W_GAUGE:    draw_gauge(w, c, in); break;
    case FP_W_CHART:    draw_chart(w, c, in); break;
    default: break;
    }
    if (w->on_draw) w->on_draw(w, c, in);

    /* Children are clipped to the content area, so they never paint over this
     * widget's own border. */
    fp_rect clip_r = in;
    fp_rect saved_clip = fp_canvas_set_clip(c, fp__rect_intersect(c->clip, clip_r));
    for (fp_widget *k = w->first; k; k = k->next) fp__widget_draw(k, c);
    fp_canvas_set_clip(c, saved_clip);

    if (w->scrollable && w->content_h > in.h && in.h > 0) {
        /* Scrollbar on the right edge: track plus proportional thumb. */
        int sx = r.x + r.w - 1;
        int thumb = in.h * in.h / w->content_h;
        if (thumb < 1) thumb = 1;
        int max_scroll = w->content_h - in.h;
        int ty = in.y + (int)((long long)w->scroll_y * (in.h - thumb) / max_scroll);
        fp_style track = {w->app->theme.border, {0}, 0};
        fp_style knob = {w->app->theme.muted, {0}, 0};
        for (int y = in.y; y < in.y + in.h; y++) fp_canvas_put(c, sx, y, 0x2502, track);
        for (int y = ty; y < ty + thumb && y < in.y + in.h; y++) fp_canvas_put(c, sx, y, 0x2588, knob);
    }
    fp_canvas_set_alpha(c, saved_alpha);
}

bool fp__widget_needs_frames(fp_widget *w) {
    return w->kind == FP_W_SPINNER && w->visible;
}

/* ---- hit testing & interaction ------------------------------------------- */

fp_widget *fp__widget_hit(fp_widget *w, int x, int y) {
    if (!w->visible || !fp__rect_contains(w->rect, x, y)) return NULL;
    if (w->scrollable && !fp__rect_contains(w->inner, x, y)) return w;
    /* Later children are drawn on top, so test them first. */
    fp_widget *last = NULL;
    for (fp_widget *k = w->first; k; k = k->next) last = k;
    for (fp_widget *k = last; k; k = k->prev) {
        fp_widget *hit = fp__widget_hit(k, x, y);
        if (hit) return hit;
    }
    return w;
}

static void list_move(fp_widget *w, int delta) {
    int n = w->as.list.count;
    if (n <= 0) return;
    int s = FP_CLAMP(w->as.list.selected + delta, 0, n - 1);
    if (s != w->as.list.selected) {
        w->as.list.selected = s;
        if (w->on_change) w->on_change(w);
    }
    fp__redraw_flag = 1;
}

static void input_insert(fp_widget *w, const char *s, size_t n) {
    size_t len = w->as.input.len, cur = w->as.input.cursor;
    input_reserve(w, len + n);
    memmove(w->as.input.text + cur + n, w->as.input.text + cur, len - cur);
    memcpy(w->as.input.text + cur, s, n);
    w->as.input.len = len + n;
    w->as.input.cursor = cur + n;
    w->as.input.text[w->as.input.len] = '\0';
}

static void input_delete(fp_widget *w, size_t from, size_t to) {
    size_t len = w->as.input.len;
    if (to > len) to = len;
    if (from >= to) return;
    memmove(w->as.input.text + from, w->as.input.text + to, len - to);
    w->as.input.len = len - (to - from);
    w->as.input.text[w->as.input.len] = '\0';
    w->as.input.cursor = from;
}

static size_t prev_boundary(const char *s, size_t i) {
    if (i == 0) return 0;
    i--;
    while (i > 0 && (((unsigned char)s[i]) & 0xC0) == 0x80) i--;
    return i;
}

static size_t next_boundary(const char *s, size_t len, size_t i) {
    if (i >= len) return len;
    i++;
    while (i < len && (((unsigned char)s[i]) & 0xC0) == 0x80) i++;
    return i;
}

static bool input_key(fp_widget *w, const fp_event *ev) {
    char *text = w->as.input.text;
    size_t len = w->as.input.len, cur = w->as.input.cursor;
    if (ev->key == FP_KEY_CHAR && !(ev->mods & (FP_MOD_CTRL | FP_MOD_ALT))) {
        char u[4];
        size_t n = fp_utf8_encode(ev->cp, u);
        size_t before = w->as.input.len;
        input_insert(w, u, n);
        if (w->as.input.len != before && w->on_change) w->on_change(w);
        return true;
    }
    switch (ev->key) {
    case FP_KEY_CHAR:
        if (ev->mods & FP_MOD_CTRL) {
            if (ev->cp == 'a') { w->as.input.cursor = 0; return true; }
            if (ev->cp == 'e') { w->as.input.cursor = len; return true; }
            if (ev->cp == 'u') {
                input_delete(w, 0, cur);
                if (w->on_change) w->on_change(w);
                return true;
            }
        }
        return false;
    case FP_KEY_BACKSPACE: {
        if (cur == 0) return true;
        size_t p = prev_boundary(text, cur);
        input_delete(w, p, cur);
        if (w->on_change) w->on_change(w);
        return true;
    }
    case FP_KEY_DELETE: {
        if (cur >= len) return true;
        size_t nx = next_boundary(text, len, cur);
        input_delete(w, cur, nx);
        if (w->on_change) w->on_change(w);
        return true;
    }
    case FP_KEY_LEFT:  w->as.input.cursor = prev_boundary(text, cur); return true;
    case FP_KEY_RIGHT: w->as.input.cursor = next_boundary(text, len, cur); return true;
    case FP_KEY_HOME:  w->as.input.cursor = 0; return true;
    case FP_KEY_END:   w->as.input.cursor = len; return true;
    case FP_KEY_ENTER:
        if (w->on_action) w->on_action(w);
        return true;
    default:
        return false;
    }
}

bool fp__widget_key(fp_widget *w, const fp_event *ev) {
    if (w->on_key && w->on_key(w, ev)) return true;
    switch (w->kind) {
    case FP_W_INPUT: {
        bool handled = input_key(w, ev);
        fp__redraw_flag = 1;
        return handled;
    }
    case FP_W_BUTTON:
        if (ev->key == FP_KEY_ENTER || (ev->key == FP_KEY_CHAR && ev->cp == ' ')) {
            if (w->on_action) w->on_action(w);
            return true;
        }
        return false;
    case FP_W_CHECKBOX:
        if (ev->key == FP_KEY_ENTER || (ev->key == FP_KEY_CHAR && ev->cp == ' ')) {
            w->as.checkbox.checked = !w->as.checkbox.checked;
            if (w->on_change) w->on_change(w);
            if (w->on_action) w->on_action(w);
            fp__redraw_flag = 1;
            return true;
        }
        return false;
    case FP_W_LIST: {
        int page = FP_MAX(1, w->inner.h - 1);
        switch (ev->key) {
        case FP_KEY_UP:   list_move(w, -1); return true;
        case FP_KEY_DOWN: list_move(w, 1); return true;
        case FP_KEY_PGUP: list_move(w, -page); return true;
        case FP_KEY_PGDN: list_move(w, page); return true;
        case FP_KEY_HOME: list_move(w, -w->as.list.count); return true;
        case FP_KEY_END:  list_move(w, w->as.list.count); return true;
        case FP_KEY_CHAR:
            if (ev->cp == 'k' && !ev->mods) { list_move(w, -1); return true; }
            if (ev->cp == 'j' && !ev->mods) { list_move(w, 1); return true; }
            return false;
        case FP_KEY_ENTER:
            if (w->on_action) w->on_action(w);
            return true;
        default: return false;
        }
    }
    default:
        return false;
    }
}

void fp__widget_click(fp_widget *w, const fp_event *ev) {
    switch (w->kind) {
    case FP_W_BUTTON:
        if (ev->button == FP_MOUSE_LEFT && ev->pressed) {
            if (w->on_action) w->on_action(w);
        }
        break;
    case FP_W_CHECKBOX:
        if (ev->button == FP_MOUSE_LEFT && ev->pressed) {
            w->as.checkbox.checked = !w->as.checkbox.checked;
            if (w->on_change) w->on_change(w);
            if (w->on_action) w->on_action(w);
        }
        break;
    case FP_W_LIST: {
        if (ev->button == FP_MOUSE_WHEEL_UP && ev->pressed) {
            w->as.list.scroll = FP_MAX(0, w->as.list.scroll - 1);
            w->as.list.selected = FP_MIN(w->as.list.selected, w->as.list.scroll + w->inner.h - 1);
            break;
        }
        if (ev->button == FP_MOUSE_WHEEL_DOWN && ev->pressed) {
            int maxscroll = FP_MAX(0, w->as.list.count - w->inner.h);
            w->as.list.scroll = FP_MIN(maxscroll, w->as.list.scroll + 1);
            break;
        }
        if (ev->button == FP_MOUSE_LEFT && ev->pressed) {
            int idx = w->as.list.scroll + (ev->my - w->inner.y);
            if (idx >= 0 && idx < w->as.list.count) {
                bool again = idx == w->as.list.selected;
                w->as.list.selected = idx;
                if (w->on_change && !again) w->on_change(w);
                if (again && w->on_action) w->on_action(w);
                fp__redraw_flag = 1;
            }
        }
        break;
    }
    case FP_W_INPUT:
        break;
    default:
        if (w->on_action && ev->button == FP_MOUSE_LEFT && ev->pressed) w->on_action(w);
        break;
    }
}
