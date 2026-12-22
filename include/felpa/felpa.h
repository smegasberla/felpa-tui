/*
 * felpa - a reactive, animated terminal UI framework in portable C11.
 *
 * Platforms: Linux, macOS, BSDs, Android (Termux / NDK terminals), Windows
 *            (Windows Terminal / conhost with VT), iOS (POSIX-compatible
 *            terminals such as iSH, plus headless rendering for embedding).
 *
 * Architecture
 *   - reactive : signals, effects, computed values, batching
 *   - anim     : tweens with easing, color transitions, signal tweens
 *   - widgets  : retained tree, flex-style layout, focus, mouse, keys
 *   - render   : double-buffered cell grid, minimal diff output, truecolor
 *                with automatic 256-color fallback
 *   - app      : event loop, timers, frame pacing, headless mode for tests
 *
 * License: MIT
 */
#ifndef FELPA_H
#define FELPA_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FP_VERSION_MAJOR 1
#define FP_VERSION_MINOR 1
#define FP_VERSION_PATCH 0

/* ------------------------------------------------------------------------- */
/* Geometry, color, style                                                     */
/* ------------------------------------------------------------------------- */

typedef struct { int x, y, w, h; } fp_rect;

/* set == 0 means "not specified" (inherit / transparent). */
typedef struct { uint8_t r, g, b, set; } fp_color;

#define FP_RGB(R, G, B) ((fp_color){(uint8_t)(R), (uint8_t)(G), (uint8_t)(B), 1})
#define FP_NOCOLOR      ((fp_color){0, 0, 0, 0})

enum {
    FP_BOLD      = 1 << 0,
    FP_DIM       = 1 << 1,
    FP_ITALIC    = 1 << 2,
    FP_UNDERLINE = 1 << 3,
    FP_REVERSE   = 1 << 4,
    FP_STRIKE    = 1 << 5
};

typedef struct { fp_color fg, bg; uint8_t attrs; } fp_style;

/* Linear interpolation in sRGB space. t is clamped to [0,1]. */
fp_color fp_color_lerp(fp_color a, fp_color b, double t);

typedef struct {
    fp_color bg, surface, text, muted, accent, accent2, success, warning, danger, border;
} fp_theme;

fp_theme fp_theme_dark(void);
fp_theme fp_theme_light(void);

/* ------------------------------------------------------------------------- */
/* Text utilities (UTF-8 aware)                                               */
/* ------------------------------------------------------------------------- */

/* Decode one code point from s (at most n bytes). Returns bytes consumed (>=1). */
size_t fp_utf8_decode(const char *s, size_t n, uint32_t *cp);
/* Terminal cell width of a code point: 0, 1 or 2. */
int fp_cp_width(uint32_t cp);
/* Display width in cells of a UTF-8 string. */
int fp_text_width(const char *s);
/* Encode code point into out (needs 4 bytes). Returns length. */
size_t fp_utf8_encode(uint32_t cp, char *out);

/* ------------------------------------------------------------------------- */
/* Events                                                                     */
/* ------------------------------------------------------------------------- */

typedef enum {
    FP_EV_NONE = 0,
    FP_EV_KEY,
    FP_EV_MOUSE,
    FP_EV_RESIZE,
    FP_EV_TICK,
    FP_EV_FOCUS          /* terminal window focus: pressed = 1 gained, 0 lost */
} fp_event_type;

typedef enum {
    FP_KEY_NONE = 0,
    FP_KEY_CHAR,        /* printable: see ev->cp; ctrl+letter sets FP_MOD_CTRL */
    FP_KEY_ENTER,
    FP_KEY_TAB,
    FP_KEY_BACKTAB,
    FP_KEY_ESC,
    FP_KEY_BACKSPACE,
    FP_KEY_DELETE,
    FP_KEY_INSERT,
    FP_KEY_UP,
    FP_KEY_DOWN,
    FP_KEY_LEFT,
    FP_KEY_RIGHT,
    FP_KEY_HOME,
    FP_KEY_END,
    FP_KEY_PGUP,
    FP_KEY_PGDN,
    FP_KEY_F1 = 100     /* F1..F12 are FP_KEY_F1 + (n-1) */
} fp_key;

/* FP_MOD_PASTE marks characters that arrived inside a bracketed paste. */
enum { FP_MOD_SHIFT = 1, FP_MOD_ALT = 2, FP_MOD_CTRL = 4, FP_MOD_PASTE = 8 };

enum {
    FP_MOUSE_LEFT = 0, FP_MOUSE_MIDDLE = 1, FP_MOUSE_RIGHT = 2,
    FP_MOUSE_WHEEL_UP = 64, FP_MOUSE_WHEEL_DOWN = 65,
    FP_MOUSE_NONE = -1
};

typedef struct {
    fp_event_type type;
    int key;            /* fp_key, for FP_EV_KEY */
    uint32_t cp;        /* code point, for FP_KEY_CHAR */
    int mods;           /* FP_MOD_* */
    int mx, my;         /* mouse position (0-based), for FP_EV_MOUSE */
    int button;         /* FP_MOUSE_* */
    int pressed;        /* 1 press, 0 release, for FP_EV_MOUSE */
    int motion;         /* FP_EV_MOUSE: 0 none, 1 hover (no button), 2 drag (button held) */
    int w, h;           /* new size, for FP_EV_RESIZE */
} fp_event;

/* ------------------------------------------------------------------------- */
/* Reactive state: signals, effects, computed values                          */
/* ------------------------------------------------------------------------- */

typedef struct fp_signal fp_signal;
typedef struct fp_effect fp_effect;

fp_signal *fp_signal_new(double initial);
void       fp_signal_free(fp_signal *s);
/* Reading inside an effect subscribes that effect to the signal. */
double     fp_signal_get(fp_signal *s);
/* Writing a different value re-runs subscribed effects (batched if inside fp_batch). */
void       fp_signal_set(fp_signal *s, double v);
/* Mark the signal changed even if its value is the same (for mutable state). */
void       fp_signal_notify(fp_signal *s);

typedef void (*fp_effect_fn)(void *ctx);
/* Creates an effect and runs it immediately. Tracks every signal it reads. */
fp_effect *fp_effect_new(fp_effect_fn fn, void *ctx);
void       fp_effect_free(fp_effect *e);

/* A derived signal; fn is re-evaluated whenever its inputs change. */
fp_signal *fp_computed(double (*fn)(void *ctx), void *ctx);

/* Batch several writes; effects run once at the end. Nestable. */
void fp_batch_begin(void);
void fp_batch_end(void);

/* ------------------------------------------------------------------------- */
/* Animation                                                                  */
/* ------------------------------------------------------------------------- */

typedef enum {
    FP_EASE_LINEAR,
    FP_EASE_IN_QUAD,
    FP_EASE_IN_OUT_CUBIC,
    FP_EASE_OUT_CUBIC,
    FP_EASE_OUT_BACK,
    FP_EASE_OUT_ELASTIC,
    FP_EASE_OUT_EXPO
} fp_ease;

double fp_ease_apply(fp_ease e, double t);

/* Tween *target from its current value to `to` over `ms` milliseconds.
 * Starting a new tween on the same target replaces the old one. */
void fp_tween(double *target, double to, int ms, fp_ease e);
/* Same, but with an explicit start value and a completion callback. */
void fp_tween_from(double *target, double from, double to, int ms, fp_ease e,
                   void (*done)(void *ctx), void *ctx);
void fp_tween_color(fp_color *target, fp_color to, int ms, fp_ease e);
/* Tween a reactive signal (its effects re-run each frame). */
void fp_tween_signal(fp_signal *s, double to, int ms, fp_ease e);
void fp_tween_cancel(const void *target);
int  fp_tween_active(void);

/* ------------------------------------------------------------------------- */
/* Canvas (drawing surface handed to widgets)                                 */
/* ------------------------------------------------------------------------- */

typedef struct fp_canvas fp_canvas;

void fp_canvas_put(fp_canvas *c, int x, int y, uint32_t cp, fp_style st);
/* Text with a per-cell alpha, blended over whatever is already there.
 * Use it for text over gradient/shader backgrounds. */
void fp_canvas_put_alpha(fp_canvas *c, int x, int y, uint32_t cp, fp_color fg, double alpha);
void fp_canvas_fill(fp_canvas *c, fp_rect r, fp_color bg);
/* Draws UTF-8 text; returns number of cells written (clipped to maxw if >0). */
int  fp_canvas_text(fp_canvas *c, int x, int y, const char *s, fp_style st, int maxw);
/* Sets clip rectangle, returns the previous one. */
fp_rect fp_canvas_set_clip(fp_canvas *c, fp_rect r);
/* Global opacity multiplier applied to subsequent draws (0..1). */
double fp_canvas_set_alpha(fp_canvas *c, double a);

/* ------------------------------------------------------------------------- */
/* Braille canvas: 2x4 sub-cell resolution plotting                            */
/* ------------------------------------------------------------------------- */

typedef struct fp_braille fp_braille;

fp_braille *fp_braille_new(int cols, int rows);
void        fp_braille_free(fp_braille *b);
void        fp_braille_resize(fp_braille *b, int cols, int rows);
void        fp_braille_clear(fp_braille *b);
/* Dot coordinates are in 1/2 cell horizontally and 1/4 cell vertically. */
void        fp_braille_dot(fp_braille *b, double x, double y, fp_color c, double alpha);
void        fp_braille_line(fp_braille *b, double x0, double y0, double x1, double y1, fp_color c,
                            double alpha);
void        fp_braille_rect(fp_braille *b, fp_rect r, fp_color c);
/* Plots a series scaled to [min,max] across the canvas width. */
void        fp_braille_series(fp_braille *b, const double *data, int n, double min, double max,
                              fp_color a, fp_color b2);
/* Blits the canvas into c at rect r (cells outside r are dropped). */
void        fp_braille_render(const fp_braille *b, fp_canvas *c, fp_rect r);

/* ------------------------------------------------------------------------- */
/* Widgets                                                                    */
/* ------------------------------------------------------------------------- */

typedef struct fp_widget fp_widget;
typedef struct fp_app fp_app;
typedef struct fp_scope fp_scope;

typedef enum {
    FP_W_BOX, FP_W_LABEL, FP_W_BUTTON, FP_W_INPUT, FP_W_LIST,
    FP_W_PROGRESS, FP_W_SPINNER, FP_W_CHECKBOX, FP_W_CUSTOM,
    FP_W_SPARKLINE, FP_W_GAUGE, FP_W_CHART
} fp_kind;

typedef enum { FP_ROW, FP_COL } fp_dir;
typedef enum { FP_BORDER_NONE, FP_BORDER_SINGLE, FP_BORDER_ROUNDED,
               FP_BORDER_DOUBLE, FP_BORDER_HEAVY } fp_border;
typedef enum { FP_ALIGN_STRETCH, FP_ALIGN_START, FP_ALIGN_CENTER, FP_ALIGN_END } fp_align;
typedef enum { FP_TEXT_LEFT, FP_TEXT_CENTER, FP_TEXT_RIGHT } fp_text_align;

/* Bilinear-free per-cell gradient fill: colors a..b across r. */
void fp_canvas_gradient(fp_canvas *c, fp_rect r, fp_color a, fp_color b, int vertical);
/* Soft drop shadow behind r: darkens the cells around it by up to strength. */
void fp_canvas_shadow(fp_canvas *c, fp_rect r, int dx, int dy, double strength);
/* Blends a tint over a region: use for dimmed modal backdrops. */
void fp_canvas_dim(fp_canvas *c, fp_rect r, fp_color tint, double amount);
/* Records the previous frame color at a cell; 0 when the cell is empty. */
fp_color fp_canvas_get_bg(fp_canvas *c, int x, int y);

/* Draws a border (with optional title) around r. */
void fp_canvas_box(fp_canvas *c, fp_rect r, fp_border border, fp_color color, const char *title);
/* Same, with the border color interpolated around the perimeter. */
void fp_canvas_box_gradient(fp_canvas *c, fp_rect r, fp_border border, fp_color a, fp_color b,
                            const char *title);

struct fp_widget {
    fp_kind kind;
    fp_widget *parent, *first, *last, *next, *prev;
    int nchildren;
    fp_app *app;

    /* layout */
    fp_dir dir;            /* how children are arranged */
    int width, height;     /* fixed size (0 = automatic) */
    int grow;              /* flex weight on the parent's main axis (0 = none) */
    int pad_t, pad_r, pad_b, pad_l;
    int gap;               /* space between children */
    fp_align align;        /* cross-axis alignment */
    int visible;

    /* appearance; fg/bg unset => theme text / transparent */
    fp_border border;
    fp_color border_color;
    fp_color fg, bg;
    uint8_t attrs;
    const char *title;
    double alpha;          /* 0..1, animatable */

    /* interaction */
    int focusable, focused;
    bool (*on_key)(fp_widget *self, const fp_event *ev);     /* return true if handled */
    void (*on_action)(fp_widget *self);                       /* button press, toggle, submit, select */
    void (*on_change)(fp_widget *self);                       /* input text / list selection changed */
    void (*on_focus)(fp_widget *self, bool focused);
    void (*on_draw)(fp_widget *self, fp_canvas *c, fp_rect inner);   /* custom drawing */
    void (*on_measure)(fp_widget *self, int *w, int *h);             /* natural content size */
    void *user;
    /* further interaction */
    bool hovered;                                             /* pointer is over the widget */
    bool (*on_mouse)(fp_widget *self, const fp_event *ev);   /* any pointer event; return true if consumed */
    void (*on_destroy)(fp_widget *self);                      /* called before the widget is freed */
    uint64_t key;                                             /* identity for fp_keyed_sync */
    bool keyed;
    struct fp_scope *scope;                                   /* freed together with the widget */

    /* layout extensions */
    int min_w, min_h, max_w, max_h;   /* size limits; 0 = unset, max 0 = unlimited */
    int shrink;                       /* flex-shrink weight on the main axis (0 = never shrinks) */
    bool wrap;                        /* label: word-wrap to the available width */
    bool scrollable;                  /* column container: content scrolls vertically */
    int scroll_y;                     /* current scroll offset in cells */
    int content_h;                    /* scrollable: total height of the content */
    bool absolute, center;            /* positioned at (ax, ay) instead of in the flex flow */
    int ax, ay;

    /* computed by layout */
    fp_rect rect;          /* outer rectangle */
    fp_rect inner;         /* content rectangle (inside border and padding) */

    /* visual skin: gradient background, drop shadow, gradient border */
    fp_color bg_grad;                 /* unset = solid bg only */
    fp_color border_grad;             /* unset = solid border_color */
    int shadow;                       /* 1 = draw a soft drop shadow */
    int pad_glow;                     /* 0..1 emphasis multiplier for focus/hover */
    void *bb_cache;                   /* private braille buffer for data widgets */

    /* kind-specific state */
    union {
        struct { char *text; fp_text_align align; } label;
        struct { char *label; } button;
        struct { char *text; size_t len, cap; size_t cursor; char *placeholder; } input;
        struct { const char **items; int count; int selected; int scroll; } list;
        struct { double value; const char *label; double shown; int has_shown; } progress;
        struct { int style; } spinner;                             /* 0 dots, 1 line, 2 bounce */
        struct { char *label; int checked; } checkbox;
        struct {
            const double *data;
            int n;
            fp_color color;
            double lo, hi;
            double reveal;            /* 0..1 draw-in progress */
        } spark;
        struct {
            double value;
            double shown;             /* eased value */
            char caption[32];
        } gauge;
        struct {
            const double *const *series;
            const int *lengths;
            int nseries;
            double lo, hi;
            double reveal;
        } chart;
    } as;
};

fp_widget *fp_box_new(fp_widget *parent);
fp_widget *fp_label_new(fp_widget *parent, const char *text);
void        fp_label_set(fp_widget *w, const char *text);
fp_widget *fp_button_new(fp_widget *parent, const char *label);
fp_widget *fp_input_new(fp_widget *parent, const char *placeholder);
const char *fp_input_get(fp_widget *w);
void        fp_input_set(fp_widget *w, const char *text);
fp_widget *fp_list_new(fp_widget *parent, const char **items, int count);
void        fp_list_set_items(fp_widget *w, const char **items, int count);
fp_widget *fp_progress_new(fp_widget *parent);
void        fp_progress_set(fp_widget *w, double value);       /* instant */
void        fp_progress_animate(fp_widget *w, double value, int ms);
fp_widget *fp_spinner_new(fp_widget *parent, int style);
fp_widget *fp_checkbox_new(fp_widget *parent, const char *label);
void fp_widget_set_limits(fp_widget *w, int min_w, int min_h, int max_w, int max_h);
void fp_widget_set_shrink(fp_widget *w, int shrink);
void fp_widget_set_wrap(fp_widget *w, bool wrap);
void fp_widget_set_scrollable(fp_widget *w, bool on);
void fp_widget_scroll_by(fp_widget *w, int dy);
void fp_widget_scroll_end(fp_widget *w);          /* jump to the last line */
void fp_widget_set_absolute(fp_widget *w, int x, int y);
void fp_widget_set_centered(fp_widget *w);         /* absolute and centered in its parent */
void fp_widget_set_key(fp_widget *w, uint64_t key);
void fp_widget_on_destroy(fp_widget *w, void (*fn)(fp_widget *self));
void fp_widget_bind_scope(fp_widget *w, fp_scope *s);

/* Tabs: a column whose first row is the tab bar; pages are boxes shown one at a time. */
fp_widget *fp_tabs_new(fp_widget *parent, const char **labels, int count);
fp_widget *fp_tabs_page(fp_widget *tabs, int index);
void        fp_tabs_select(fp_widget *tabs, int index);
int         fp_tabs_selected(const fp_widget *tabs);

/* Table: header row plus selectable rows; columns size to their content. */
fp_widget *fp_table_new(fp_widget *parent, const char **headers, int ncols);
void        fp_table_add_row(fp_widget *t, const char **cells);
void        fp_table_clear(fp_widget *t);
int         fp_table_rows(const fp_widget *t);
int         fp_table_selected(const fp_widget *t);
void        fp_table_select(fp_widget *t, int row);

/* Multi-line text area with soft wrapping. Enter inserts a newline unless
 * fp_textarea_set_submit is on; then Enter calls on_action (Shift+Enter still inserts). */
fp_widget  *fp_textarea_new(fp_widget *parent, const char *placeholder);
const char *fp_textarea_get(const fp_widget *w);
void        fp_textarea_set(fp_widget *w, const char *text);
void        fp_textarea_set_submit(fp_widget *w, bool on);

/* Keyed list reconciliation: reuses children whose key matches, creates the
 * missing ones with make(), removes the rest and reorders to match keys[]. */
typedef fp_widget *(*fp_keyed_make_fn)(fp_widget *parent, int index, void *ctx);
void fp_keyed_sync(fp_widget *parent, const uint64_t *keys, int n, fp_keyed_make_fn make, void *ctx);

fp_widget *fp_custom_new(fp_widget *parent,
                         void (*on_draw)(fp_widget *, fp_canvas *, fp_rect),
                         void (*on_measure)(fp_widget *, int *, int *));

/* Sparkline: a braille area chart of a numeric series. */
fp_widget *fp_sparkline_new(fp_widget *parent);
void       fp_sparkline_set(fp_widget *w, const double *data, int n);
void       fp_sparkline_set_range(fp_widget *w, double lo, double hi);

/* Gauge: a braille arc with a needle and a percentage in the middle. */
fp_widget *fp_gauge_new(fp_widget *parent);
void       fp_gauge_set(fp_widget *w, double value);          /* 0..1, eased */
void       fp_gauge_set_caption(fp_widget *w, const char *caption);

/* Chart: up to FP_CHART_MAX series of braille lines with a grid and labels. */
#define FP_CHART_MAX 4
fp_widget *fp_chart_new(fp_widget *parent);
void       fp_chart_set(fp_widget *w, const double *const *series, const int *lengths, int nseries);
void       fp_chart_set_range(fp_widget *w, double lo, double hi);

/* Skin: gradient background, drop shadow and gradient border. */
void fp_widget_set_bg_gradient(fp_widget *w, fp_color b);
void fp_widget_set_border_gradient(fp_widget *w, fp_color b);
void fp_widget_set_shadow(fp_widget *w, int on);

/* Removes the widget from its parent and frees its whole subtree. */
void fp_widget_destroy(fp_widget *w);

void fp_widget_set_size(fp_widget *w, int width, int height);
void fp_widget_set_grow(fp_widget *w, int grow);
void fp_widget_set_padding(fp_widget *w, int t, int r, int b, int l);
void fp_widget_set_gap(fp_widget *w, int gap);
void fp_widget_set_border(fp_widget *w, fp_border border, fp_color color);
void fp_widget_set_colors(fp_widget *w, fp_color fg, fp_color bg);
void fp_widget_set_visible(fp_widget *w, bool visible);
/* Requests a redraw for widgets whose state lives in on_draw/user. */
void fp_app_request_frame(fp_app *app);
void fp_widget_invalidate(fp_widget *w);
void fp_widget_set_align(fp_widget *w, fp_align align);
void fp_widget_focus(fp_widget *w);

/* ------------------------------------------------------------------------- */
/* Application                                                                */
/* ------------------------------------------------------------------------- */

typedef void (*fp_timer_fn)(void *ctx);

fp_app    *fp_app_new(void);
/* Headless app: no terminal is touched. Use fp_app_step() to drive it. */
fp_app    *fp_app_new_headless(int width, int height);
void       fp_app_free(fp_app *app);

fp_widget *fp_app_root(fp_app *app);     /* a full-screen column box */
fp_widget *fp_app_focused(fp_app *app);
fp_theme  *fp_app_theme(fp_app *app);
void       fp_app_set_theme(fp_app *app, fp_theme t);
void       fp_app_size(fp_app *app, int *w, int *h);
void       fp_app_quit(fp_app *app);

/* Overlay layer: drawn above the root tree and hit-tested first. Children are
 * usually absolute or centered (see fp_widget_set_absolute / _centered). */
fp_widget *fp_app_overlay(fp_app *app);
/* Makes w (a child of the overlay layer) modal: focus stays inside it and the
 * rest of the screen is dimmed. Esc dismisses it unless its on_key handles Esc. */
void       fp_app_set_modal(fp_app *app, fp_widget *w);
fp_widget *fp_app_modal(fp_app *app);
void       fp_app_dismiss_modal(fp_app *app);
/* Shows a transient message in the bottom-right corner; fades out after ms. */
void       fp_app_toast(fp_app *app, const char *text, int ms);
/* Thread-safe: queues fn(app, ctx) to run on the UI thread at the next loop turn. */
bool       fp_app_post(fp_app *app, void (*fn)(fp_app *app, void *ctx), void *ctx);
/* Color depth: 0 = 16 colors, 1 = 256 colors, 2 = truecolor. Default: detected. */
void       fp_app_set_color_depth(fp_app *app, int depth);
int        fp_app_color_depth(const fp_app *app);
double     fp_app_time(fp_app *app);     /* seconds since start (app clock) */
int        fp_app_frames(fp_app *app);   /* frames rendered so far */

/* Global key hook, called after the focused widget and its ancestors declined. */
void fp_app_on_key(fp_app *app, bool (*fn)(fp_app *app, const fp_event *ev, void *ctx), void *ctx);

int  fp_timer_every(fp_app *app, int ms, fp_timer_fn fn, void *ctx);
int  fp_timer_after(fp_app *app, int ms, fp_timer_fn fn, void *ctx);
void fp_timer_cancel(fp_app *app, int id);

/* Interactive loop: blocks until fp_app_quit(). Returns 0 on success. */
int fp_app_run(fp_app *app);
/* Headless: advance the clock by dt_ms, deliver an optional event (may be NULL),
 * then lay out and draw one frame into the back buffer. */
void fp_app_step(fp_app *app, int dt_ms, const fp_event *ev);
/* Character at a cell of the last rendered frame. */
uint32_t fp_app_cell(fp_app *app, int x, int y, fp_style *st);
/* Renders the last frame as plain text (rows separated by '\n'). Caller frees. */
char *fp_app_dump_text(fp_app *app);

/* Helper to build events in code (tests, automation). */
fp_event fp_ev_key(int key, uint32_t cp, int mods);
fp_event fp_ev_char(uint32_t cp);
fp_event fp_ev_mouse(int x, int y, int button, int pressed);
fp_event fp_ev_paste(uint32_t cp);      /* one pasted code point (FP_MOD_PASTE) */
fp_event fp_ev_mouse_move(int x, int y, int button);  /* motion: button -1 for hover */
fp_event fp_ev_focus(bool gained);

/* ------------------------------------------------------------------------- */
/* Scoped ownership: signals and effects created while a scope is entered are  */
/* freed when the scope is freed (or when a bound widget is destroyed).        */
/* ------------------------------------------------------------------------- */

fp_scope *fp_scope_new(void);
void       fp_scope_enter(fp_scope *s);   /* nests; pair with fp_scope_leave */
void       fp_scope_leave(void);
void       fp_scope_free(fp_scope *s);

/* ------------------------------------------------------------------------- */
/* Spring physics and timelines                                              */
/* ------------------------------------------------------------------------- */

/* Springs *target toward `to` with a damped harmonic oscillator. Settles and
 * snaps exactly when the motion is below perceptible. */
void fp_spring(double *target, double to, double stiffness, double damping);

typedef struct fp_timeline fp_timeline;
fp_timeline *fp_timeline_new(void);
/* then: starts after everything added so far; with: starts with the previous entry. */
void fp_timeline_then(fp_timeline *tl, double *target, double from, double to, int ms, fp_ease e);
void fp_timeline_with(fp_timeline *tl, double *target, double from, double to, int ms, fp_ease e);
void fp_timeline_wait(fp_timeline *tl, int ms);
/* Schedules every entry on the animation clock. Targets must outlive the tweens. */
void fp_timeline_play(fp_timeline *tl);
double fp_timeline_duration(const fp_timeline *tl);
void fp_timeline_free(fp_timeline *tl);

/* Perceptual blend in OKLab (smoother gradients than sRGB lerp). */
fp_color fp_color_lerp_oklab(fp_color a, fp_color b, double t);

#ifdef __cplusplus
}
#endif

#endif /* FELPA_H */
