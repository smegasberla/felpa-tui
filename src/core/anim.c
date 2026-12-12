/* Tweening engine. Tweens are advanced once per frame by the app loop. */
#include "internal.h"
#include <math.h>

typedef enum { TW_DOUBLE, TW_COLOR, TW_SIGNAL, TW_SPRING } tw_kind;

typedef struct {
    int used;
    tw_kind kind;
    void *target;
    double from, to, elapsed, dur;
    fp_color cfrom, cto;
    fp_ease ease;
    void (*done)(void *ctx);
    void *ctx;
    double delay;         /* ms before the tween starts (timelines) */
    double vel;           /* spring: velocity */
    double stiff, damp;   /* spring: stiffness and damping */
} tween;

static tween *g_tw = NULL;
static int g_ntw = 0, g_captw = 0;

double fp_ease_apply(fp_ease e, double t) {
    t = FP_CLAMP(t, 0.0, 1.0);
    switch (e) {
    case FP_EASE_LINEAR:        return t;
    case FP_EASE_IN_QUAD:       return t * t;
    case FP_EASE_IN_OUT_CUBIC:  return t < 0.5 ? 4 * t * t * t
                                               : 1 - pow(-2 * t + 2, 3) / 2;
    case FP_EASE_OUT_CUBIC:     return 1 - pow(1 - t, 3);
    case FP_EASE_OUT_BACK: {
        const double c1 = 1.70158, c3 = c1 + 1;
        return 1 + c3 * pow(t - 1, 3) + c1 * pow(t - 1, 2);
    }
    case FP_EASE_OUT_ELASTIC: {
        const double c4 = (2 * 3.14159265358979323846) / 3;
        if (t <= 0) return 0;
        if (t >= 1) return 1;
        return pow(2, -10 * t) * sin((t * 10 - 0.75) * c4) + 1;
    }
    case FP_EASE_OUT_EXPO:      return t >= 1 ? 1 : 1 - pow(2, -10 * t);
    }
    return t;
}

static tween *tween_slot(const void *target, tw_kind kind) {
    /* Replace an existing tween on the same target and kind. */
    for (int i = 0; i < g_ntw; i++)
        if (g_tw[i].used && g_tw[i].target == target && g_tw[i].kind == kind)
            return &g_tw[i];
    for (int i = 0; i < g_ntw; i++)
        if (!g_tw[i].used) return &g_tw[i];
    if (g_ntw == g_captw) {
        int nc = g_captw ? g_captw * 2 : 32;
        tween *n = (tween *)realloc(g_tw, sizeof(tween) * (size_t)nc);
        if (!n) abort();
        g_tw = n;
        g_captw = nc;
    }
    memset(&g_tw[g_ntw], 0, sizeof(tween));
    return &g_tw[g_ntw++];
}

static void tween_start_delayed(double *target, double from, double to, int ms, fp_ease e,
                                void (*done)(void *ctx), void *ctx, double delay) {
    tween *t = tween_slot(target, TW_DOUBLE);
    t->used = 1;
    t->kind = TW_DOUBLE;
    t->target = target;
    t->from = from;
    t->to = to;
    t->elapsed = 0;
    t->dur = ms > 0 ? ms : 0;
    t->ease = e;
    t->done = done;
    t->ctx = ctx;
    t->delay = delay > 0 ? delay : 0;
    fp__redraw_flag = 1;
}

void fp_tween_from(double *target, double from, double to, int ms, fp_ease e,
                   void (*done)(void *ctx), void *ctx) {
    tween_start_delayed(target, from, to, ms, e, done, ctx, 0);
}

/* ---- springs ------------------------------------------------------------- */

void fp_spring(double *target, double to, double stiffness, double damping) {
    tween *t = tween_slot(target, TW_SPRING);
    bool fresh = !(t->used && t->kind == TW_SPRING);
    t->used = 1;
    t->kind = TW_SPRING;
    t->target = target;
    t->to = to;
    t->stiff = stiffness > 0 ? stiffness : 1;
    t->damp = damping >= 0 ? damping : 0;
    if (fresh) {
        t->vel = 0;
        t->done = NULL;
        t->ctx = NULL;
        t->delay = 0;
    }
    fp__redraw_flag = 1;
}

/* Semi-implicit Euler with fixed sub-steps so stiff springs stay stable. */
static int spring_step(tween *t, double dt_ms) {
    double remaining = dt_ms / 1000.0;
    const double h = 1.0 / 240.0;
    int steps = 0;
    double x = *(double *)t->target;
    while (remaining > 0 && steps < 64) {
        double dt = remaining < h ? remaining : h;
        double a = -t->stiff * (x - t->to) - t->damp * t->vel;
        t->vel += a * dt;
        x += t->vel * dt;
        remaining -= dt;
        steps++;
    }
    if (fabs(x - t->to) < 1e-4 && fabs(t->vel) < 1e-3) {
        x = t->to;
        t->vel = 0;
        t->used = 0;
    }
    *(double *)t->target = x;
    return t->used;
}

void fp_tween(double *target, double to, int ms, fp_ease e) {
    fp_tween_from(target, *target, to, ms, e, NULL, NULL);
}

void fp_tween_color(fp_color *target, fp_color to, int ms, fp_ease e) {
    tween *t = tween_slot(target, TW_COLOR);
    t->used = 1;
    t->kind = TW_COLOR;
    t->target = target;
    t->cfrom = *target;
    t->cto = to;
    t->elapsed = 0;
    t->dur = ms > 0 ? ms : 0;
    t->ease = e;
    t->done = NULL;
    t->ctx = NULL;
    fp__redraw_flag = 1;
}

void fp_tween_signal(fp_signal *s, double to, int ms, fp_ease e) {
    tween *t = tween_slot(s, TW_SIGNAL);
    t->used = 1;
    t->kind = TW_SIGNAL;
    t->target = s;
    t->from = fp_signal_get(s);
    t->to = to;
    t->elapsed = 0;
    t->dur = ms > 0 ? ms : 0;
    t->ease = e;
    t->done = NULL;
    t->ctx = NULL;
    fp__redraw_flag = 1;
}

void fp_tween_cancel(const void *target) {
    for (int i = 0; i < g_ntw; i++)
        if (g_tw[i].used && g_tw[i].target == target) g_tw[i].used = 0;
}

int fp_tween_active(void) {
    for (int i = 0; i < g_ntw; i++)
        if (g_tw[i].used) return 1;
    return 0;
}

static void apply_value(tween *t, double p) {
    switch (t->kind) {
    case TW_DOUBLE:
        *(double *)t->target = t->from + (t->to - t->from) * p;
        break;
    case TW_COLOR:
        *(fp_color *)t->target = fp_color_lerp(t->cfrom, t->cto, p);
        break;
    case TW_SIGNAL:
        fp_signal_set((fp_signal *)t->target, t->from + (t->to - t->from) * p);
        break;
    case TW_SPRING:                       /* integrated in fp__anim_tick */
        break;
    }
}

int fp__anim_tick(double dt_ms) {
    /* Pass 1: advance and apply. Completion callbacks are collected and run
     * afterwards, because they may start new tweens and reallocate g_tw. */
    int active = 0;
    int ndone = 0;
    void (*done_fn[64])(void *);
    void *done_ctx[64];
    for (int i = 0; i < g_ntw; i++) {
        if (!g_tw[i].used) continue;
        if (g_tw[i].kind == TW_SPRING) {
            fp__redraw_flag = 1;
            if (spring_step(&g_tw[i], dt_ms)) active++;
            continue;
        }
        if (g_tw[i].delay > 0) {          /* scheduled tween not started yet */
            if (g_tw[i].delay > dt_ms) {
                g_tw[i].delay -= dt_ms;
                active++;
                continue;
            }
            /* It starts part-way through this frame: count only the time after its start. */
            g_tw[i].elapsed = -g_tw[i].delay;
            g_tw[i].delay = 0;
        }
        /* Work on a snapshot: applying a signal tween runs effects, which may
         * start new tweens and reallocate g_tw. */
        tween cur = g_tw[i];
        cur.elapsed += dt_ms;
        g_tw[i].elapsed = cur.elapsed;
        double p = cur.dur <= 0 ? 1.0 : FP_CLAMP(cur.elapsed / cur.dur, 0.0, 1.0);
        fp__redraw_flag = 1;
        if (p >= 1.0) {
            g_tw[i].used = 0;
            if (cur.done && ndone < 64) {
                done_fn[ndone] = cur.done;
                done_ctx[ndone] = cur.ctx;
                ndone++;
            }
        } else {
            active++;
        }
        /* Completed tweens land exactly on the target value. */
        apply_value(&cur, p >= 1.0 ? 1.0 : fp_ease_apply(cur.ease, p));
    }
    for (int i = 0; i < ndone; i++) done_fn[i](done_ctx[i]);
    return active;
}

/* ---- timelines ----------------------------------------------------------- */

typedef struct {
    double *target;
    double from, to;
    int ms;
    fp_ease ease;
    double at;          /* start, in ms from the timeline start */
} tl_entry;

struct fp_timeline {
    tl_entry *items;
    int n, cap;
    double cursor;      /* where the next `then` starts */
    double last_start;  /* start of the most recent entry (for `with`) */
    double end;         /* end of the longest entry */
};

fp_timeline *fp_timeline_new(void) { return (fp_timeline *)calloc(1, sizeof(fp_timeline)); }

static void tl_push(fp_timeline *tl, double *target, double from, double to, int ms, fp_ease e, double at) {
    if (!tl) return;
    if (tl->n == tl->cap) {
        int nc = tl->cap ? tl->cap * 2 : 8;
        tl_entry *ni = (tl_entry *)realloc(tl->items, sizeof(tl_entry) * (size_t)nc);
        if (!ni) abort();
        tl->items = ni;
        tl->cap = nc;
    }
    tl_entry en = {target, from, to, ms, e, at};
    tl->items[tl->n++] = en;
    double end = at + (ms > 0 ? ms : 0);
    if (end > tl->end) tl->end = end;
}

void fp_timeline_then(fp_timeline *tl, double *target, double from, double to, int ms, fp_ease e) {
    if (!tl) return;
    tl->last_start = tl->cursor;
    tl_push(tl, target, from, to, ms, e, tl->cursor);
    tl->cursor += ms > 0 ? ms : 0;
}

void fp_timeline_with(fp_timeline *tl, double *target, double from, double to, int ms, fp_ease e) {
    if (!tl) return;
    tl_push(tl, target, from, to, ms, e, tl->last_start);
    double end = tl->last_start + (ms > 0 ? ms : 0);
    if (end > tl->cursor) tl->cursor = end;
}

void fp_timeline_wait(fp_timeline *tl, int ms) {
    if (!tl) return;
    tl->cursor += ms > 0 ? ms : 0;
    if (tl->cursor > tl->end) tl->end = tl->cursor;
}

void fp_timeline_play(fp_timeline *tl) {
    if (!tl) return;
    for (int i = 0; i < tl->n; i++) {
        tl_entry *en = &tl->items[i];
        tween_start_delayed(en->target, en->from, en->to, en->ms, en->ease, NULL, NULL, en->at);
    }
}

double fp_timeline_duration(const fp_timeline *tl) { return tl ? tl->end : 0; }

void fp_timeline_free(fp_timeline *tl) {
    if (!tl) return;
    free(tl->items);
    free(tl);
}
