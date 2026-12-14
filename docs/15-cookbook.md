# Cookbook

Working patterns for common terminal UI tasks. Each recipe is self-contained
enough to adapt. They assume the usual includes:

```c
#include "felpa/felpa.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
```

## 1. Application skeleton with cleanup

```c
typedef struct {
    fp_app *app;
    fp_signal *counter;
    fp_effect *render_counter;
    fp_widget *label;
} app_state;

static void render_counter(void *ctx) {
    app_state *s = (app_state *)ctx;
    char buf[64];
    snprintf(buf, sizeof buf, "%d", (int)fp_signal_get(s->counter));
    fp_label_set(s->label, buf);
}

int main(void) {
    app_state s = {0};
    s.app = fp_app_new();
    if (!s.app) return 1;

    fp_widget *root = fp_app_root(s.app);

    /* header */
    fp_widget *header = fp_box_new(root);
    header->height = 1;
    fp_label_new(header, "felpa app");

    /* body */
    fp_widget *row = fp_box_new(root);
    row->grow = 1;
    row->dir = FP_ROW;

    s.label = fp_label_new(row, "0");
    s.label->grow = 1;
    s.label->as.label.align = FP_TEXT_CENTER;

    /* footer */
    fp_widget *footer = fp_label_new(root, "Tab focus  Ctrl+Q quit");
    footer->height = 1;
    fp_widget_set_colors(footer, fp_app_theme(s.app)->muted, FP_NOCOLOR);

    s.counter = fp_signal_new(0);
    s.render_counter = fp_effect_new(render_counter, &s);

    int rc = fp_app_run(s.app);

    fp_effect_free(s.render_counter);
    fp_signal_free(s.counter);
    fp_app_free(s.app);
    return rc;
}
```

## 2. Increment/decrement with computed total

```c
static fp_signal *count;
static fp_signal *double_count;
static fp_widget *label;

static double compute_double(void *ctx) {
    (void)ctx;
    return fp_signal_get(count) * 2;
}

static void render(void *ctx) {
    (void)ctx;
    char buf[96];
    snprintf(buf, sizeof buf, "%d (double %d)",
             (int)fp_signal_get(count), (int)fp_signal_get(double_count));
    fp_label_set(label, buf);
}

static void inc(fp_widget *w) { (void)w; fp_signal_set(count, fp_signal_get(count) + 1); }
static void dec(fp_widget *w) { (void)w; fp_signal_set(count, fp_signal_get(count) - 1); }

count = fp_signal_new(0);
double_count = fp_computed(compute_double, NULL);
fp_effect_new(render, NULL);
```

## 3. Form with validation

```c
static fp_widget *email_input;
static fp_widget *error_label;

static bool valid_email(const char *s) {
    return strchr(s, '@') != NULL && strchr(s, '.') != NULL;
}

static void on_email_change(fp_widget *w) {
    const char *text = fp_input_get(w);
    if (!text[0]) {
        fp_label_set(error_label, "");
    } else if (!valid_email(text)) {
        fp_label_set(error_label, "Enter a valid email address");
    } else {
        fp_label_set(error_label, "");
    }
}

static void on_submit(fp_widget *w) {
    (void)w;
    const char *text = fp_input_get(email_input);
    if (!valid_email(text)) {
        fp_label_set(error_label, "Cannot submit: invalid email");
        return;
    }
    /* use text */
}

email_input = fp_input_new(root, "you@example.com");
email_input->on_change = on_email_change;
email_input->on_action = on_submit;

error_label = fp_label_new(root, "");
fp_widget_set_colors(error_label, fp_app_theme(app)->danger, FP_NOCOLOR);
```

`on_change` fires on every edit; `on_action` fires on Enter.

## 4. Search/filter a list

List items are not copied, so keep the filtered array and its strings alive.

```c
static const char *all_items[] = {"apple", "apricot", "banana", "cherry"};
static const int all_count = 4;
static const char *filtered[4];
static int filtered_count;
static fp_widget *list;

static void apply_filter(const char *query) {
    filtered_count = 0;
    for (int i = 0; i < all_count; i++) {
        if (!query[0] || strstr(all_items[i], query)) {
            filtered[filtered_count++] = all_items[i];
        }
    }
    fp_list_set_items(list, filtered, filtered_count);
}

static void on_query_change(fp_widget *w) {
    apply_filter(fp_input_get(w));
}

fp_widget *search = fp_input_new(root, "Search");
search->on_change = on_query_change;
list = fp_list_new(root, filtered, 0);
list->grow = 1;
apply_filter("");
```

If the strings are heap-allocated, keep them alive until `fp_list_set_items`
is called with a different array or the list is destroyed.

## 5. Tabs

```c
static const char *labels[] = {"General", "Network", "About"};
fp_widget *tabs = fp_tabs_new(root, labels, 3);
tabs->grow = 1;

fp_widget *general = fp_tabs_page(tabs, 0);
fp_widget *network = fp_tabs_page(tabs, 1);
fp_widget *about = fp_tabs_page(tabs, 2);

fp_label_new(general, "General settings");
fp_label_new(network, "Network settings");
fp_label_new(about, "felpa demo");

tabs->on_change = on_tab_changed;
fp_widget_focus(tabs);
```

Select from code with `fp_tabs_select(tabs, index)`.

## 6. Table with row activation

```c
static fp_widget *table;

static void on_row_changed(fp_widget *w) {
    int row = fp_table_selected(w);
    printf("selected row %d\n", row);
}

static void on_row_activated(fp_widget *w) {
    int row = fp_table_selected(w);
    printf("open row %d\n", row);
}

const char *headers[] = {"Name", "Status"};
table = fp_table_new(root, headers, 2);
table->grow = 1;
table->on_change = on_row_changed;
table->on_action = on_row_activated;

const char *r1[] = {"build", "ok"};
const char *r2[] = {"tests", "running"};
fp_table_add_row(table, r1);
fp_table_add_row(table, r2);
```

Rebuild rows:

```c
fp_table_clear(table);
for (int i = 0; i < n; i++) fp_table_add_row(table, rows[i]);
```

## 7. Modal confirm dialog

```c
static void on_confirm(fp_widget *w) {
    (void)w;
    do_delete();
    fp_app_dismiss_modal(w->app);
}

static void on_cancel(fp_widget *w) {
    fp_app_dismiss_modal(w->app);
}

static void ask_delete(fp_app *app) {
    fp_theme *t = fp_app_theme(app);
    fp_widget *dialog = fp_box_new(fp_app_overlay(app));
    fp_widget_set_size(dialog, 44, 8);
    fp_widget_set_centered(dialog);
    fp_widget_set_border(dialog, FP_BORDER_ROUNDED, t->danger);
    fp_widget_set_padding(dialog, 0, 1, 0, 1);

    fp_label_new(dialog, "Delete this item?");
    fp_label_new(dialog, "This cannot be undone.");

    fp_widget *row = fp_box_new(dialog);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 2;
    fp_button_new(row, " Cancel ")->on_action = on_cancel;
    fp_button_new(row, " Delete ")->on_action = on_confirm;

    fp_app_set_modal(app, dialog);
}
```

Esc also dismisses the modal if no widget handles it.

## 8. Toast notifications

```c
fp_app_toast(app, "Saved", 1200);
fp_app_toast(app, "Copied 3 files", 2000);
```

Toasts fade in, stay, fade out, and destroy themselves.

## 9. Background worker with the post queue

```c
typedef struct {
    fp_app *app;
    fp_widget *status;
    char *path;
} job;

static void job_done(fp_app *app, void *ctx) {
    job *j = (job *)ctx;
    (void)app;
    char buf[256];
    snprintf(buf, sizeof buf, "Loaded %s", j->path);
    fp_label_set(j->status, buf);
    free(j->path);
    free(j);
}

static void fail_done(fp_app *app, void *ctx) {
    job *j = (job *)ctx;
    (void)app;
    fp_label_set(j->status, "Load failed");
    free(j->path);
    free(j);
}

static void *worker(void *arg) {
    job *j = (job *)arg;
    if (load_file(j->path)) {
        if (!fp_app_post(j->app, job_done, j)) { free(j->path); free(j); }
    } else {
        if (!fp_app_post(j->app, fail_done, j)) { free(j->path); free(j); }
    }
    return NULL;
}

/* caller */
job *j = calloc(1, sizeof *j);
j->app = app;
j->status = status_label;
j->path = strdup(path);
pthread_t th;
pthread_create(&th, NULL, worker, j);
pthread_detach(th);
```

Only `fp_app_post` crosses threads. Everything in the callback runs on the UI
thread.

## 10. Animated progress and timer

```c
static fp_widget *bars[3];

static void tick(void *ctx) {
    (void)ctx;
    static int n = 0;
    double next = 0.2 + 0.7 * ((n++ % 10) / 9.0);
    fp_progress_animate(bars[n % 3], next, 600);
}

fp_timer_every(app, 800, tick, NULL);
```

The tween requests frames until it completes.

## 11. Theme toggle

```c
static void on_theme(fp_widget *w) {
    bool light = w->as.checkbox.checked;
    fp_app_set_theme(w->app, light ? fp_theme_light() : fp_theme_dark());
}

fp_widget *box = fp_checkbox_new(settings_page, "Light theme");
box->on_action = on_theme;
```

`on_change` and `on_action` both fire on a toggle; use one to avoid doing the
work twice.

## 12. Keyed dynamic rows

```c
typedef struct {
    uint64_t id;
    char title[64];
} row_data;

typedef struct {
    row_data *rows;
    int count;
} list_model;

static void row_effect(void *ctx) {
    row_data *row = (row_data *)ctx;
    /* find the label via widget user or closure */
}

static fp_widget *make_row(fp_widget *parent, int index, void *ctx) {
    list_model *model = (list_model *)ctx;
    row_data *data = &model->rows[index];

    fp_widget *row = fp_box_new(parent);
    row->dir = FP_ROW;
    row->height = 1;
    row->user = data;

    fp_scope *scope = fp_scope_new();
    fp_widget_bind_scope(row, scope);
    fp_scope_enter(scope);
    fp_label_new(row, data->title);
    fp_scope_leave();

    return row;
}

static void sync_rows(fp_widget *container, list_model *model) {
    uint64_t keys[128];
    for (int i = 0; i < model->count; i++) keys[i] = model->rows[i].id;
    fp_keyed_sync(container, keys, model->count, make_row, model);
}
```

Widgets with matching keys are reused; removed rows are destroyed.

## 13. Scrollable log

```c
fp_widget *log = fp_box_new(root);
fp_widget_set_scrollable(log, true);
log->grow = 1;

static fp_widget *log_box;

void append_log(const char *line) {
    fp_label_new(log_box, line);
    fp_widget_scroll_end(log_box);
}

log_box = log;
```

For a bounded log, destroy the oldest child when you exceed your limit:

```c
if (log_box->nchildren > 500) fp_widget_destroy(log_box->first);
```

Arrow keys, Page Up/Down, Home/End, and the wheel scroll the container when a
descendant has focus; wheel works over the container itself.

## 14. Custom gauge

```c
typedef struct { double value; } gauge;

static void gauge_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    gauge *g = (gauge *)w->user;
    fp_theme *t = fp_app_theme(w->app);
    int filled = (int)(g->value * r.w + 0.5);
    for (int x = 0; x < r.w; x++) {
        fp_color col = x < filled ? t->accent : t->border;
        fp_canvas_put(c, r.x + x, r.y, 0x2588, (fp_style){col, {0}, 0});
    }
    char pct[16];
    snprintf(pct, sizeof pct, "%3.0f%%", g->value * 100);
    fp_canvas_text(c, r.x + r.w - 4, r.y, pct, (fp_style){t->text, {0}, 0}, 4);
}

static void gauge_measure(fp_widget *w, int *cw, int *ch) {
    (void)w;
    *cw = 24;
    *ch = 1;
}

fp_widget *w = fp_custom_new(parent, gauge_draw, gauge_measure);
w->user = &g;   // g must outlive w
```

Animate with `fp_tween(&g.value, target, ms, FP_EASE_OUT_CUBIC)`.

## 15. Global shortcuts and quit confirmation

```c
static bool dirty;

static bool global_keys(fp_app *app, const fp_event *ev, void *ctx) {
    (void)ctx;
    if (ev->type != FP_EV_KEY) return false;

    if (ev->key == FP_KEY_CHAR && (ev->mods & FP_MOD_CTRL) && ev->cp == 'q') {
        if (dirty) {
            ask_save_before_quit(app);   // opens a modal
            return true;                 // consume Ctrl+Q
        }
        return false;                    // let the app quit
    }

    if (ev->key == FP_KEY_F1) {
        show_help(app);
        return true;
    }
    return false;
}

fp_app_on_key(app, global_keys, NULL);
```

Return `false` for Ctrl+Q to let the default quit happen.

## 16. Headless golden frame

```c
static void render_fixture(const char *path) {
    fp_app *app = fp_app_new_headless(40, 10);
    fp_widget *root = fp_app_root(app);
    fp_widget *box = fp_box_new(root);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_NOCOLOR);
    box->grow = 1;
    fp_label_new(box, "Fixture");
    fp_input_new(box, "name");
    fp_button_new(box, "OK");

    fp_app_step(app, 16, NULL);
    char *text = fp_app_dump_text(app);

    FILE *f = fopen(path, "wb");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
    free(text);
    fp_app_free(app);
}
```

Compare the written file in your test harness. This is exactly how
`tests/test_snapshot.c` works.

## 17. Form section and metric row helpers

```c
static fp_widget *section(fp_widget *parent, const char *title) {
    fp_widget *box = fp_box_new(parent);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_NOCOLOR);
    box->title = title;
    box->dir = FP_COL;
    box->grow = 1;
    fp_widget_set_padding(box, 0, 1, 0, 1);
    return box;
}

static fp_widget *metric_row(fp_widget *parent, const char *name,
                             fp_widget **bar_out) {
    fp_widget *row = fp_box_new(parent);
    row->dir = FP_ROW;
    row->height = 1;
    fp_widget *label = fp_label_new(row, name);
    label->width = 10;
    fp_widget *bar = fp_progress_new(row);
    bar->grow = 1;
    *bar_out = bar;
    return row;
}
```

## 18. Toolbar with right-aligned actions

```c
fp_widget *toolbar = fp_box_new(root);
toolbar->dir = FP_ROW;
toolbar->height = 3;
toolbar->gap = 1;
toolbar->align = FP_ALIGN_CENTER;

fp_widget *title = fp_label_new(toolbar, "Files");
title->grow = 1;   // consume the leftover width

fp_button_new(toolbar, " New ")->on_action = on_new;
fp_button_new(toolbar, " Open ")->on_action = on_open;
```

The growing title consumes the leftover width, pushing the buttons to the
right. Alternatively, use a grow spacer box before the actions and leave the
title at its natural width.

## 19. Input submit and clearing

```c
static void on_add(fp_widget *w) {
    const char *text = fp_input_get(w);
    if (!text[0]) return;

    char *copy = strdup(text);
    if (copy) {
        items[count++] = copy;
        fp_list_set_items(list, items, count);
    }
    fp_input_set(w, "");
    fp_widget_focus(list);
}

fp_widget *input = fp_input_new(row, "New item");
input->grow = 1;
input->on_action = on_add;
fp_button_new(row, " Add ")->on_action = on_add;
```

Free `items[i]` when the list is destroyed or the item removed.

## 20. Chat-style prompt with submit mode

```c
static void send_prompt(fp_widget *w) {
    const char *text = fp_textarea_get(w);
    if (!text[0]) return;
    add_message(text);
    fp_textarea_set(w, "");
}

fp_widget *prompt = fp_textarea_new(pane, "Type a message...");
prompt->grow = 1;
prompt->on_action = send_prompt;
fp_textarea_set_submit(prompt, true);
fp_widget_focus(prompt);
```

Enter submits; Shift+Enter inserts a newline.

## 21. Scroll a page from global keys

```c
static fp_widget *page;

static bool keys(fp_app *app, const fp_event *ev, void *ctx) {
    (void)app; (void)ctx;
    if (ev->key == FP_KEY_PGUP) {
        fp_widget_scroll_by(page, -10);
        return true;
    }
    if (ev->key == FP_KEY_PGDN) {
        fp_widget_scroll_by(page, 10);
        return true;
    }
    return false;
}
```

The app already scrolls the nearest scrollable ancestor when a focused widget
does not consume those keys; use a hook only for different step sizes or
targets.

## 22. Per-row scope and cleanup

```c
typedef struct { char *title; int selected; } row_model;

static void row_destroy(fp_widget *w) {
    row_model *m = (row_model *)w->user;
    free(m->title);
    free(m);
    w->user = NULL;
}

fp_widget *make_row(fp_widget *parent, const row_model *src) {
    fp_widget *row = fp_box_new(parent);
    row->dir = FP_ROW;
    row->height = 1;

    row_model *m = calloc(1, sizeof *m);
    m->title = strdup(src->title);
    row->user = m;
    fp_widget_on_destroy(row, row_destroy);

    fp_scope *s = fp_scope_new();
    fp_widget_bind_scope(row, s);
    fp_scope_enter(s);
    fp_signal *selected = fp_signal_new(0);
    fp_effect_new(render_row, row);   // uses row->user and selected
    fp_scope_leave();

    return row;
}
```

The widget frees the scope after the row's `on_destroy`; order your cleanup
accordingly.

## 23. Detect a terminal that cannot run the UI

```c
#include <unistd.h>

if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
    fprintf(stderr, "This program needs an interactive terminal.\n");
    return 1;
}
fp_app *app = fp_app_new();
```

`fp_app_run` also returns -1 in that case, but checking early gives a better
message.

## 24. Rebuild a dynamic list without keyed sync

For simple cases, destroy and recreate children:

```c
while (container->first) fp_widget_destroy(container->first);
for (int i = 0; i < n; i++) fp_label_new(container, items[i]);
```

This loses focus and per-row state. Use `fp_keyed_sync` when rows have state or
focus should survive reordering.

## 25. Debug layout in a headless app

```c
fp_app *app = fp_app_new_headless(60, 20);
/* build tree */
fp_app_step(app, 16, NULL);

printf("root:  %d,%d %dx%d\n", root->rect.x, root->rect.y,
       root->rect.w, root->rect.h);
printf("body:  %d,%d %dx%d inner %dx%d\n",
       body->rect.x, body->rect.y, body->rect.w, body->rect.h,
       body->inner.w, body->inner.h);

char *text = fp_app_dump_text(app);
puts(text);
free(text);
fp_app_free(app);
```

If a widget has zero inner size, check its fixed `width`/`height`, padding,
border, and whether its parent gave it space.

## Common pitfalls in recipes

| Pitfall | Fix |
|---|---|
| Freeing list item strings while the list still points at them | Keep them alive; update with `fp_list_set_items` first |
| Doing work twice on checkbox toggle | Use either `on_change` or `on_action`, not both |
| Modifying the tree inside `on_draw` | Draw only; change state in events/timers/effects |
| Calling `fp_signal_set` from a worker | Use `fp_app_post` |
| Forgetting to free effects before signals | Free effects first |
| Destroying a modal directly | Use `fp_app_dismiss_modal` |
| Expecting a redraw after a direct field write | Use a setter or notify a signal |
| Not cancelling a timer whose `ctx` is a widget | Cancel it in `on_destroy` or before destroying the widget |
