/* felpa showcase: a small dashboard exercising reactive state, animation,
 * focus transitions, mouse and keyboard input, timers and themes.
 *
 *   Tab / Shift+Tab  move focus          1 2 3   jump to a page
 *   Arrow keys       navigate lists      Enter   press / select
 *   Mouse            click and scroll    Ctrl+Q  quit
 */
#include "felpa/felpa.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NPAGES 3
#define MAX_TASKS 64

static const char *k_page_names[NPAGES] = {"Dashboard", "Tasks", "Settings"};
static const char *k_side_items[NPAGES] = {"  Dashboard", "  Tasks", "  Settings"};

static fp_app *g_app;
static fp_signal *g_page;        /* active page index */
static fp_signal *g_count;       /* the counter value */
static fp_signal *g_uptime;      /* seconds since start */
static fp_signal *g_double;      /* computed: count * 2 */

static fp_widget *g_main, *g_nav;
static fp_widget *g_pages[NPAGES];
static fp_widget *g_bars[3];
static fp_widget *g_count_label, *g_clock, *g_footer, *g_task_list, *g_task_input;
static fp_widget *g_theme_box;
static const char *g_tasks[MAX_TASKS];
static int g_ntasks = 0;
static unsigned g_rng = 2026;
static int g_timer_load = 0, g_timer_clock = 0;
static fp_effect *e1, *e2, *e3;

static double rnd01(void) {
    g_rng = g_rng * 1103515245u + 12345u;
    return ((g_rng >> 8) & 0xFFFF) / 65535.0;
}

/* ---- reactive bindings ---------------------------------------------------- */

static double compute_double(void *ctx) {
    (void)ctx;
    return fp_signal_get(g_count) * 2;
}

static void count_label_effect(void *ctx) {
    (void)ctx;
    char buf[96];
    snprintf(buf, sizeof buf, "Count  %d    (x2 = %d)",
             (int)fp_signal_get(g_count), (int)fp_signal_get(g_double));
    fp_label_set(g_count_label, buf);
}

static void clock_effect(void *ctx) {
    (void)ctx;
    int s = (int)fp_signal_get(g_uptime);
    char buf[32];
    snprintf(buf, sizeof buf, "uptime %02d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    fp_label_set(g_clock, buf);
}

/* Shows the active page and cross-fades it in. */
static void page_effect(void *ctx) {
    (void)ctx;
    int p = (int)fp_signal_get(g_page);
    for (int i = 0; i < NPAGES; i++) {
        fp_widget *w = g_pages[i];
        if (i == p) {
            if (!w->visible) {
                w->visible = 1;
                w->alpha = 0.0;
            }
            fp_tween(&w->alpha, 1.0, 260, FP_EASE_OUT_CUBIC);
        } else if (w->visible) {
            fp_widget_set_visible(w, false);
        }
    }
    g_main->title = k_page_names[p];
    g_nav->as.list.selected = p;          /* keep the sidebar in sync */
    fp_widget_set_border(g_main, FP_BORDER_ROUNDED, FP_NOCOLOR);   /* requests a redraw */
}

/* ---- timers ---------------------------------------------------------------- */

static void on_load_tick(void *ctx) {
    (void)ctx;
    for (int i = 0; i < 3; i++) {
        double target = 0.25 + 0.7 * rnd01();
        fp_progress_animate(g_bars[i], target, 700);
    }
}

static void on_clock_tick(void *ctx) {
    (void)ctx;
    fp_signal_set(g_uptime, fp_signal_get(g_uptime) + 1);
}

/* ---- actions --------------------------------------------------------------- */

static void on_side_change(fp_widget *w) {
    fp_signal_set(g_page, (double)w->as.list.selected);
}

static void on_minus(fp_widget *w) { (void)w; fp_signal_set(g_count, fp_signal_get(g_count) - 1); }
static void on_plus(fp_widget *w) { (void)w; fp_signal_set(g_count, fp_signal_get(g_count) + 1); }
static void on_reset(fp_widget *w) { (void)w; fp_signal_set(g_count, 0); }

static void add_task_from_input(void) {
    const char *text = fp_input_get(g_task_input);
    if (!text[0] || g_ntasks >= MAX_TASKS) return;
    size_t n = strlen(text);
    char *copy = (char *)malloc(n + 1);
    if (!copy) return;
    memcpy(copy, text, n + 1);
    g_tasks[g_ntasks++] = copy;
    fp_list_set_items(g_task_list, g_tasks, g_ntasks);
    fp_input_set(g_task_input, "");
    fp_widget_focus(g_task_list);
}

static void on_add_task(fp_widget *w) { (void)w; add_task_from_input(); }
static void on_input_submit(fp_widget *w) { (void)w; add_task_from_input(); }

static void on_theme_toggle(fp_widget *w) {
    fp_theme t = w->as.checkbox.checked ? fp_theme_light() : fp_theme_dark();
    fp_app_set_theme(g_app, t);
}

static bool global_keys(fp_app *app, const fp_event *ev, void *ctx) {
    (void)app; (void)ctx;
    if (ev->key == FP_KEY_CHAR && !ev->mods && ev->cp >= '1' && ev->cp <= '3') {
        fp_signal_set(g_page, (double)(ev->cp - '1'));
        return true;
    }
    return false;
}

/* ---- construction ---------------------------------------------------------- */

static fp_widget *section(fp_widget *parent, const char *title) {
    fp_widget *box = fp_box_new(parent);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_NOCOLOR);
    box->title = title;
    box->dir = FP_COL;
    fp_widget_set_padding(box, 0, 1, 0, 1);
    box->grow = 1;
    return box;
}

static fp_widget *metric_row(fp_widget *parent, const char *name, fp_widget **bar_out) {
    fp_widget *row = fp_box_new(parent);
    row->dir = FP_ROW;
    row->height = 1;
    fp_widget *label = fp_label_new(row, name);
    label->width = 9;
    fp_widget *bar = fp_progress_new(row);
    bar->grow = 1;
    *bar_out = bar;
    return row;
}

static void build_dashboard(fp_widget *page) {
    fp_widget *head = fp_label_new(page, "System");
    head->attrs = FP_BOLD;
    fp_widget_set_colors(head, FP_NOCOLOR, FP_NOCOLOR);
    fp_widget_set_gap(page, 1);
    metric_row(page, "CPU", &g_bars[0]);
    metric_row(page, "Memory", &g_bars[1]);
    metric_row(page, "Network", &g_bars[2]);

    fp_widget *controls = fp_box_new(page);
    controls->dir = FP_ROW;
    controls->height = 3;
    controls->gap = 2;
    fp_widget *minus = fp_button_new(controls, "  -  ");
    minus->on_action = on_minus;
    g_count_label = fp_label_new(controls, "");
    g_count_label->grow = 1;
    g_count_label->height = 1;
    g_count_label->as.label.align = FP_TEXT_CENTER;
    fp_widget *plus = fp_button_new(controls, "  +  ");
    plus->on_action = on_plus;
    fp_widget *reset = fp_button_new(controls, " reset ");
    reset->on_action = on_reset;

    fp_widget *spin = fp_box_new(page);
    spin->dir = FP_ROW;
    spin->height = 1;
    spin->gap = 1;
    fp_spinner_new(spin, 0)->width = 1;
    fp_label_new(spin, "syncing with the cloud...");
}

static void build_tasks(fp_widget *page) {
    fp_widget *row = fp_box_new(page);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 1;
    g_task_input = fp_input_new(row, "What needs doing?");
    g_task_input->grow = 1;
    g_task_input->on_action = on_input_submit;
    fp_widget *add = fp_button_new(row, " Add ");
    add->on_action = on_add_task;

    g_task_list = fp_list_new(page, g_tasks, 0);
    g_task_list->grow = 1;
    g_tasks[g_ntasks++] = "Read the felpa docs";
    g_tasks[g_ntasks++] = "Ship the release";
    fp_list_set_items(g_task_list, g_tasks, g_ntasks);
}

static void build_settings(fp_widget *page) {
    fp_widget *note = fp_label_new(page,
        "Everything here is plain C11: signals, effects,\n"
        "tweens and widgets, rendered with a minimal diff.\n"
        "Toggle the theme to watch colours transition.");
    note->height = 3;
    g_theme_box = fp_checkbox_new(page, "Light theme");
    g_theme_box->on_action = on_theme_toggle;
    fp_widget *about = fp_label_new(page, "felpa 1.0  -  MIT license");
    about->attrs = FP_DIM;
    (void)about;
}

int main(void) {
    g_app = fp_app_new();
    if (!g_app) return 1;
    fp_widget *root = fp_app_root(g_app);

    g_page = fp_signal_new(0);
    g_count = fp_signal_new(0);
    g_uptime = fp_signal_new(0);
    g_double = fp_computed(compute_double, NULL);

    /* header */
    fp_widget *header = fp_box_new(root);
    header->dir = FP_ROW;
    header->height = 3;
    header->gap = 2;
    fp_widget_set_border(header, FP_BORDER_ROUNDED, FP_NOCOLOR);
    fp_widget_set_padding(header, 0, 1, 0, 1);
    fp_widget *title = fp_label_new(header, "* felpa");
    title->grow = 1;
    title->attrs = FP_BOLD;
    fp_widget_set_colors(title, FP_RGB(0x7a, 0xa2, 0xf7), FP_NOCOLOR);
    g_clock = fp_label_new(header, "");
    g_clock->width = 24;
    g_clock->as.label.align = FP_TEXT_RIGHT;

    /* body */
    fp_widget *body = fp_box_new(root);
    body->dir = FP_ROW;
    body->grow = 1;
    body->gap = 1;
    fp_widget_set_padding(body, 1, 1, 0, 1);

    fp_widget *side = section(body, "Pages");
    side->grow = 0;
    side->width = 20;
    fp_widget *nav = fp_list_new(side, k_side_items, NPAGES);
    nav->grow = 1;
    nav->border = FP_BORDER_NONE;         /* the section already has a frame */
    nav->on_change = on_side_change;
    g_nav = nav;

    g_main = section(body, k_page_names[0]);
    g_main->grow = 1;
    for (int i = 0; i < NPAGES; i++) {
        g_pages[i] = fp_box_new(g_main);
        g_pages[i]->dir = FP_COL;
        g_pages[i]->grow = 1;
        g_pages[i]->gap = 1;
        fp_widget_set_padding(g_pages[i], 1, 1, 1, 1);
        g_pages[i]->visible = (i == 0);
        g_pages[i]->alpha = 0.0;          /* faded in by page_effect */
    }
    build_dashboard(g_pages[0]);
    build_tasks(g_pages[1]);
    build_settings(g_pages[2]);

    /* footer */
    g_footer = fp_label_new(root, "Tab focus  1-3 pages  Enter select  Ctrl+Q quit");
    g_footer->height = 1;
    g_footer->as.label.align = FP_TEXT_CENTER;
    fp_widget_set_colors(g_footer, FP_RGB(0x7c, 0x84, 0x98), FP_NOCOLOR);

    /* bindings: effects re-run whenever the signals they read change */
    e1 = fp_effect_new(count_label_effect, NULL);
    e2 = fp_effect_new(clock_effect, NULL);
    e3 = fp_effect_new(page_effect, NULL);

    /* initial values */
    for (int i = 0; i < 3; i++) fp_progress_set(g_bars[i], 0.1 + 0.2 * i);
    g_timer_load = fp_timer_every(g_app, 900, on_load_tick, NULL);
    g_timer_clock = fp_timer_every(g_app, 1000, on_clock_tick, NULL);
    on_load_tick(NULL);

    fp_app_on_key(g_app, global_keys, NULL);
    fp_widget_focus(nav);

    int rc = fp_app_run(g_app);
    if (rc != 0) fprintf(stderr, "demo: needs an interactive terminal\n");

    fp_app_free(g_app);
    fp_effect_free(e1);
    fp_effect_free(e2);
    fp_effect_free(e3);
    for (int i = 2; i < g_ntasks; i++) free((void *)g_tasks[i]);   /* user-added tasks */
    fp_signal_free(g_double);
    fp_signal_free(g_page);
    fp_signal_free(g_count);
    fp_signal_free(g_uptime);
    return rc == 0 ? 0 : 1;
}
