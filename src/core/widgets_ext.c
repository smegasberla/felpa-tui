/* Built-in widgets that sit on the public callbacks: tabs, table, text area.
 * Their state lives in widget->user and is released in on_destroy. */
#include "internal.h"

/* =========================================================================
 * Tabs
 * ========================================================================= */

typedef struct {
    char **labels;
    int count;
    int sel;
    fp_widget **pages;      /* created on demand by fp_tabs_page */
    fp_widget *bar;
} tabs_state;

static int tab_x_of(const tabs_state *s, int index, int *width) {
    int x = 0;
    for (int i = 0; i < s->count; i++) {
        int lw = fp_text_width(s->labels[i]) + 2;   /* one space each side */
        if (i == index) { if (width) *width = lw; return x; }
        x += lw + 1;                               /* one-cell gap */
    }
    if (width) *width = 0;
    return x;
}

static int tab_at(const tabs_state *s, int x) {
    for (int i = 0; i < s->count; i++) {
        int w = 0;
        int start = tab_x_of(s, i, &w);
        if (x >= start && x < start + w) return i;
    }
    return -1;
}

static void tabs_apply(fp_widget *tabs) {
    tabs_state *s = (tabs_state *)tabs->user;
    for (int i = 0; i < s->count; i++)
        if (s->pages[i]) s->pages[i]->visible = (i == s->sel);
    fp__redraw_flag = 1;
}

static void bar_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    fp_widget *tabs = self->parent;
    tabs_state *s = (tabs_state *)tabs->user;
    fp_theme *t = &self->app->theme;
    for (int i = 0; i < s->count; i++) {
        bool on = i == s->sel;
        int w = 0;
        int x = tab_x_of(s, i, &w);
        fp_color bg = on ? t->accent : (fp_color){0};
        fp_style st = {on ? t->bg : t->muted, bg, (uint8_t)(on ? FP_BOLD : 0)};
        if (on) fp_canvas_fill(c, (fp_rect){in.x + x, in.y, w, 1}, bg);
        char label[256];
        snprintf(label, sizeof label, " %s ", s->labels[i]);
        fp_canvas_text(c, in.x + x, in.y, label, st, w);
    }
}

static bool bar_mouse(fp_widget *self, const fp_event *ev) {
    fp_widget *tabs = self->parent;
    tabs_state *s = (tabs_state *)tabs->user;
    if (ev->button == FP_MOUSE_LEFT && ev->pressed) {
        int idx = tab_at(s, ev->mx - self->inner.x);
        if (idx >= 0) fp_tabs_select(tabs, idx);
        return true;
    }
    return false;
}

static bool tabs_key(fp_widget *self, const fp_event *ev) {
    tabs_state *s = (tabs_state *)self->user;
    if (s->count == 0) return false;
    if (ev->key == FP_KEY_LEFT) { fp_tabs_select(self, s->sel - 1); return true; }
    if (ev->key == FP_KEY_RIGHT) { fp_tabs_select(self, s->sel + 1); return true; }
    return false;
}

static void tabs_destroy(fp_widget *self) {
    tabs_state *s = (tabs_state *)self->user;
    if (!s) return;
    for (int i = 0; i < s->count; i++) free(s->labels[i]);
    free(s->labels);
    free(s->pages);
    free(s);
    self->user = NULL;
}

fp_widget *fp_tabs_new(fp_widget *parent, const char **labels, int count) {
    if (count < 0) count = 0;
    fp_widget *tabs = fp_box_new(parent);
    if (!tabs) return NULL;
    tabs->dir = FP_COL;
    tabs->focusable = 1;
    tabs_state *s = (tabs_state *)calloc(1, sizeof *s);
    if (!s) return tabs;
    s->count = count;
    s->labels = (char **)calloc((size_t)(count ? count : 1), sizeof(char *));
    s->pages = (fp_widget **)calloc((size_t)(count ? count : 1), sizeof(fp_widget *));
    for (int i = 0; i < count; i++) s->labels[i] = fp__strdup(labels[i] ? labels[i] : "");
    tabs->user = s;
    tabs->on_key = tabs_key;
    tabs->on_destroy = tabs_destroy;

    fp_widget *bar = fp_custom_new(tabs, bar_draw, NULL);
    bar->height = 1;
    bar->on_mouse = bar_mouse;
    s->bar = bar;
    return tabs;
}

fp_widget *fp_tabs_page(fp_widget *tabs, int index) {
    tabs_state *s = (tabs_state *)tabs->user;
    if (!s || index < 0 || index >= s->count) return NULL;
    if (!s->pages[index]) {
        fp_widget *page = fp_box_new(tabs);
        page->grow = 1;
        page->visible = (index == s->sel);
        s->pages[index] = page;
    }
    return s->pages[index];
}

void fp_tabs_select(fp_widget *tabs, int index) {
    tabs_state *s = (tabs_state *)tabs->user;
    if (!s || s->count == 0) return;
    if (index < 0) index = 0;
    if (index >= s->count) index = s->count - 1;
    s->sel = index;
    tabs_apply(tabs);
    if (tabs->on_change) tabs->on_change(tabs);
}

int fp_tabs_selected(const fp_widget *tabs) {
    const tabs_state *s = (const tabs_state *)tabs->user;
    return s ? s->sel : 0;
}

/* =========================================================================
 * Table
 * ========================================================================= */

typedef struct {
    char **headers;
    int ncols;
    char ***rows;      /* rows[r][c] */
    int nrows, caprows;
    int sel;
    int scroll;
} table_state;

static void table_destroy(fp_widget *self) {
    table_state *s = (table_state *)self->user;
    if (!s) return;
    for (int i = 0; i < s->ncols; i++) free(s->headers[i]);
    free(s->headers);
    for (int r = 0; r < s->nrows; r++) {
        for (int c = 0; c < s->ncols; c++) free(s->rows[r][c]);
        free(s->rows[r]);
    }
    free(s->rows);
    free(s);
    self->user = NULL;
}

static void table_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    table_state *s = (table_state *)self->user;
    fp_theme *t = &self->app->theme;
    if (!s || in.h <= 0 || in.w <= 0) return;

    /* column widths from content, with the last column taking the rest */
    int widths[32];
    int ncols = s->ncols > 32 ? 32 : s->ncols;
    for (int col = 0; col < ncols; col++) {
        int mw = fp_text_width(s->headers[col]);
        for (int r = 0; r < s->nrows; r++) {
            int lw = fp_text_width(s->rows[r][col]);
            if (lw > mw) mw = lw;
        }
        widths[col] = mw;
    }
    int used = 0;
    for (int col = 0; col < ncols; col++) used += widths[col] + (col ? 2 : 0);
    if (used > in.w && ncols > 0) {
        int over = used - in.w;
        int lc = ncols - 1;
        widths[lc] = widths[lc] - over > 1 ? widths[lc] - over : 1;
    }

    /* keep the selection visible: header and rule take two rows */
    int body_h = in.h - 2;
    if (body_h < 1) body_h = 1;
    if (s->sel < s->scroll) s->scroll = s->sel;
    if (s->sel >= s->scroll + body_h) s->scroll = s->sel - body_h + 1;
    if (s->scroll < 0) s->scroll = 0;

    fp_style hs = {t->muted, {0}, FP_BOLD};
    int x = in.x;
    for (int col = 0; col < ncols; col++) {
        if (col) x += 2;
        fp_canvas_text(c, x, in.y, s->headers[col], hs, widths[col]);
        x += widths[col];
    }
    if (in.h > 1) {
        for (int i = 0; i < in.w; i++) {
            fp_canvas_put(c, in.x + i, in.y + 1, 0x2500, (fp_style){t->border, {0}, 0});
        }
    }
    for (int row = 0; row < body_h; row++) {
        int idx = s->scroll + row;
        if (idx >= s->nrows) break;
        int y = in.y + 2 + row;
        bool sel = idx == s->sel;
        fp_color bg = sel ? (self->focused ? fp_color_lerp(t->surface, t->accent, 0.55) : t->surface) : (fp_color){0};
        if (sel) fp_canvas_fill(c, (fp_rect){in.x, y, in.w, 1}, bg);
        fp_style st = {sel ? t->text : self->app->theme.text, bg, (uint8_t)(sel ? FP_BOLD : 0)};
        x = in.x;
        for (int col = 0; col < ncols; col++) {
            if (col) x += 2;
            fp_canvas_text(c, x, y, s->rows[idx][col], st, widths[col]);
            x += widths[col];
        }
    }
}

static void table_measure(fp_widget *self, int *w, int *h) {
    table_state *s = (table_state *)self->user;
    if (!s) return;
    int total = 0;
    for (int col = 0; col < s->ncols; col++) {
        int mw = fp_text_width(s->headers[col]);
        for (int r = 0; r < s->nrows; r++) {
            int lw = fp_text_width(s->rows[r][col]);
            if (lw > mw) mw = lw;
        }
        total += mw + (col ? 2 : 0);
    }
    *w = total;
    *h = s->nrows + 2 > 3 ? s->nrows + 2 : 3;   /* header and rule, at least one body row */
}

static void table_move(fp_widget *self, int to) {
    table_state *s = (table_state *)self->user;
    if (s->nrows == 0) return;
    if (to < 0) to = 0;
    if (to >= s->nrows) to = s->nrows - 1;
    if (to == s->sel) return;
    s->sel = to;
    if (self->on_change) self->on_change(self);
    fp__redraw_flag = 1;
}

static bool table_key(fp_widget *self, const fp_event *ev) {
    table_state *s = (table_state *)self->user;
    int page = FP_MAX(1, self->inner.h - 3);
    switch (ev->key) {
    case FP_KEY_UP:   table_move(self, s->sel - 1); return true;
    case FP_KEY_DOWN: table_move(self, s->sel + 1); return true;
    case FP_KEY_PGUP: table_move(self, s->sel - page); return true;
    case FP_KEY_PGDN: table_move(self, s->sel + page); return true;
    case FP_KEY_HOME: table_move(self, 0); return true;
    case FP_KEY_END:  table_move(self, s->nrows - 1); return true;
    case FP_KEY_ENTER:
        if (self->on_action && s->nrows > 0) self->on_action(self);
        return true;
    default: return false;
    }
}

static bool table_mouse(fp_widget *self, const fp_event *ev) {
    table_state *s = (table_state *)self->user;
    if (ev->button == FP_MOUSE_WHEEL_UP && ev->pressed) { s->scroll -= 1; if (s->scroll < 0) s->scroll = 0; fp__redraw_flag = 1; return true; }
    if (ev->button == FP_MOUSE_WHEEL_DOWN && ev->pressed) { s->scroll += 1; fp__redraw_flag = 1; return true; }
    if (ev->button == FP_MOUSE_LEFT && ev->pressed && !ev->motion) {
        int row = s->scroll + (ev->my - self->inner.y - 2);
        if (ev->my - self->inner.y >= 2 && row >= 0 && row < s->nrows) {
            bool again = row == s->sel;
            table_move(self, row);
            if (again && self->on_action) self->on_action(self);
            return true;
        }
    }
    return false;
}

fp_widget *fp_table_new(fp_widget *parent, const char **headers, int ncols) {
    fp_widget *t = fp_custom_new(parent, table_draw, table_measure);
    if (!t) return NULL;
    t->focusable = 1;
    table_state *s = (table_state *)calloc(1, sizeof *s);
    if (!s) return t;
    if (ncols < 1) ncols = 1;
    if (ncols > 32) ncols = 32;
    s->ncols = ncols;
    s->headers = (char **)calloc((size_t)ncols, sizeof(char *));
    for (int i = 0; i < ncols; i++) s->headers[i] = fp__strdup(headers && headers[i] ? headers[i] : "");
    t->user = s;
    t->on_key = table_key;
    t->on_mouse = table_mouse;
    t->on_destroy = table_destroy;
    return t;
}

void fp_table_add_row(fp_widget *t, const char **cells) {
    table_state *s = (table_state *)t->user;
    if (!s) return;
    if (s->nrows == s->caprows) {
        int nc = s->caprows ? s->caprows * 2 : 8;
        char ***nr = (char ***)realloc(s->rows, sizeof(char **) * (size_t)nc);
        if (!nr) return;
        s->rows = nr;
        s->caprows = nc;
    }
    char **row = (char **)calloc((size_t)s->ncols, sizeof(char *));
    if (!row) return;
    for (int c = 0; c < s->ncols; c++) row[c] = fp__strdup(cells && cells[c] ? cells[c] : "");
    s->rows[s->nrows++] = row;
    fp__redraw_flag = 1;
}

void fp_table_clear(fp_widget *t) {
    table_state *s = (table_state *)t->user;
    if (!s) return;
    for (int r = 0; r < s->nrows; r++) {
        for (int c = 0; c < s->ncols; c++) free(s->rows[r][c]);
        free(s->rows[r]);
    }
    s->nrows = 0;
    s->sel = 0;
    s->scroll = 0;
    fp__redraw_flag = 1;
}

int fp_table_rows(const fp_widget *t) {
    const table_state *s = (const table_state *)t->user;
    return s ? s->nrows : 0;
}

int fp_table_selected(const fp_widget *t) {
    const table_state *s = (const table_state *)t->user;
    return s ? s->sel : 0;
}

void fp_table_select(fp_widget *t, int row) {
    table_move(t, row);
}

/* =========================================================================
 * Text area
 * ========================================================================= */

typedef struct {
    char *buf;
    size_t len, cap, cursor;
    int scroll;            /* first visible visual row */
    bool submit;           /* Enter submits; Shift+Enter inserts a newline */
    char *placeholder;
} ta_state;

typedef struct { size_t start, end; } vline;

static void ta_reserve(ta_state *s, size_t extra) {
    if (s->len + extra + 1 <= s->cap) return;
    size_t nc = s->cap ? s->cap : 64;
    while (nc < s->len + extra + 1) nc *= 2;
    char *nb = (char *)realloc(s->buf, nc);
    if (!nb) abort();
    s->buf = nb;
    s->cap = nc;
}

static void ta_changed(fp_widget *self) {
    fp__redraw_flag = 1;
    if (self->on_change) self->on_change(self);
}

static void ta_insert(fp_widget *self, ta_state *s, const char *data, size_t n) {
    ta_reserve(s, n);
    memmove(s->buf + s->cursor + n, s->buf + s->cursor, s->len - s->cursor);
    memcpy(s->buf + s->cursor, data, n);
    s->len += n;
    s->cursor += n;
    s->buf[s->len] = '\0';
    ta_changed(self);
}

static size_t ta_prev(const ta_state *s, size_t i) {
    if (i == 0) return 0;
    i--;
    while (i > 0 && (((unsigned char)s->buf[i]) & 0xC0) == 0x80) i--;
    return i;
}

static size_t ta_next(const ta_state *s, size_t i) {
    if (i >= s->len) return s->len;
    i++;
    while (i < s->len && (((unsigned char)s->buf[i]) & 0xC0) == 0x80) i++;
    return i;
}

/* Visual rows: logical lines soft-wrapped to width. Caller frees. */
static vline *ta_lines(const ta_state *s, int width, int *count) {
    int cap = 16, n = 0;
    vline *v = (vline *)malloc(sizeof(vline) * (size_t)cap);
    if (!v) { *count = 0; return NULL; }
    if (width < 1) width = 1;
    size_t i = 0;
    for (;;) {
        size_t eol = i;
        while (eol < s->len && s->buf[eol] != '\n') eol++;
        size_t pos = i;
        do {
            size_t fit = pos < eol ? fp__fit_bytes(s->buf + pos, eol - pos, width) : 0;
            if (n == cap) {
                cap *= 2;
                vline *nv = (vline *)realloc(v, sizeof(vline) * (size_t)cap);
                if (!nv) { free(v); *count = 0; return NULL; }
                v = nv;
            }
            v[n].start = pos;
            v[n].end = pos + fit;
            n++;
            pos += fit;
        } while (pos < eol);
        if (eol >= s->len) break;
        i = eol + 1;
    }
    *count = n;
    return v;
}

static int ta_row_of(const vline *v, int n, size_t cursor) {
    for (int k = 0; k < n; k++) {
        if (cursor <= v[k].end) return k;
    }
    return n - 1;
}

static size_t ta_at_col(const ta_state *s, vline ln, int col) {
    size_t i = ln.start;
    int w = 0;
    while (i < ln.end) {
        uint32_t cp;
        size_t k = fp_utf8_decode(s->buf + i, ln.end - i, &cp);
        int cw = fp_cp_width(cp);
        if (w + cw > col) break;
        w += cw;
        i += k;
    }
    return i;
}

static void ta_move_row(fp_widget *self, ta_state *s, int delta) {
    int n = 0;
    vline *v = ta_lines(s, self->inner.w, &n);
    if (!v) return;
    int row = ta_row_of(v, n, s->cursor);
    int target = row + delta;
    if (target >= 0 && target < n) {
        char *pre = fp__strndup(s->buf + v[row].start, s->cursor - v[row].start);
        int col = pre ? fp_text_width(pre) : 0;
        free(pre);
        s->cursor = ta_at_col(s, v[target], col);
    }
    free(v);
    fp__redraw_flag = 1;
}

static void ta_home_end(fp_widget *self, ta_state *s, bool end) {
    int n = 0;
    vline *v = ta_lines(s, self->inner.w, &n);
    if (!v) return;
    int row = ta_row_of(v, n, s->cursor);
    s->cursor = end ? v[row].end : v[row].start;
    free(v);
    fp__redraw_flag = 1;
}

static bool ta_key(fp_widget *self, const fp_event *ev) {
    ta_state *s = (ta_state *)self->user;
    if (!s) return false;
    if (ev->key == FP_KEY_CHAR && (ev->mods & FP_MOD_CTRL)) {
        if (ev->cp == 'a') { ta_home_end(self, s, false); return true; }
        if (ev->cp == 'e') { ta_home_end(self, s, true); return true; }
        if (ev->cp == 'u') { s->cursor = 0; s->len = 0; if (s->buf) s->buf[0] = '\0'; ta_changed(self); return true; }
        return false;
    }
    if (ev->key == FP_KEY_CHAR && !(ev->mods & FP_MOD_ALT)) {
        char u[4];
        size_t n = fp_utf8_encode(ev->cp, u);
        ta_insert(self, s, u, n);
        return true;
    }
    switch (ev->key) {
    case FP_KEY_ENTER:
        if (s->submit && !(ev->mods & FP_MOD_SHIFT)) {
            if (self->on_action) self->on_action(self);
            return true;
        }
        ta_insert(self, s, "\n", 1);
        return true;
    case FP_KEY_BACKSPACE:
        if (s->cursor > 0) {
            size_t p = ta_prev(s, s->cursor);
            memmove(s->buf + p, s->buf + s->cursor, s->len - s->cursor);
            s->len -= s->cursor - p;
            s->cursor = p;
            s->buf[s->len] = '\0';
            ta_changed(self);
        }
        return true;
    case FP_KEY_DELETE:
        if (s->cursor < s->len) {
            size_t nx = ta_next(s, s->cursor);
            memmove(s->buf + s->cursor, s->buf + nx, s->len - nx);
            s->len -= nx - s->cursor;
            s->buf[s->len] = '\0';
            ta_changed(self);
        }
        return true;
    case FP_KEY_LEFT:  s->cursor = ta_prev(s, s->cursor); fp__redraw_flag = 1; return true;
    case FP_KEY_RIGHT: s->cursor = ta_next(s, s->cursor); fp__redraw_flag = 1; return true;
    case FP_KEY_UP:    ta_move_row(self, s, -1); return true;
    case FP_KEY_DOWN:  ta_move_row(self, s, 1); return true;
    case FP_KEY_PGUP:  ta_move_row(self, s, -5); return true;
    case FP_KEY_PGDN:  ta_move_row(self, s, 5); return true;
    case FP_KEY_HOME:  ta_home_end(self, s, false); return true;
    case FP_KEY_END:   ta_home_end(self, s, true); return true;
    default: return false;
    }
}

static void ta_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    ta_state *s = (ta_state *)self->user;
    fp_theme *t = &self->app->theme;
    if (!s || in.w <= 0 || in.h <= 0) return;
    if (s->len == 0 && s->placeholder) {
        fp_canvas_text(c, in.x, in.y, s->placeholder, (fp_style){t->muted, {0}, FP_ITALIC}, in.w);
        if (self->focused) fp_canvas_put(c, in.x, in.y, ' ', (fp_style){t->bg, self->app->theme.accent, 0});
        return;
    }
    int n = 0;
    vline *v = ta_lines(s, in.w, &n);
    if (!v) return;
    int row = ta_row_of(v, n, s->cursor);
    if (row < s->scroll) s->scroll = row;
    if (row >= s->scroll + in.h) s->scroll = row - in.h + 1;
    if (s->scroll < 0) s->scroll = 0;
    fp_style st = {self->fg.set ? self->fg : t->text, {0}, 0};
    for (int k = 0; k < in.h && s->scroll + k < n; k++) {
        vline ln = v[s->scroll + k];
        char *txt = fp__strndup(s->buf + ln.start, ln.end - ln.start);
        if (txt) {
            fp_canvas_text(c, in.x, in.y + k, txt, st, in.w);
            free(txt);
        }
        if (self->focused && s->scroll + k == row) {
            int col = 0;
            if (s->cursor > ln.start) {
                char *pre = fp__strndup(s->buf + ln.start, s->cursor - ln.start);
                col = pre ? fp_text_width(pre) : 0;
                free(pre);
            }
            if (col < in.w) {
                uint32_t under = ' ';
                if (s->cursor < ln.end) fp_utf8_decode(s->buf + s->cursor, ln.end - s->cursor, &under);
                if (under < 0x20) under = ' ';
                fp_canvas_put(c, in.x + col, in.y + k, under, (fp_style){t->bg, t->accent, 0});
            }
        }
    }
    free(v);
}

/* Natural size: a few rows so the placeholder and the first lines are visible. */
static void ta_measure(fp_widget *self, int *w, int *h) {
    ta_state *s = (ta_state *)self->user;
    int lines = 1;
    if (s) for (size_t i = 0; i < s->len; i++) if (s->buf[i] == '\n') lines++;
    *w = 24;
    *h = lines < 3 ? 3 : (lines > 8 ? 8 : lines);
}

static void ta_destroy(fp_widget *self) {
    ta_state *s = (ta_state *)self->user;
    if (!s) return;
    free(s->buf);
    free(s->placeholder);
    free(s);
    self->user = NULL;
}

fp_widget *fp_textarea_new(fp_widget *parent, const char *placeholder) {
    fp_widget *w = fp_custom_new(parent, ta_draw, ta_measure);
    if (!w) return NULL;
    w->focusable = 1;
    ta_state *s = (ta_state *)calloc(1, sizeof *s);
    if (!s) return w;
    s->placeholder = placeholder ? fp__strdup(placeholder) : NULL;
    w->user = s;
    w->on_key = ta_key;
    w->on_destroy = ta_destroy;
    return w;
}

const char *fp_textarea_get(const fp_widget *w) {
    const ta_state *s = (const ta_state *)w->user;
    return (s && s->buf) ? s->buf : "";
}

void fp_textarea_set(fp_widget *w, const char *text) {
    ta_state *s = (ta_state *)w->user;
    if (!s) return;
    size_t n = text ? strlen(text) : 0;
    s->len = 0;
    s->cursor = 0;
    ta_reserve(s, n);
    if (n) memcpy(s->buf, text, n);
    s->len = n;
    s->cursor = n;
    if (s->buf) s->buf[s->len] = '\0';
    ta_changed(w);
}

void fp_textarea_set_submit(fp_widget *w, bool on) {
    ta_state *s = (ta_state *)w->user;
    if (s) s->submit = on;
}
