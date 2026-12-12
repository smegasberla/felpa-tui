/* Reactive primitives: signals, effects with automatic dependency tracking,
 * computed signals and batching. Single-threaded by design (UI thread only). */
#include "internal.h"

int fp__redraw_flag = 0;

struct fp_signal {
    double value;
    fp_effect **subs;
    int nsubs, capsubs;
    fp_effect *owner;     /* effect backing a computed signal */
    void *owner_ctx;      /* its heap context, freed with the signal */
    fp_scope *scope;     /* owning scope, if created inside one */
};

struct fp_effect {
    fp_effect_fn fn;
    void *ctx;
    fp_signal **deps;
    int ndeps, capdeps;
    int queued, running, disposed;
    fp_scope *scope;
};

/* A scope remembers the signals and effects created while it was entered. */
typedef struct { void *p; int kind; } scope_item;   /* kind 1 = signal, 2 = effect */

struct fp_scope {
    scope_item *items;
    int n, cap;
};

#define FP_MAX_SCOPE_DEPTH 32
static fp_scope *g_scopes[FP_MAX_SCOPE_DEPTH];
static int g_nscopes = 0;
static int g_no_track = 0;   /* >0 while creating internal helpers (computed owners) */

static void scope_add(fp_scope *s, void *p, int kind) {
    if (s->n == s->cap) {
        int nc = s->cap ? s->cap * 2 : 8;
        void *na = realloc(s->items, sizeof(*s->items) * (size_t)nc);
        if (!na) abort();
        s->items = na;
        s->cap = nc;
    }
    s->items[s->n].p = p;
    s->items[s->n].kind = kind;
    s->n++;
}

static fp_scope *current_scope(void) {
    return (g_nscopes > 0 && !g_no_track) ? g_scopes[g_nscopes - 1] : NULL;
}

static void scope_untrack(fp_scope *s, void *p) {
    if (!s) return;
    for (int i = 0; i < s->n; i++) {
        if (s->items[i].p == p) {
            s->items[i] = s->items[--s->n];
            return;
        }
    }
}

fp_scope *fp_scope_new(void) { return (fp_scope *)calloc(1, sizeof(fp_scope)); }

void fp_scope_enter(fp_scope *s) {
    if (s && g_nscopes < FP_MAX_SCOPE_DEPTH) g_scopes[g_nscopes++] = s;
}

void fp_scope_leave(void) {
    if (g_nscopes > 0) g_nscopes--;
}

void fp_scope_free(fp_scope *s) {
    if (!s) return;
    /* Remove s from the enter stack if it is still entered. */
    for (int i = 0; i < g_nscopes; i++) {
        if (g_scopes[i] == s) {
            for (int j = i; j + 1 < g_nscopes; j++) g_scopes[j] = g_scopes[j + 1];
            g_nscopes--;
            break;
        }
    }
    /* Detach the list first: freeing an item untracks it from s. */
    scope_item *items = s->items;
    int n = s->n;
    s->items = NULL;
    s->n = 0;
    s->cap = 0;
    for (int i = 0; i < n; i++) {
        if (items[i].kind == 1) fp_signal_free((fp_signal *)items[i].p);
        else fp_effect_free((fp_effect *)items[i].p);
    }
    free(items);
    free(s);
}

static fp_effect *g_current = NULL;   /* effect currently collecting dependencies */
static fp_effect **g_queue = NULL;    /* effects waiting for the end of a batch */
static int g_qlen = 0, g_qcap = 0;
static int g_batch = 0;
static int g_depth = 0;
#define FP_MAX_DEPTH 200

static void array_push(void **arr, int *n, int *cap, void *item) {
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 4;
        void **na = (void **)realloc(*arr, sizeof(void *) * (size_t)nc);
        if (!na) abort();
        *arr = na;
        *cap = nc;
    }
    ((void **)*arr)[(*n)++] = item;
}

static void sub_remove(fp_signal *s, fp_effect *e) {
    for (int i = 0; i < s->nsubs; i++) {
        if (s->subs[i] == e) {
            s->subs[i] = s->subs[--s->nsubs];
            return;
        }
    }
}

static void effect_detach(fp_effect *e) {
    for (int i = 0; i < e->ndeps; i++) sub_remove(e->deps[i], e);
    e->ndeps = 0;
}

static void effect_add_dep(fp_effect *e, fp_signal *s) {
    for (int i = 0; i < e->ndeps; i++)
        if (e->deps[i] == s) return;
    array_push((void **)&e->deps, &e->ndeps, &e->capdeps, s);
    array_push((void **)&s->subs, &s->nsubs, &s->capsubs, e);
}

static void effect_run(fp_effect *e) {
    if (e->disposed || e->running) return;
    if (g_depth > FP_MAX_DEPTH) return;   /* guards against runaway cycles */
    e->running = 1;
    effect_detach(e);
    fp_effect *prev = g_current;
    g_current = e;
    g_depth++;
    e->fn(e->ctx);
    g_depth--;
    g_current = prev;
    e->running = 0;
}

static void queue_push(fp_effect *e) {
    if (e->queued) return;
    array_push((void **)&g_queue, &g_qlen, &g_qcap, e);
    e->queued = 1;
}

static void schedule(fp_effect *e) {
    if (e->disposed) return;
    if (g_batch > 0) queue_push(e);
    else effect_run(e);
}

static void flush_queue(void) {
    /* FIFO: pop from the front each time, so effects may safely enqueue or
     * dispose other effects while running. */
    while (g_qlen > 0) {
        fp_effect *e = g_queue[0];
        memmove(g_queue, g_queue + 1, sizeof(fp_effect *) * (size_t)(g_qlen - 1));
        g_qlen--;
        e->queued = 0;
        effect_run(e);
    }
}

/* ---- signals ------------------------------------------------------------- */

fp_signal *fp_signal_new(double initial) {
    fp_signal *s = (fp_signal *)calloc(1, sizeof *s);
    if (s) {
        s->value = initial;
        s->scope = current_scope();
        if (s->scope) scope_add(s->scope, s, 1);
    }
    return s;
}

void fp_signal_free(fp_signal *s) {
    if (!s) return;
    scope_untrack(s->scope, s);
    /* Detach every subscriber so none keeps a dangling dependency. */
    for (int i = 0; i < s->nsubs; i++) {
        fp_effect *e = s->subs[i];
        for (int j = 0; j < e->ndeps; j++) {
            if (e->deps[j] == s) {
                e->deps[j] = e->deps[--e->ndeps];
                break;
            }
        }
    }
    if (s->owner) {
        fp_effect_free(s->owner);
        free(s->owner_ctx);
    }
    free(s->subs);
    free(s);
}

double fp_signal_get(fp_signal *s) {
    if (g_current) effect_add_dep(g_current, s);
    return s->value;
}

void fp_signal_notify(fp_signal *s) {
    fp__redraw_flag = 1;
    if (s->nsubs == 0) return;
    /* Copy: subscribers may re-subscribe while running. */
    fp_effect **copy = (fp_effect **)malloc(sizeof(fp_effect *) * (size_t)s->nsubs);
    if (!copy) abort();
    int n = s->nsubs;
    memcpy(copy, s->subs, sizeof(fp_effect *) * (size_t)n);
    fp_batch_begin();
    for (int i = 0; i < n; i++) schedule(copy[i]);
    fp_batch_end();
    free(copy);
}

void fp_signal_set(fp_signal *s, double v) {
    if (s->value == v) return;
    s->value = v;
    fp_signal_notify(s);
}

/* ---- effects ------------------------------------------------------------- */

fp_effect *fp_effect_new(fp_effect_fn fn, void *ctx) {
    fp_effect *e = (fp_effect *)calloc(1, sizeof *e);
    if (!e) return NULL;
    e->fn = fn;
    e->ctx = ctx;
    e->scope = current_scope();
    if (e->scope) scope_add(e->scope, e, 2);
    effect_run(e);
    return e;
}

void fp_effect_free(fp_effect *e) {
    if (!e) return;
    scope_untrack(e->scope, e);
    e->disposed = 1;
    for (int i = 0; i < g_qlen; i++) {
        if (g_queue[i] == e) {
            g_queue[i] = g_queue[--g_qlen];
            break;
        }
    }
    effect_detach(e);
    free(e->deps);
    free(e);
}

/* ---- computed ------------------------------------------------------------ */

typedef struct { double (*fn)(void *); void *ctx; fp_signal *out; } computed_box;

static void computed_run(void *p) {
    computed_box *b = (computed_box *)p;
    double v = b->fn(b->ctx);
    if (b->out->value != v) {
        b->out->value = v;
        fp_signal_notify(b->out);
    }
}

fp_signal *fp_computed(double (*fn)(void *ctx), void *ctx) {
    computed_box *b = (computed_box *)calloc(1, sizeof *b);
    fp_signal *out = fp_signal_new(0);
    if (!b || !out) { free(b); fp_signal_free(out); return NULL; }
    b->fn = fn;
    b->ctx = ctx;
    b->out = out;
    out->owner_ctx = b;
    g_no_track++;   /* the owner effect is freed by its signal, never by a scope */
    out->owner = fp_effect_new(computed_run, b);   /* runs once right away */
    g_no_track--;
    return out;
}

/* ---- batching ------------------------------------------------------------ */

void fp_batch_begin(void) { g_batch++; }

void fp_batch_end(void) {
    if (g_batch > 0) g_batch--;
    if (g_batch == 0 && g_qlen > 0) flush_queue();
}
