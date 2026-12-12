/* Widget setters for layout, scrolling, positioning and ownership, plus keyed
 * list reconciliation. Built on the public widget fields. */
#include "internal.h"
#include <limits.h>

void fp_widget_set_limits(fp_widget *w, int min_w, int min_h, int max_w, int max_h) {
    w->min_w = min_w; w->min_h = min_h; w->max_w = max_w; w->max_h = max_h;
    fp__redraw_flag = 1;
}
void fp_widget_set_shrink(fp_widget *w, int shrink) { w->shrink = shrink; fp__redraw_flag = 1; }
void fp_widget_set_wrap(fp_widget *w, bool wrap) { w->wrap = wrap; fp__redraw_flag = 1; }

void fp_widget_set_scrollable(fp_widget *w, bool on) {
    w->scrollable = on;
    if (!on) w->scroll_y = 0;
    fp__redraw_flag = 1;
}

void fp_widget_scroll_by(fp_widget *w, int dy) {
    if (!w->scrollable) return;
    w->scroll_y += dy;
    fp__widget_scroll_clamp(w);
    fp__redraw_flag = 1;
}

void fp_widget_scroll_end(fp_widget *w) {
    if (!w->scrollable) return;
    w->scroll_y = INT_MAX / 2;
    fp__widget_scroll_clamp(w);
    fp__redraw_flag = 1;
}

void fp_widget_set_absolute(fp_widget *w, int x, int y) {
    w->absolute = true;
    w->center = false;
    w->ax = x;
    w->ay = y;
    fp__redraw_flag = 1;
}

void fp_widget_set_centered(fp_widget *w) {
    w->absolute = true;
    w->center = true;
    fp__redraw_flag = 1;
}

void fp_widget_set_key(fp_widget *w, uint64_t key) {
    w->key = key;
    w->keyed = true;
}

void fp_widget_on_destroy(fp_widget *w, void (*fn)(fp_widget *self)) { w->on_destroy = fn; }

void fp_widget_bind_scope(fp_widget *w, fp_scope *s) { w->scope = s; }

/* ---- keyed reconciliation ------------------------------------------------ */

static void unlink_child(fp_widget *w) {
    fp_widget *p = w->parent;
    if (!p) return;
    if (w->prev) w->prev->next = w->next; else p->first = w->next;
    if (w->next) w->next->prev = w->prev; else p->last = w->prev;
    w->prev = w->next = NULL;
    p->nchildren--;
}

static void append_child(fp_widget *p, fp_widget *w) {
    w->parent = p;
    w->prev = p->last;
    w->next = NULL;
    if (p->last) p->last->next = w; else p->first = w;
    p->last = w;
    p->nchildren++;
}

void fp_keyed_sync(fp_widget *parent, const uint64_t *keys, int n, fp_keyed_make_fn make, void *ctx) {
    if (!parent || n < 0) return;
    int have = 0;
    for (fp_widget *c = parent->first; c; c = c->next) if (c->keyed) have++;

    fp_widget **pool = (fp_widget **)malloc(sizeof(fp_widget *) * (size_t)(have ? have : 1));
    bool *taken = (bool *)calloc((size_t)(have ? have : 1), sizeof(bool));
    fp_widget **out = (fp_widget **)malloc(sizeof(fp_widget *) * (size_t)(n ? n : 1));
    if (!pool || !taken || !out) { free(pool); free(taken); free(out); return; }

    int k = 0;
    for (fp_widget *c = parent->first; c; c = c->next) if (c->keyed) pool[k++] = c;

    /* 1. match existing children by key */
    for (int i = 0; i < n; i++) {
        out[i] = NULL;
        for (int j = 0; j < have; j++) {
            if (!taken[j] && pool[j]->key == keys[i]) {
                taken[j] = true;
                out[i] = pool[j];
                break;
            }
        }
    }
    /* 2. remove children whose key is gone */
    for (int j = 0; j < have; j++) if (!taken[j]) fp_widget_destroy(pool[j]);

    /* 3. create the missing ones */
    for (int i = 0; i < n; i++) {
        if (out[i]) continue;
        fp_widget *c = make ? make(parent, i, ctx) : NULL;
        if (c) {
            c->key = keys[i];
            c->keyed = true;
        }
        out[i] = c;
    }

    /* 4. reorder: detach every keyed result and append in key order */
    for (int i = 0; i < n; i++) if (out[i]) unlink_child(out[i]);
    for (int i = 0; i < n; i++) if (out[i]) append_child(parent, out[i]);
    fp__redraw_flag = 1;

    free(pool);
    free(taken);
    free(out);
}
