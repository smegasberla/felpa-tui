/* Test suite for felpa. Pure C, no dependencies. Runs headless. */
#include "../src/internal.h"
#include <math.h>

static int g_checks = 0, g_failed = 0, g_current_failed = 0;

#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failed++; g_current_failed++; \
    fprintf(stderr, "    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_INT(a, b) do { long long _a = (long long)(a), _b = (long long)(b); g_checks++; \
    if (_a != _b) { g_failed++; g_current_failed++; fprintf(stderr, "    FAIL %s:%d: %s == %s (%lld != %lld)\n", \
    __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
#define CHECK_STR(a, b) do { const char *_a = (a); g_checks++; if (strcmp(_a, (b)) != 0) { g_failed++; \
    g_current_failed++; fprintf(stderr, "    FAIL %s:%d: got \"%s\" expected \"%s\"\n", __FILE__, __LINE__, _a, (b)); } } while (0)
#define CHECK_NEAR(a, b, eps) do { double _a = (a), _b = (b); g_checks++; if (fabs(_a - _b) > (eps)) { \
    g_failed++; g_current_failed++; fprintf(stderr, "    FAIL %s:%d: %s ~= %s (%g vs %g)\n", \
    __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)

typedef void (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_case;

/* ========================================================================= */
/* Reactive                                                                   */
/* ========================================================================= */

typedef struct { int runs; double seen; fp_signal *s; } probe;

static void probe_fn(void *ctx) {
    probe *p = ctx;
    p->runs++;
    p->seen = fp_signal_get(p->s);
}

static void test_signal_effect(void) {
    fp_signal *s = fp_signal_new(1);
    probe p = {0, 0, s};
    fp_effect *e = fp_effect_new(probe_fn, &p);
    CHECK_INT(p.runs, 1);
    CHECK_NEAR(p.seen, 1, 1e-9);
    fp_signal_set(s, 5);
    CHECK_INT(p.runs, 2);
    CHECK_NEAR(p.seen, 5, 1e-9);
    fp_signal_set(s, 5);                 /* same value: no re-run */
    CHECK_INT(p.runs, 2);
    fp_effect_free(e);
    fp_signal_set(s, 9);
    CHECK_INT(p.runs, 2);                /* disposed */
    fp_signal_free(s);
}

typedef struct { fp_signal *a, *b; int runs; } two_probe;
typedef struct { fp_signal *flag, *x, *y; int runs; } dyn_state;
static void two_fn(void *ctx) {
    two_probe *t = ctx;
    t->runs++;
    (void)fp_signal_get(t->a);
    (void)fp_signal_get(t->b);
}

static void test_batch_and_dedupe(void) {
    fp_signal *a = fp_signal_new(0), *b = fp_signal_new(0);
    two_probe t = {a, b, 0};
    fp_effect *e = fp_effect_new(two_fn, &t);
    CHECK_INT(t.runs, 1);
    fp_batch_begin();
    fp_signal_set(a, 1);
    fp_signal_set(a, 2);
    fp_signal_set(b, 3);
    CHECK_INT(t.runs, 1);                /* deferred inside batch */
    fp_batch_end();
    CHECK_INT(t.runs, 2);                /* once for all three writes */
    fp_effect_free(e);
    fp_signal_free(a);
    fp_signal_free(b);
}

static void dyn_run(void *ctx) {
    dyn_state *d = ctx;
    d->runs++;
    if (fp_signal_get(d->flag) > 0) (void)fp_signal_get(d->x);
    else (void)fp_signal_get(d->y);
}

static void test_dynamic_dependencies(void) {
    fp_signal *flag = fp_signal_new(1), *x = fp_signal_new(0), *y = fp_signal_new(0);
    dyn_state d = {flag, x, y, 0};
    fp_effect *e = fp_effect_new(dyn_run, &d);
    CHECK_INT(d.runs, 1);
    fp_signal_set(y, 5);                 /* not a dependency yet */
    CHECK_INT(d.runs, 1);
    fp_signal_set(x, 3);
    CHECK_INT(d.runs, 2);
    fp_signal_set(flag, 0);              /* now depends on y instead of x */
    CHECK_INT(d.runs, 3);
    fp_signal_set(x, 9);                 /* x was dropped from the dependencies */
    CHECK_INT(d.runs, 3);
    fp_signal_set(y, 7);
    CHECK_INT(d.runs, 4);
    fp_effect_free(e);
    fp_signal_free(flag);
    fp_signal_free(x);
    fp_signal_free(y);
}

typedef struct { fp_signal *a; } doubler_ctx;
static double double_it(void *ctx) {
    return fp_signal_get(((doubler_ctx *)ctx)->a) * 2;
}

static void test_computed(void) {
    fp_signal *a = fp_signal_new(2);
    doubler_ctx c = {a};
    fp_signal *d = fp_computed(double_it, &c);
    CHECK_NEAR(fp_signal_get(d), 4, 1e-9);
    fp_signal_set(a, 5);
    CHECK_NEAR(fp_signal_get(d), 10, 1e-9);
    fp_signal_free(d);
    fp_signal_free(a);
}

static void test_free_subscribed_signal(void) {
    /* Freeing a signal that an effect depends on must not leave dangling deps. */
    fp_signal *s = fp_signal_new(1);
    probe p = {0, 0, s};
    fp_effect *e = fp_effect_new(probe_fn, &p);
    fp_signal_free(s);
    fp_effect_free(e);
    CHECK(1);
}

/* ========================================================================= */
/* Animation                                                                  */
/* ========================================================================= */

static int g_done_calls = 0;
static void on_done(void *ctx) { (void)ctx; g_done_calls++; }

static void test_easing_endpoints(void) {
    fp_ease all[] = {FP_EASE_LINEAR, FP_EASE_IN_QUAD, FP_EASE_IN_OUT_CUBIC, FP_EASE_OUT_CUBIC,
                     FP_EASE_OUT_BACK, FP_EASE_OUT_ELASTIC, FP_EASE_OUT_EXPO};
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        CHECK_NEAR(fp_ease_apply(all[i], 0.0), 0.0, 1e-9);
    }
    CHECK_NEAR(fp_ease_apply(FP_EASE_OUT_CUBIC, 0.5), 0.875, 1e-9);
    CHECK_NEAR(fp_ease_apply(FP_EASE_IN_OUT_CUBIC, 0.5), 0.5, 1e-9);
    CHECK(fp_ease_apply(FP_EASE_OUT_BACK, 0.5) > 1.0);     /* overshoots */
    /* out-cubic is monotonic */
    double prev = -1;
    for (int i = 0; i <= 100; i++) {
        double v = fp_ease_apply(FP_EASE_OUT_CUBIC, i / 100.0);
        CHECK(v >= prev);
        prev = v;
    }
}

static void test_tween_double(void) {
    fp_tween_cancel(&g_done_calls);
    double v = 0;
    g_done_calls = 0;
    fp_tween_from(&v, 0, 100, 1000, FP_EASE_LINEAR, on_done, NULL);
    CHECK(fp_tween_active());
    fp__anim_tick(500);
    CHECK_NEAR(v, 50, 1e-6);
    CHECK_INT(g_done_calls, 0);
    fp__anim_tick(600);                  /* overshoots the duration */
    CHECK_NEAR(v, 100, 0);               /* exact final value */
    CHECK_INT(g_done_calls, 1);
    CHECK(!fp_tween_active());
    fp__anim_tick(100);
    CHECK_INT(g_done_calls, 1);          /* callback only once */
}

static void test_tween_replaces_and_cancels(void) {
    double v = 0;
    fp_tween(&v, 10, 100, FP_EASE_LINEAR);
    fp_tween(&v, 20, 100, FP_EASE_LINEAR);   /* replaces the first */
    fp__anim_tick(100);
    CHECK_NEAR(v, 20, 0);
    fp_tween(&v, 50, 100, FP_EASE_LINEAR);
    fp_tween_cancel(&v);
    fp__anim_tick(100);
    CHECK_NEAR(v, 20, 0);                /* cancelled: value untouched */
}

static void test_tween_color(void) {
    fp_color c = FP_RGB(0, 0, 0);
    fp_tween_color(&c, FP_RGB(200, 100, 50), 100, FP_EASE_LINEAR);
    fp__anim_tick(50);
    CHECK_INT(c.r, 100);
    CHECK_INT(c.g, 50);
    CHECK_INT(c.b, 25);
    fp__anim_tick(100);
    CHECK_INT(c.r, 200);
    CHECK_INT(c.b, 50);
}

static void test_tween_signal(void) {
    fp_signal *s = fp_signal_new(0);
    probe p = {0, 0, s};
    fp_effect *e = fp_effect_new(probe_fn, &p);
    fp_tween_signal(s, 10, 100, FP_EASE_LINEAR);
    fp__anim_tick(50);
    CHECK_NEAR(p.seen, 5, 1e-6);         /* effect re-ran for each frame */
    fp__anim_tick(100);
    CHECK_NEAR(p.seen, 10, 0);
    fp_effect_free(e);
    fp_signal_free(s);
}

static void test_color_lerp(void) {
    fp_color a = FP_RGB(0, 0, 0), b = FP_RGB(255, 255, 255);
    CHECK_INT(fp_color_lerp(a, b, 0.0).r, 0);
    CHECK_INT(fp_color_lerp(a, b, 1.0).r, 255);
    CHECK_INT(fp_color_lerp(a, b, 2.0).r, 255);       /* clamped */
    CHECK_INT(fp_color_lerp(a, b, 0.5).r, 128);
}

/* ========================================================================= */
/* Text & utf8                                                                */
/* ========================================================================= */

static void test_utf8_and_width(void) {
    CHECK_INT(fp_cp_width('a'), 1);
    CHECK_INT(fp_cp_width(0x4E2D), 2);         /* 中 */
    CHECK_INT(fp_cp_width(0x1F600), 2);        /* 😀 */
    CHECK_INT(fp_cp_width(0x0301), 0);         /* combining acute */
    CHECK_INT(fp_text_width("h\xc3\xa9llo"), 5);
    CHECK_INT(fp_text_width("\xe4\xb8\xad\xe6\x96\x87"), 4);
    uint32_t cp = 0;
    char buf[4];
    for (uint32_t v = 0; v < 0x110000; v += 0x1F3) {
        if (v >= 0xD800 && v <= 0xDFFF) continue;
        size_t n = fp_utf8_encode(v, buf);
        size_t used = fp_utf8_decode(buf, n, &cp);
        CHECK_INT(used, n);
        CHECK_INT(cp, v);
        if (cp != v) break;
    }
    /* Invalid input must not read past the end. */
    size_t used = fp_utf8_decode("\xe4\xb8", 2, &cp);
    CHECK_INT(used, 1);
    CHECK_INT(cp, 0xFFFD);
}

/* ========================================================================= */
/* Input parser                                                               */
/* ========================================================================= */

static int parse(const char *bytes, size_t n, fp_event *out, int max) {
    fp_input in;
    memset(&in, 0, sizeof in);
    return fp__input_feed(&in, (const uint8_t *)bytes, n, out, max);
}

static void test_input_basic(void) {
    fp_event ev[8];
    int n = parse("a", 1, ev, 8);
    CHECK_INT(n, 1);
    CHECK_INT(ev[0].key, FP_KEY_CHAR);
    CHECK_INT(ev[0].cp, 'a');

    n = parse("\r", 1, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_ENTER);
    n = parse("\x7f", 1, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_BACKSPACE);
    n = parse("\t", 1, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_TAB);
    n = parse("\x03", 1, ev, 8);                       /* Ctrl+C */
    CHECK_INT(ev[0].key, FP_KEY_CHAR);
    CHECK_INT(ev[0].cp, 'c');
    CHECK(ev[0].mods & FP_MOD_CTRL);
    n = parse("\x01", 1, ev, 8);                       /* Ctrl+A */
    CHECK_INT(ev[0].cp, 'a');
}

static void test_input_sequences(void) {
    fp_event ev[8];
    int n;
    n = parse("\x1b[A", 3, ev, 8);
    CHECK_INT(n, 1); CHECK_INT(ev[0].key, FP_KEY_UP);
    n = parse("\x1bOB", 3, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_DOWN);
    n = parse("\x1b[1;5C", 6, ev, 8);                  /* Ctrl+Right */
    CHECK_INT(ev[0].key, FP_KEY_RIGHT);
    CHECK(ev[0].mods & FP_MOD_CTRL);
    n = parse("\x1b[3~", 4, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_DELETE);
    n = parse("\x1b[5~", 4, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_PGUP);
    n = parse("\x1bOP", 3, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_F1);
    n = parse("\x1b[15~", 5, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_F1 + 4);
    n = parse("\x1b[Z", 3, ev, 8);
    CHECK_INT(ev[0].key, FP_KEY_BACKTAB);
    n = parse("\x1b[H\x1b[F", 6, ev, 8);
    CHECK_INT(n, 2);
    CHECK_INT(ev[0].key, FP_KEY_HOME);
    CHECK_INT(ev[1].key, FP_KEY_END);
    /* Unknown sequences are swallowed, not turned into garbage keys. */
    n = parse("\x1b[?2026$y", 9, ev, 8);
    CHECK_INT(n, 0);
}

static void test_input_mouse(void) {
    fp_event ev[8];
    int n = parse("\x1b[<0;10;5M", 10, ev, 8);
    CHECK_INT(n, 1);
    CHECK_INT(ev[0].type, FP_EV_MOUSE);
    CHECK_INT(ev[0].mx, 9);
    CHECK_INT(ev[0].my, 4);
    CHECK_INT(ev[0].button, FP_MOUSE_LEFT);
    CHECK_INT(ev[0].pressed, 1);
    n = parse("\x1b[<0;10;5m", 10, ev, 8);
    CHECK_INT(ev[0].pressed, 0);
    n = parse("\x1b[<64;1;1M", 10, ev, 8);
    CHECK_INT(ev[0].button, FP_MOUSE_WHEEL_UP);
    n = parse("\x1b[<2;3;3M", 9, ev, 8);
    CHECK_INT(ev[0].button, FP_MOUSE_RIGHT);
    n = parse("\x1b[<35;3;3M", 10, ev, 8);            /* hover: reported as motion */
    CHECK_INT(n, 1);
    CHECK_INT(ev[0].motion, 1);
    n = parse("\x1b[<32;3;3M", 10, ev, 8);            /* drag with the left button */
    CHECK_INT(ev[0].motion, 2);
    CHECK_INT(ev[0].button, FP_MOUSE_LEFT);
}

static void test_input_split_and_escape(void) {
    fp_input in;
    fp_event ev[8];
    memset(&in, 0, sizeof in);
    /* A CSI split across reads is reassembled. */
    int n = fp__input_feed(&in, (const uint8_t *)"\x1b[", 2, ev, 8);
    CHECK_INT(n, 0);
    n = fp__input_feed(&in, (const uint8_t *)"A", 1, ev, 8);
    CHECK_INT(n, 1);
    CHECK_INT(ev[0].key, FP_KEY_UP);
    /* A UTF-8 character split across reads. */
    n = fp__input_feed(&in, (const uint8_t *)"\xc3", 1, ev, 8);
    CHECK_INT(n, 0);
    n = fp__input_feed(&in, (const uint8_t *)"\xa9", 1, ev, 8);
    CHECK_INT(n, 1);
    CHECK_INT(ev[0].cp, 0xE9);
    /* A lone ESC waits; flush turns it into the Escape key. */
    n = fp__input_feed(&in, (const uint8_t *)"\x1b", 1, ev, 8);
    CHECK_INT(n, 0);
    n = fp__input_flush(&in, ev, 8);
    CHECK_INT(n, 1);
    CHECK_INT(ev[0].key, FP_KEY_ESC);
    /* Alt+x */
    n = parse("\x1b" "x", 2, ev, 8);
    CHECK_INT(ev[0].cp, 'x');
    CHECK(ev[0].mods & FP_MOD_ALT);
    /* Wide and 4-byte characters */
    n = parse("\xe4\xb8\xad", 3, ev, 8);
    CHECK_INT(ev[0].cp, 0x4E2D);
    n = parse("\xf0\x9f\x98\x80", 4, ev, 8);
    CHECK_INT(ev[0].cp, 0x1F600);
}

static void test_input_fuzz(void) {
    /* Random bytes must never crash or overflow. */
    unsigned seed = 12345;
    fp_event ev[64];
    for (int round = 0; round < 2000; round++) {
        uint8_t data[300];
        size_t len = 1 + (round % 300);
        for (size_t i = 0; i < len; i++) {
            seed = seed * 1103515245u + 12345u;
            data[i] = (uint8_t)(seed >> 16);
        }
        fp_input in;
        memset(&in, 0, sizeof in);
        size_t pos = 0;
        while (pos < len) {
            size_t chunk = 1 + (seed % 7);
            if (pos + chunk > len) chunk = len - pos;
            int n = fp__input_feed(&in, data + pos, chunk, ev, 64);
            CHECK(n >= 0 && n <= 64);
            pos += chunk;
        }
        (void)fp__input_flush(&in, ev, 64);
    }
    CHECK(1);
}

/* ========================================================================= */
/* Buffers, canvas, rendering                                                 */
/* ========================================================================= */

static void test_wide_cells(void) {
    fp_buffer *b = fp__buffer_new(6, 1);
    fp_style st = {FP_RGB(255, 255, 255), {0}, 0};
    fp__buffer_put(b, 0, 0, 0x4E2D, 2, st);            /* 中 occupies 0..1 */
    CHECK_INT(b->cells[0].width, 2);
    CHECK_INT(b->cells[1].width, 0);
    fp__buffer_put(b, 1, 0, 'x', 1, st);               /* overwrite right half */
    CHECK_INT(b->cells[0].cp, ' ');
    CHECK_INT(b->cells[1].cp, 'x');
    fp__buffer_put(b, 5, 0, 0x4E2D, 2, st);            /* no room at the edge */
    CHECK_INT(b->cells[5].cp, ' ');
    fp__buffer_free(b);
}

static void test_canvas_clip_and_text(void) {
    fp_buffer *b = fp__buffer_new(10, 2);
    fp__buffer_clear(b, FP_NOCOLOR);
    fp_canvas c = {b, {2, 0, 4, 2}, 1.0};
    fp_style st = {FP_RGB(1, 2, 3), {0}, 0};
    int drawn = fp_canvas_text(&c, 0, 0, "abcdefgh", st, 0);
    CHECK_INT(drawn, 8);
    CHECK_INT(b->cells[1].cp, ' ');     /* outside the clip */
    CHECK_INT(b->cells[2].cp, 'c');
    CHECK_INT(b->cells[5].cp, 'f');
    CHECK_INT(b->cells[6].cp, ' ');
    fp__buffer_free(b);
}

static void test_render_diff(void) {
    fp_buffer *a = fp__buffer_new(8, 2);
    fp_buffer *b = fp__buffer_new(8, 2);
    char *out = NULL;
    size_t cap = 0;
    fp__buffer_clear(a, FP_NOCOLOR);
    fp__buffer_clear(b, FP_NOCOLOR);
    size_t n = fp__render_diff(a, b, 1, 0, &out, &cap);
    CHECK_INT(n, 0);                              /* identical frames: nothing to send */

    fp_style st = {FP_RGB(9, 8, 7), {0}, 0};
    fp__buffer_put(b, 3, 1, 'Q', 1, st);
    n = fp__render_diff(a, b, 1, 0, &out, &cap);
    CHECK(n > 0);
    CHECK(strstr(out, "\x1b[2;4H") != NULL);     /* 1-based row/col */
    CHECK(strstr(out, "38;2;9;8;7") != NULL);
    CHECK(strstr(out, "Q") != NULL);

    /* 256-color fallback uses the 38;5 form */
    n = fp__render_diff(a, b, 0, 0, &out, &cap);
    CHECK(strstr(out, "38;5;") != NULL);
    CHECK(strstr(out, "38;2;") == NULL);

    /* Forced full repaint writes every cell */
    n = fp__render_diff(a, b, 1, 1, &out, &cap);
    CHECK(n > 16);
    free(out);
    fp__buffer_free(a);
    fp__buffer_free(b);
}

static void test_box_drawing(void) {
    fp_buffer *b = fp__buffer_new(6, 3);
    fp__buffer_clear(b, FP_NOCOLOR);
    fp_canvas c = {b, {0, 0, 6, 3}, 1.0};
    fp_canvas_box(&c, (fp_rect){0, 0, 6, 3}, FP_BORDER_ROUNDED, FP_RGB(1, 1, 1), NULL);
    CHECK_INT(b->cells[0].cp, 0x256D);
    CHECK_INT(b->cells[5].cp, 0x256E);
    CHECK_INT(b->cells[12].cp, 0x2570);
    CHECK_INT(b->cells[17].cp, 0x256F);
    fp__buffer_free(b);
}

/* ========================================================================= */
/* Layout and widgets (headless app)                                          */
/* ========================================================================= */

static fp_app *new_app(int w, int h) {
    return fp_app_new_headless(w, h);
}

static void test_layout_flex_row(void) {
    fp_app *app = new_app(30, 5);
    fp_widget *row = fp_box_new(fp_app_root(app));
    row->dir = FP_ROW;
    fp_widget *a = fp_box_new(row);
    fp_widget *b = fp_box_new(row);
    a->grow = 1;
    b->grow = 2;
    fp_app_step(app, 0, NULL);
    CHECK_INT(a->rect.w, 10);
    CHECK_INT(b->rect.w, 20);
    CHECK_INT(b->rect.x, 10);
    fp_app_free(app);
}

static void test_layout_gap_padding_fixed(void) {
    fp_app *app = new_app(30, 10);
    fp_widget *root = fp_app_root(app);
    root->dir = FP_COL;
    fp_widget *fixed = fp_box_new(root);
    fixed->height = 3;
    fp_widget *flex = fp_box_new(root);
    flex->grow = 1;
    fp_widget_set_gap(root, 1);
    fp_widget_set_padding(root, 1, 2, 1, 2);
    fp_app_step(app, 0, NULL);
    /* inner: x=2, y=1, w=26, h=8 ; gap 1 leaves 7 rows for the flex child */
    CHECK_INT(fixed->rect.y, 1);
    CHECK_INT(fixed->rect.h, 3);
    CHECK_INT(flex->rect.y, 5);
    CHECK_INT(flex->rect.h, 4);
    CHECK_INT(flex->rect.w, 26);
    fp_app_free(app);
}

static void test_layout_border_and_align(void) {
    fp_app *app = new_app(20, 6);
    fp_widget *root = fp_app_root(app);
    fp_widget *box = fp_box_new(root);
    fp_widget_set_border(box, FP_BORDER_SINGLE, FP_NOCOLOR);
    box->height = 4;
    fp_widget *c = fp_box_new(box);
    c->width = 4;
    c->height = 1;
    c->align = FP_ALIGN_CENTER;
    fp_app_step(app, 0, NULL);
    CHECK_INT(box->inner.x, 1);
    CHECK_INT(box->inner.w, 18);
    CHECK_INT(c->rect.x, 1 + (18 - 4) / 2);
    CHECK_INT(c->rect.w, 4);
    fp_app_free(app);
}


/* Effects used by app-level tests (must be top-level to take their address) */
typedef struct { fp_signal *s; fp_widget *label; } label_bind;
static void label_bind_run(void *p) {
    label_bind *b = p;
    char buf[32];
    snprintf(buf, sizeof buf, "count=%d", (int)fp_signal_get(b->s));
    fp_label_set(b->label, buf);
}

static void test_label_binding(void) {
    fp_app *app = new_app(20, 3);
    fp_widget *root = fp_app_root(app);
    fp_widget *label = fp_label_new(root, "start");
    fp_signal *count = fp_signal_new(0);
    label_bind ctx = {count, label};
    fp_effect *e = fp_effect_new(label_bind_run, &ctx);
    fp_app_step(app, 0, NULL);
    char *txt = fp_app_dump_text(app);
    CHECK(strstr(txt, "count=0") != NULL);
    free(txt);
    fp_signal_set(count, 42);
    fp_app_step(app, 0, NULL);
    txt = fp_app_dump_text(app);
    CHECK(strstr(txt, "count=42") != NULL);
    free(txt);
    fp_effect_free(e);
    fp_signal_free(count);
    fp_app_free(app);
}

static void test_rendered_box_title(void) {
    fp_app *app = new_app(16, 3);
    fp_widget *root = fp_app_root(app);
    fp_widget *box = fp_box_new(root);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_NOCOLOR);
    box->title = "Hello";
    fp_app_step(app, 0, NULL);
    char *txt = fp_app_dump_text(app);
    char first[64];
    /* first line of the frame, up to '\n' */
    const char *nl = strchr(txt, '\n');
    size_t len = nl ? (size_t)(nl - txt) : strlen(txt);
    if (len >= sizeof first) len = sizeof first - 1;
    memcpy(first, txt, len);
    first[len] = '\0';
    CHECK(strstr(first, "\xe2\x95\xad\xe2\x94\x80 Hello ") != NULL);   /* ╭─ Hello */
    CHECK(strstr(first, "\xe2\x95\xad") != NULL);     /* ╭ */
    free(txt);
    fp_app_free(app);
}

typedef struct { int clicks; int enters; int changes; } counters;
static void btn_action(fp_widget *w) { ((counters *)w->user)->clicks++; }
static void input_change(fp_widget *w) { ((counters *)w->user)->changes++; }
static void input_action(fp_widget *w) { ((counters *)w->user)->enters++; }

static void test_focus_tab_and_typing(void) {
    fp_app *app = new_app(40, 10);
    fp_widget *root = fp_app_root(app);
    counters cnt = {0, 0, 0};
    fp_widget *b1 = fp_button_new(root, "One");
    fp_widget *in = fp_input_new(root, "type here");
    fp_widget *b2 = fp_button_new(root, "Two");
    b1->user = &cnt;
    b1->on_action = btn_action;
    in->user = &cnt;
    in->on_change = input_change;
    in->on_action = input_action;
    fp_app_step(app, 0, NULL);
    CHECK(fp_app_focused(app) == b1);                 /* first focusable */

    fp_event tab = fp_ev_key(FP_KEY_TAB, 0, 0);
    fp_app_step(app, 0, &tab);
    CHECK(fp_app_focused(app) == in);
    fp_app_step(app, 0, &tab);
    CHECK(fp_app_focused(app) == b2);
    fp_app_step(app, 0, &tab);
    CHECK(fp_app_focused(app) == b1);                 /* wraps around */

    fp_event back = fp_ev_key(FP_KEY_BACKTAB, 0, FP_MOD_SHIFT);
    fp_app_step(app, 0, &back);
    CHECK(fp_app_focused(app) == b2);

    /* Typing goes to the focused input. */
    fp_widget_focus(in);
    const char *word = "héllo";
    size_t n = strlen(word);
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        i += fp_utf8_decode(word + i, n - i, &cp);
        fp_event ev = fp_ev_char(cp);
        fp_app_step(app, 0, &ev);
    }
    CHECK_STR(fp_input_get(in), "héllo");
    CHECK_INT(cnt.changes, 5);

    fp_event bs = fp_ev_key(FP_KEY_BACKSPACE, 0, 0);
    fp_app_step(app, 0, &bs);
    CHECK_STR(fp_input_get(in), "héll");
    fp_event left = fp_ev_key(FP_KEY_LEFT, 0, 0);
    fp_app_step(app, 0, &left);
    fp_app_step(app, 0, &left);
    fp_event del = fp_ev_key(FP_KEY_DELETE, 0, 0);
    fp_app_step(app, 0, &del);
    CHECK_STR(fp_input_get(in), "hél");
    fp_event enter = fp_ev_key(FP_KEY_ENTER, 0, 0);
    fp_app_step(app, 0, &enter);
    CHECK_INT(cnt.enters, 1);

    /* Enter on a focused button presses it. */
    fp_widget_focus(b1);
    fp_app_step(app, 0, &enter);
    CHECK_INT(cnt.clicks, 1);
    fp_event space = fp_ev_char(' ');
    fp_app_step(app, 0, &space);
    CHECK_INT(cnt.clicks, 2);
    fp_app_free(app);
}

static void test_mouse_click_and_focus(void) {
    fp_app *app = new_app(40, 10);
    fp_widget *root = fp_app_root(app);
    counters cnt = {0, 0, 0};
    fp_widget *in = fp_input_new(root, "x");
    fp_widget *btn = fp_button_new(root, "Go");
    btn->user = &cnt;
    btn->on_action = btn_action;
    fp_app_step(app, 0, NULL);
    fp_event click = fp_ev_mouse(btn->rect.x + 1, btn->rect.y + 1, FP_MOUSE_LEFT, 1);
    fp_app_step(app, 0, &click);
    CHECK_INT(cnt.clicks, 1);
    CHECK(fp_app_focused(app) == btn);
    fp_event click_in = fp_ev_mouse(in->rect.x + 2, in->rect.y + 1, FP_MOUSE_LEFT, 1);
    fp_app_step(app, 0, &click_in);
    CHECK(fp_app_focused(app) == in);
    /* Release events do nothing to buttons. */
    fp_event rel = fp_ev_mouse(btn->rect.x + 1, btn->rect.y + 1, FP_MOUSE_LEFT, 0);
    fp_app_step(app, 0, &rel);
    CHECK_INT(cnt.clicks, 1);
    fp_app_free(app);
}

typedef struct { int selected_changes; int actions; } list_counters;
static void list_change(fp_widget *w) { ((list_counters *)w->user)->selected_changes++; }
static void list_action(fp_widget *w) { ((list_counters *)w->user)->actions++; }

static void test_list_navigation(void) {
    static const char *items[] = {"alpha", "beta", "gamma", "delta", "epsilon"};
    fp_app *app = new_app(30, 6);     /* tiny: forces scrolling */
    fp_widget *root = fp_app_root(app);
    fp_widget *list = fp_list_new(root, items, 5);
    list->height = 4;                 /* 2 visible rows: scrolling is needed */
    list_counters lc = {0, 0};
    list->user = &lc;
    list->on_change = list_change;
    list->on_action = list_action;
    fp_app_step(app, 0, NULL);
    CHECK(fp_app_focused(app) == list);
    fp_event down = fp_ev_key(FP_KEY_DOWN, 0, 0);
    for (int i = 0; i < 4; i++) fp_app_step(app, 0, &down);
    CHECK_INT(list->as.list.selected, 4);
    CHECK_INT(lc.selected_changes, 4);
    fp_event up = fp_ev_key(FP_KEY_UP, 0, 0);
    for (int i = 0; i < 10; i++) fp_app_step(app, 0, &up);   /* clamps at 0 */
    CHECK_INT(list->as.list.selected, 0);
    fp_event end = fp_ev_key(FP_KEY_END, 0, 0);
    fp_app_step(app, 0, &end);
    CHECK_INT(list->as.list.selected, 4);
    CHECK(list->as.list.scroll > 0);                      /* scrolled to show it */
    fp_event enter = fp_ev_key(FP_KEY_ENTER, 0, 0);
    fp_app_step(app, 0, &enter);
    CHECK_INT(lc.actions, 1);
    fp_app_free(app);
}

static void test_checkbox_toggle(void) {
    fp_app *app = new_app(20, 3);
    fp_widget *root = fp_app_root(app);
    fp_widget *cb = fp_checkbox_new(root, "Accept");
    counters cnt = {0, 0, 0};
    cb->user = &cnt;
    cb->on_action = btn_action;
    fp_app_step(app, 0, NULL);
    fp_event space = fp_ev_char(' ');
    fp_app_step(app, 0, &space);
    CHECK_INT(cb->as.checkbox.checked, 1);
    fp_app_step(app, 0, &space);
    CHECK_INT(cb->as.checkbox.checked, 0);
    CHECK_INT(cnt.clicks, 2);
    fp_app_free(app);
}

static void test_progress_animation(void) {
    fp_app *app = new_app(30, 2);
    fp_widget *root = fp_app_root(app);
    fp_widget *p = fp_progress_new(root);
    fp_progress_animate(p, 0.5, 400);
    fp_app_step(app, 200, NULL);
    CHECK(p->as.progress.value > 0.0 && p->as.progress.value < 0.5);
    fp_app_step(app, 300, NULL);
    CHECK_NEAR(p->as.progress.value, 0.5, 1e-12);
    fp_app_free(app);
}

static int g_timer_hits = 0;
static void timer_cb(void *ctx) { (void)ctx; g_timer_hits++; }

static void test_timers_and_clock(void) {
    fp_app *app = new_app(10, 2);
    g_timer_hits = 0;
    int every = fp_timer_every(app, 100, timer_cb, NULL);
    int once = fp_timer_after(app, 250, timer_cb, NULL);
    (void)once;
    for (int i = 0; i < 10; i++) fp_app_step(app, 50, NULL);     /* 500 ms */
    CHECK_INT(g_timer_hits, 5 + 1);
    fp_timer_cancel(app, every);
    for (int i = 0; i < 10; i++) fp_app_step(app, 50, NULL);
    CHECK_INT(g_timer_hits, 6);
    CHECK_NEAR(fp_app_time(app), 1.0, 1e-9);
    fp_app_free(app);
}

static void test_destroy_and_focus_recovery(void) {
    fp_app *app = new_app(20, 4);
    fp_widget *root = fp_app_root(app);
    fp_widget *box = fp_box_new(root);
    fp_widget *b = fp_button_new(box, "x");
    fp_widget *other = fp_button_new(root, "y");
    fp_app_step(app, 0, NULL);
    fp_widget_focus(b);
    CHECK(fp_app_focused(app) == b);
    fp_widget_destroy(box);
    fp_app_step(app, 0, NULL);
    CHECK(fp_app_focused(app) == other);     /* focus moved to a live widget */
    fp_app_free(app);
}

static void test_hidden_widgets_skipped(void) {
    fp_app *app = new_app(20, 4);
    fp_widget *root = fp_app_root(app);
    fp_widget *a = fp_button_new(root, "a");
    fp_widget *b = fp_button_new(root, "b");
    fp_app_step(app, 0, NULL);
    fp_widget_set_visible(a, false);
    fp_widget_focus(b);
    fp_event tab = fp_ev_key(FP_KEY_TAB, 0, 0);
    fp_app_step(app, 0, &tab);
    CHECK(fp_app_focused(app) == b);         /* only one visible focusable */
    fp_app_free(app);
}


static bool g_hook_hit = false;
static bool global_hook(fp_app *app, const fp_event *ev, void *ctx) {
    (void)app; (void)ctx;
    if (ev->key == FP_KEY_F1) { g_hook_hit = true; return true; }
    return false;
}

static void test_global_hook_runs_when_unhandled(void) {
    fp_app *app = new_app(10, 2);
    fp_widget_focus(fp_button_new(fp_app_root(app), "b"));
    fp_app_step(app, 0, NULL);
    fp_app_on_key(app, global_hook, NULL);
    fp_event f1 = fp_ev_key(FP_KEY_F1, 0, 0);
    fp_app_step(app, 0, &f1);
    CHECK(g_hook_hit);
    fp_app_free(app);
}

static void test_fade_alpha(void) {
    fp_app *app = new_app(10, 2);
    fp_widget *root = fp_app_root(app);
    fp_widget *l = fp_label_new(root, "hi");
    fp_widget_set_colors(l, FP_RGB(255, 255, 255), FP_NOCOLOR);
    fp_app_step(app, 0, NULL);
    fp_style st;
    CHECK_INT(fp_app_cell(app, 0, 0, &st), 'h');
    CHECK_INT(st.fg.r, 255);
    l->alpha = 0.0;                      /* fully transparent: not drawn */
    fp_app_step(app, 0, NULL);
    CHECK_INT(fp_app_cell(app, 0, 0, &st), ' ');
    l->alpha = 0.5;                      /* blended toward the background */
    fp_app_step(app, 0, NULL);
    CHECK_INT(fp_app_cell(app, 0, 0, &st), 'h');
    CHECK(st.fg.r > 15 && st.fg.r < 255);
    fp_app_free(app);
}

static void test_theme_switch(void) {
    fp_app *app = new_app(10, 2);
    fp_app_set_theme(app, fp_theme_light());
    fp_app_step(app, 0, NULL);
    fp_style st;
    fp_app_cell(app, 0, 0, &st);
    fp_theme light = fp_theme_light();
    CHECK_INT(st.bg.r, light.bg.r);
    fp_app_free(app);
}

static void test_stretch_in_column(void) {
    fp_app *app = new_app(10, 4);
    fp_widget *root = fp_app_root(app);
    fp_widget *b = fp_button_new(root, "wide");
    fp_app_step(app, 0, NULL);
    CHECK_INT(b->rect.w, 10);
    fp_app_free(app);
}

/* Many widgets and signals: exercises allocation paths (run under ASan). */
static void test_stress_tree(void) {
    fp_app *app = new_app(80, 24);
    fp_widget *root = fp_app_root(app);
    fp_signal *s = fp_signal_new(0);
    for (int round = 0; round < 20; round++) {
        fp_widget *box = fp_box_new(root);
        box->dir = FP_ROW;
        for (int i = 0; i < 50; i++) {
            fp_widget *l = fp_label_new(box, "x");
            (void)l;
            fp_button_new(box, "b");
        }
        fp_signal_set(s, round);
        fp_app_step(app, 16, NULL);
        fp_widget_destroy(box);
    }
    fp_signal_free(s);
    fp_app_free(app);
}

/* ========================================================================= */
/* Runner                                                                     */
/* ========================================================================= */

#define T(f) { #f, f }
static const test_case k_tests[] = {
    T(test_signal_effect),
    T(test_batch_and_dedupe),
    T(test_dynamic_dependencies),
    T(test_computed),
    T(test_free_subscribed_signal),
    T(test_easing_endpoints),
    T(test_tween_double),
    T(test_tween_replaces_and_cancels),
    T(test_tween_color),
    T(test_tween_signal),
    T(test_color_lerp),
    T(test_utf8_and_width),
    T(test_input_basic),
    T(test_input_sequences),
    T(test_input_mouse),
    T(test_input_split_and_escape),
    T(test_input_fuzz),
    T(test_wide_cells),
    T(test_canvas_clip_and_text),
    T(test_render_diff),
    T(test_box_drawing),
    T(test_layout_flex_row),
    T(test_layout_gap_padding_fixed),
    T(test_layout_border_and_align),
    T(test_label_binding),
    T(test_rendered_box_title),
    T(test_focus_tab_and_typing),
    T(test_mouse_click_and_focus),
    T(test_list_navigation),
    T(test_checkbox_toggle),
    T(test_progress_animation),
    T(test_timers_and_clock),
    T(test_destroy_and_focus_recovery),
    T(test_hidden_widgets_skipped),
    T(test_global_hook_runs_when_unhandled),
    T(test_fade_alpha),
    T(test_theme_switch),
    T(test_stretch_in_column),
    T(test_stress_tree),
};

int main(void) {
    size_t n = sizeof k_tests / sizeof k_tests[0];
    int failed_tests = 0;
    for (size_t i = 0; i < n; i++) {
        g_current_failed = 0;
        k_tests[i].fn();
        if (g_current_failed) {
            failed_tests++;
            printf("[FAIL] %s\n", k_tests[i].name);
        } else {
            printf("[ ok ] %s\n", k_tests[i].name);
        }
    }
    printf("\n%d tests, %d failed, %d checks, %d check failures\n",
           (int)n, failed_tests, g_checks, g_failed);
    return failed_tests ? 1 : 0;
}
