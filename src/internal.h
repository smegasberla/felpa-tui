/* Internal declarations shared by the felpa sources. Not part of the public API. */
#ifndef FELPA_INTERNAL_H
#define FELPA_INTERNAL_H

#include "felpa/felpa.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ---- portable helpers ---------------------------------------------------- */

/* Own strdup: avoids POSIX feature-test macros so the code is strict C11. */
char  *fp__strndup(const char *s, size_t n);
#define fp__strdup(s) fp__strndup((s), strlen(s))

#define FP_MIN(a, b) ((a) < (b) ? (a) : (b))
#define FP_MAX(a, b) ((a) > (b) ? (a) : (b))
#define FP_CLAMP(v, lo, hi) (FP_MAX((lo), FP_MIN((v), (hi))))

fp_rect fp__rect_intersect(fp_rect a, fp_rect b);
bool   fp__rect_contains(fp_rect r, int x, int y);

/* ---- platform layer (one implementation per OS family) ------------------- */

int    fp__plat_init(void);             /* raw mode, alt screen, mouse, returns 0 on success */
void   fp__plat_shutdown(void);         /* restores the terminal; safe to call twice */
int    fp__plat_size(int *w, int *h);
int    fp__plat_write(const char *s, size_t n);
/* Waits up to timeout_ms for input. Returns bytes read (>0), 0 on timeout, <0 on error. */
int    fp__plat_read(uint8_t *buf, size_t cap, int timeout_ms);
/* Returns 1 once after the terminal was resized (or a resize was detected). */
int    fp__plat_take_resize(void);
double fp__plat_now_ms(void);           /* monotonic */
int    fp__plat_is_tty(void);
/* Preferred color depth of the terminal: 1 = truecolor, 0 = 256-color. */
int    fp__plat_truecolor(void);

/* ---- input parsing ------------------------------------------------------- */

typedef struct fp_input {
    uint8_t buf[512];
    size_t  len;
    int     paste;           /* inside a bracketed paste */
} fp_input;

/* Feeds raw bytes; writes decoded events to out (up to max). Returns count. */
int fp__input_feed(fp_input *in, const uint8_t *data, size_t n, fp_event *out, int max);
/* Emits a pending lone ESC key if the input has been idle (call on timeout). */
int fp__input_flush(fp_input *in, fp_event *out, int max);

/* ---- cell buffer & rendering --------------------------------------------- */

typedef struct fp_cell {
    uint32_t cp;
    uint32_t mark;        /* one combining code point (0 = none) */
    uint8_t  width;       /* 1, 2, or 0 for the right half of a wide character */
    uint8_t  attrs;
    fp_color fg, bg;
} fp_cell;

struct fp_buffer {
    int w, h;
    fp_cell *cells;
};

typedef struct fp_buffer fp_buffer;

fp_buffer *fp__buffer_new(int w, int h);
void        fp__buffer_free(fp_buffer *b);
void        fp__buffer_resize(fp_buffer *b, int w, int h);
void        fp__buffer_clear(fp_buffer *b, fp_color bg);
void        fp__buffer_copy(fp_buffer *dst, const fp_buffer *src);
/* Writes the minimal ANSI output that turns `prev` into `cur`.
 * *out is grown as needed (*cap tracks its capacity). Returns the byte length. */
size_t      fp__render_diff(const fp_buffer *prev, const fp_buffer *cur, int truecolor,
                            int force_full, char **out, size_t *cap);

/* Color depth used when emitting SGR: 0 = 16 colors, 1 = 256, 2 = truecolor. */
extern int fp__color_depth;

/* Writes one cell, keeping wide-character pairs consistent. */
void        fp__buffer_put(fp_buffer *b, int x, int y, uint32_t cp, uint8_t width, fp_style st);

/* Drawing surface given to widgets: a buffer plus clip rectangle and opacity. */
struct fp_canvas {
    fp_buffer *buf;
    fp_rect clip;
    double alpha;
};

/* ---- reactive / animation / timers --------------------------------------- */

/* Set by signal writes and animation ticks; the app clears it after drawing. */
extern int fp__redraw_flag;
/* Advances all tweens by dt_ms. Returns the number still running. */
int  fp__anim_tick(double dt_ms);
void fp__timers_run(fp_app *app, double now_ms);

/* ---- generated Unicode width tables (src/core/width_table.c) --------------- */

bool        fp__is_zero_width(uint32_t cp);
bool        fp__is_wide(uint32_t cp);
const char *fp__unicode_version(void);

/* ---- text helpers ------------------------------------------------------- */

/* Splits s into lines no wider than width cells (word wrap, hard break for long
 * words). Returns a malloc'd array of malloc'd strings; *n receives the count. */
char **fp__wrap_text(const char *s, int width, int *n);
void   fp__free_lines(char **lines, int n);
/* Number of code points in s[0..len) that fit in width cells. */
size_t fp__fit_bytes(const char *s, size_t len, int width);

/* ---- scopes -------------------------------------------------------------- */

/* ---- platform threading (post queue and wake-up) -------------------------- */

void fp__plat_lock(void);
void fp__plat_unlock(void);
/* Wakes a blocked fp__plat_read. Safe to call from any thread. */
void fp__plat_wake(void);
/* Terminal feature toggles (bracketed paste, focus events, mouse motion, kitty keys). */
void fp__plat_feature(const char *seq);

/* ---- widget internals ----------------------------------------------------- */

fp_widget *fp__widget_new_root(fp_app *app);
void fp__set_focus(fp_app *app, fp_widget *w);
fp_widget *fp__focus_root(fp_app *app);
void fp__widget_scroll_clamp(fp_widget *w);
void fp__widget_hover(fp_app *app, fp_widget *target);
void fp__retheme_subtree(fp_widget *w, const fp_theme *t);

void fp__widget_layout(fp_widget *w, fp_rect r);
void fp__widget_draw(fp_widget *w, fp_canvas *c);
fp_widget *fp__widget_hit(fp_widget *w, int x, int y);
bool fp__widget_key(fp_widget *w, const fp_event *ev);
void fp__widget_click(fp_widget *w, const fp_event *ev);
void fp__widget_free_subtree(fp_widget *w);
fp_widget *fp__widget_next_focus(fp_widget *root, fp_widget *from, int dir);
void fp__widget_text_natural(fp_widget *w, int *cw, int *ch);
bool fp__widget_needs_frames(fp_widget *w);

/* ---- app ----------------------------------------------------------------- */

typedef struct { void (*fn)(fp_app *, void *); void *ctx; } fp__post_item;

typedef struct fp_timer {
    int id;
    int period_ms;      /* 0 = one-shot */
    double due_ms;
    fp_timer_fn fn;
    void *ctx;
    int used;
} fp_timer;

struct fp_app {
    fp_widget *root;
    fp_widget *focus;
    fp_theme theme;
    fp_buffer *cur;          /* frame being drawn */
    fp_buffer *prev;         /* last frame presented */
    int w, h;
    int headless;
    int running;
    int terminal_active;
    int dirty;               /* a redraw is needed */
    int want_frames;         /* some widget animates every frame (e.g. spinner) */
    int mouse_on;
    int truecolor;
    int frames;
    int first_frame;
    double clock_ms;         /* app clock */
    int quit_requested;
    bool (*on_key)(fp_app *app, const fp_event *ev, void *ctx);
    void *on_key_ctx;
    fp_timer timers[64];
    int next_timer_id;
    fp_input input;
    char *outbuf;
    size_t outcap;
    int esc_pending_ms;      /* ms since a lone ESC was buffered */
    /* layers */
    fp_widget *overlay;      /* full-screen layer above the root */
    fp_widget *toast_layer;  /* column anchored bottom-right inside overlay */
    fp_widget *modal;        /* focus trap and dimming, or NULL */
    fp_widget *hover;        /* widget under the pointer */
    int color_depth;
    int kitty_pushed;        /* kitty keyboard flags were pushed and must be popped */
    int features_on;         /* bracketed paste, focus events, mouse motion enabled */
    fp_widget *modal_return; /* focus to restore when the modal is dismissed */
    /* cross-thread work queue (guarded by fp__plat_lock) */
    fp__post_item posted[64];
    int posted_len;
};

#endif
