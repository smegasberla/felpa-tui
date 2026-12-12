/* Cell buffers, the canvas drawing API, and the ANSI diff renderer. */
#include "internal.h"
#include <stdio.h>
#include <stdarg.h>

/* Color depth: 0 = 16 colors, 1 = 256, 2 = truecolor. Set by the app. */
int fp__color_depth = 2;

/* ---- buffers ------------------------------------------------------------- */

fp_buffer *fp__buffer_new(int w, int h) {
    fp_buffer *b = (fp_buffer *)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->w = w > 0 ? w : 0;
    b->h = h > 0 ? h : 0;
    b->cells = (fp_cell *)calloc((size_t)b->w * (size_t)b->h + 1, sizeof(fp_cell));
    if (!b->cells) { free(b); return NULL; }
    fp__buffer_clear(b, FP_NOCOLOR);
    return b;
}

void fp__buffer_free(fp_buffer *b) {
    if (!b) return;
    free(b->cells);
    free(b);
}

void fp__buffer_resize(fp_buffer *b, int w, int h) {
    if (w == b->w && h == b->h) return;
    free(b->cells);
    b->w = w > 0 ? w : 0;
    b->h = h > 0 ? h : 0;
    b->cells = (fp_cell *)calloc((size_t)b->w * (size_t)b->h + 1, sizeof(fp_cell));
    if (!b->cells) { b->w = b->h = 0; abort(); }
    fp__buffer_clear(b, FP_NOCOLOR);
}

void fp__buffer_clear(fp_buffer *b, fp_color bg) {
    for (int i = 0; i < b->w * b->h; i++) {
        fp_cell *c = &b->cells[i];
        c->cp = ' ';
        c->mark = 0;
        c->width = 1;
        c->attrs = 0;
        c->fg = (fp_color){0, 0, 0, 0};
        c->bg = bg;
    }
}

void fp__buffer_copy(fp_buffer *dst, const fp_buffer *src) {
    fp__buffer_resize(dst, src->w, src->h);
    memcpy(dst->cells, src->cells, sizeof(fp_cell) * (size_t)src->w * (size_t)src->h);
}

/* Writes one cell, keeping wide-character pairs consistent. */
void fp__buffer_put(fp_buffer *b, int x, int y, uint32_t cp, uint8_t width, fp_style st) {
    if (x < 0 || y < 0 || x >= b->w || y >= b->h) return;
    fp_cell *c = &b->cells[y * b->w + x];
    /* Overwriting the right half of a wide char: blank its left half. */
    if (c->width == 0 && x > 0) {
        fp_cell *l = c - 1;
        l->cp = ' ';
        l->width = 1;
    }
    /* Overwriting the left half of a wide char: blank its right half. */
    if (c->width == 2 && x + 1 < b->w) {
        fp_cell *r = c + 1;
        r->cp = ' ';
        r->width = 1;
    }
    if (width == 2 && x + 1 >= b->w) {       /* no room for a wide char */
        cp = ' ';
        width = 1;
    }
    c->cp = cp;
    c->mark = 0;
    c->width = width;
    c->attrs = st.attrs;
    if (st.fg.set) c->fg = st.fg;
    if (st.bg.set) c->bg = st.bg;
    if (width == 2) {
        fp_cell *r = c + 1;
        r->cp = 0;
        r->width = 0;
        r->attrs = st.attrs;
        if (st.bg.set) r->bg = st.bg;
        if (st.fg.set) r->fg = st.fg;
    }
}

/* ---- diff renderer ------------------------------------------------------- */

typedef struct {
    char **buf;
    size_t *cap;
    size_t len;
} sink;

static void sink_reserve(sink *s, size_t extra) {
    if (s->len + extra + 1 <= *s->cap) return;
    size_t nc = *s->cap ? *s->cap : 4096;
    while (nc < s->len + extra + 1) nc *= 2;
    char *n = (char *)realloc(*s->buf, nc);
    if (!n) abort();
    *s->buf = n;
    *s->cap = nc;
}

static void sink_put(sink *s, const char *p, size_t n) {
    sink_reserve(s, n);
    memcpy(*s->buf + s->len, p, n);
    s->len += n;
}

static void sink_str(sink *s, const char *p) {
    sink_put(s, p, strlen(p));
}

static void sink_fmt(sink *s, const char *fmt, ...) {
    char tmp[128];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0) sink_put(s, tmp, (size_t)(n < (int)sizeof tmp ? n : (int)sizeof tmp - 1));
}

/* Nearest xterm 256-color index for an RGB triple. */
static int rgb_to_256(uint8_t r, uint8_t g, uint8_t b) {
    int r6 = (r * 5 + 127) / 255, g6 = (g * 5 + 127) / 255, b6 = (b * 5 + 127) / 255;
    return 16 + 36 * r6 + 6 * g6 + b6;
}

/* The standard 16 ANSI colors (xterm defaults), used for 16-color terminals. */
static const uint8_t k_ansi16[16][3] = {
    {0, 0, 0},       {205, 0, 0},     {0, 205, 0},     {205, 205, 0},
    {0, 0, 238},     {205, 0, 205},   {0, 205, 205},   {229, 229, 229},
    {127, 127, 127}, {255, 0, 0},     {0, 255, 0},     {255, 255, 0},
    {92, 92, 255},   {255, 0, 255},   {0, 255, 255},   {255, 255, 255}};

static int rgb_to_16(uint8_t r, uint8_t g, uint8_t b) {
    int best = 0;
    long bestd = -1;
    for (int i = 0; i < 16; i++) {
        long dr = r - k_ansi16[i][0], dg = g - k_ansi16[i][1], db = b - k_ansi16[i][2];
        long d = dr * dr + dg * dg + db * db;
        if (bestd < 0 || d < bestd) { bestd = d; best = i; }
    }
    return best;
}

static void emit_color(sink *s, fp_color c, int truecolor, int is_bg) {
    if (!c.set) { sink_str(s, is_bg ? "49" : "39"); return; }
    int depth = fp__color_depth < (truecolor ? 2 : 1) ? fp__color_depth : (truecolor ? 2 : 1);
    if (depth >= 2) {
        sink_fmt(s, is_bg ? "48;2;%d;%d;%d" : "38;2;%d;%d;%d", c.r, c.g, c.b);
    } else if (depth == 1) {
        sink_fmt(s, is_bg ? "48;5;%d" : "38;5;%d", rgb_to_256(c.r, c.g, c.b));
    } else {
        int idx = rgb_to_16(c.r, c.g, c.b);
        int code = idx < 8 ? (is_bg ? 40 : 30) + idx : (is_bg ? 100 : 90) + (idx - 8);
        sink_fmt(s, "%d", code);
    }
}

static int style_eq(const fp_cell *a, const fp_cell *b) {
    return a->attrs == b->attrs
        && a->fg.set == b->fg.set && a->fg.r == b->fg.r && a->fg.g == b->fg.g && a->fg.b == b->fg.b
        && a->bg.set == b->bg.set && a->bg.r == b->bg.r && a->bg.g == b->bg.g && a->bg.b == b->bg.b;
}

static void emit_sgr(sink *s, const fp_cell *c, int truecolor) {
    sink_str(s, "\x1b[0");
    if (c->attrs & FP_BOLD)      sink_str(s, ";1");
    if (c->attrs & FP_DIM)       sink_str(s, ";2");
    if (c->attrs & FP_ITALIC)    sink_str(s, ";3");
    if (c->attrs & FP_UNDERLINE) sink_str(s, ";4");
    if (c->attrs & FP_REVERSE)   sink_str(s, ";7");
    if (c->attrs & FP_STRIKE)    sink_str(s, ";9");
    sink_str(s, ";");
    emit_color(s, c->fg, truecolor, 0);
    sink_str(s, ";");
    emit_color(s, c->bg, truecolor, 1);
    sink_str(s, "m");
}

size_t fp__render_diff(const fp_buffer *prev, const fp_buffer *cur, int truecolor,
                       int force_full, char **out, size_t *cap) {
    sink s = {out, cap, 0};
    int same_size = prev && prev->w == cur->w && prev->h == cur->h && !force_full;
    int cx = -1, cy = -1;
    const fp_cell *last = NULL;
    fp_cell lastc;
    memset(&lastc, 0, sizeof lastc);
    int dirty = 0;

    for (int y = 0; y < cur->h; y++) {
        for (int x = 0; x < cur->w; x++) {
            const fp_cell *c = &cur->cells[y * cur->w + x];
            if (c->width == 0) continue;     /* right half: emitted with its left half */
            if (same_size) {
                const fp_cell *p = &prev->cells[y * prev->w + x];
                if (p->cp == c->cp && p->mark == c->mark && p->width == c->width && style_eq(p, c)) continue;
            }
            if (!dirty) { sink_str(&s, "\x1b[0m"); dirty = 1; }
            if (cx != x || cy != y) {
                sink_fmt(&s, "\x1b[%d;%dH", y + 1, x + 1);
                cx = x;
                cy = y;
            }
            if (!last || !style_eq(last, c)) {
                emit_sgr(&s, c, truecolor);
                lastc = *c;
                last = &lastc;
            }
            char u[4];
            size_t n = fp_utf8_encode(c->cp == 0 ? ' ' : c->cp, u);
            sink_put(&s, u, n);
            if (c->mark) {
                n = fp_utf8_encode(c->mark, u);
                sink_put(&s, u, n);
            }
            cx += c->width;
        }
    }
    if (dirty) sink_str(&s, "\x1b[0m");
    if (s.len == 0) { sink_reserve(&s, 1); }
    (*out)[s.len] = '\0';
    return s.len;
}

/* ---- canvas -------------------------------------------------------------- */

static fp_color blend_color(fp_color under, fp_color over, double a) {
    if (!over.set) return under;
    return fp_color_lerp(under.set ? under : over, over, a);
}

void fp_canvas_put(fp_canvas *c, int x, int y, uint32_t cp, fp_style st) {
    if (x < c->clip.x || y < c->clip.y || x >= c->clip.x + c->clip.w || y >= c->clip.y + c->clip.h)
        return;
    int width = fp_cp_width(cp);
    if (width == 0) {
        /* Combining mark: attach to the base character on the left. */
        int bx = x - 1;
        if (bx >= 0 && c->buf->cells[y * c->buf->w + bx].width == 0) bx--;   /* wide char's right half */
        if (bx >= 0 && bx < c->buf->w && y >= 0 && y < c->buf->h && cp != 0xFE0F && cp != 0xFE0E)
            c->buf->cells[y * c->buf->w + bx].mark = cp;
        return;
    }
    if (c->alpha >= 1.0) {
        fp__buffer_put(c->buf, x, y, cp, (uint8_t)width, st);
        return;
    }
    /* Translucent draw: blend against what is already on screen. */
    if (x < 0 || y < 0 || x >= c->buf->w || y >= c->buf->h) return;
    fp_cell old = c->buf->cells[y * c->buf->w + x];
    fp_style mixed = st;
    double a = c->alpha;
    mixed.bg = st.bg.set ? blend_color(old.bg, st.bg, a) : (fp_color){0, 0, 0, 0};
    if (st.fg.set) mixed.fg = blend_color(old.bg, st.fg, a);
    fp__buffer_put(c->buf, x, y, cp, (uint8_t)width, mixed);
}

void fp_canvas_fill(fp_canvas *c, fp_rect r, fp_color bg) {
    fp_rect v = fp__rect_intersect(r, c->clip);
    fp_style st = {{0}, bg, 0};
    for (int y = v.y; y < v.y + v.h; y++)
        for (int x = v.x; x < v.x + v.w; x++)
            fp_canvas_put(c, x, y, ' ', st);
}

int fp_canvas_text(fp_canvas *c, int x, int y, const char *s, fp_style st, int maxw) {
    int drawn = 0;
    size_t n = strlen(s), i = 0;
    while (i < n) {
        uint32_t cp;
        i += fp_utf8_decode(s + i, n - i, &cp);
        int w = fp_cp_width(cp);
        if (w == 0) continue;
        if (maxw > 0 && drawn + w > maxw) break;
        fp_canvas_put(c, x + drawn, y, cp, st);
        drawn += w;
    }
    return drawn;
}

void fp_canvas_box(fp_canvas *c, fp_rect r, fp_border border, fp_color color, const char *title) {
    if (border == FP_BORDER_NONE || r.w < 2 || r.h < 2) return;
    uint32_t tl, tr, bl, br, hz, vt;
    switch (border) {
    case FP_BORDER_ROUNDED: tl = 0x256D; tr = 0x256E; bl = 0x2570; br = 0x256F; hz = 0x2500; vt = 0x2502; break;
    case FP_BORDER_DOUBLE:  tl = 0x2554; tr = 0x2557; bl = 0x255A; br = 0x255D; hz = 0x2550; vt = 0x2551; break;
    case FP_BORDER_HEAVY:   tl = 0x250F; tr = 0x2513; bl = 0x2517; br = 0x251B; hz = 0x2501; vt = 0x2503; break;
    default:                tl = 0x250C; tr = 0x2510; bl = 0x2514; br = 0x2518; hz = 0x2500; vt = 0x2502; break;
    }
    fp_style st = {color, {0}, 0};
    for (int x = r.x + 1; x < r.x + r.w - 1; x++) {
        fp_canvas_put(c, x, r.y, hz, st);
        fp_canvas_put(c, x, r.y + r.h - 1, hz, st);
    }
    for (int y = r.y + 1; y < r.y + r.h - 1; y++) {
        fp_canvas_put(c, r.x, y, vt, st);
        fp_canvas_put(c, r.x + r.w - 1, y, vt, st);
    }
    fp_canvas_put(c, r.x, r.y, tl, st);
    fp_canvas_put(c, r.x + r.w - 1, r.y, tr, st);
    fp_canvas_put(c, r.x, r.y + r.h - 1, bl, st);
    fp_canvas_put(c, r.x + r.w - 1, r.y + r.h - 1, br, st);
    if (title && *title && r.w > 6) {
        fp_style ts = {color, {0}, FP_BOLD};
        char tmp[160];
        snprintf(tmp, sizeof tmp, " %s ", title);
        fp_canvas_text(c, r.x + 2, r.y, tmp, ts, r.w - 4);
    }
}

fp_rect fp_canvas_set_clip(fp_canvas *c, fp_rect r) {
    fp_rect old = c->clip;
    c->clip = r;
    return old;
}

double fp_canvas_set_alpha(fp_canvas *c, double a) {
    double old = c->alpha;
    c->alpha = FP_CLAMP(a, 0.0, 1.0);
    return old;
}
