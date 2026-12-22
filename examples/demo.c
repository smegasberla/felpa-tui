/* felpa showcase: a live dashboard exercising reactive state, animation,
 * braille data widgets, focus transitions, mouse and keyboard input, timers and
 * themes.
 *
 *   Tab / Shift+Tab  move focus          1 2 3   jump to a page
 *   Arrow keys       navigate lists       Enter   press / select
 *   Mouse            click and scroll     Ctrl+Q  quit
 */
#include "felpa/felpa.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NPAGES 3
#define MAX_TASKS 64
#define HIST 48

static const char *k_page_names[NPAGES] = {"Dashboard", "Tasks", "Settings"};
static const char *k_side_items[NPAGES] = {"  Dashboard", "  Tasks", "  Settings"};

static fp_app *g_app;
static fp_signal *g_page;        /* active page index */
static fp_signal *g_count;       /* the counter value */
static fp_signal *g_uptime;      /* seconds since start */
static fp_signal *g_double;      /* computed: count * 2 */

static fp_widget *g_root, *g_main, *g_nav, *g_header, *g_side, *g_title_label;
static fp_widget *g_pages[NPAGES];
static fp_widget *g_cards[8];
static int g_ncards = 0;
static fp_widget *g_bars[3];
static fp_widget *g_gauges[3];
static fp_widget *g_sparks[3];
static fp_widget *g_chart, *g_side_gauge, *g_side_spark;
static fp_widget *g_count_label, *g_clock, *g_footer, *g_task_list, *g_task_input;
static fp_widget *g_theme_box;
static const char *g_tasks[MAX_TASKS];
static int g_ntasks = 0;
static unsigned g_rng = 2026;
static int g_timer_load = 0, g_timer_clock = 0, g_timer_stream = 0;
static fp_effect *e1, *e2, *e3;

/* Rolling histories for the braille widgets. */
static double g_hist[3][HIST];
static int g_hist_n = 0;
static double g_tp_a[HIST], g_tp_b[HIST];
static const double *g_series[2];
static int g_series_n[2];

static double rnd01(void) {
    g_rng = g_rng * 1103515245u + 12345u;
    return ((g_rng >> 8) & 0xFFFF) / 65535.0;
}

static void push(double *buf, int n, double v) {
    memmove(buf, buf + 1, sizeof(double) * (size_t)(n - 1));
    buf[n - 1] = v;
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

/* Streams new samples into the sparklines, gauges and chart. */
static void on_stream_tick(void *ctx) {
    (void)ctx;
    double next[3];
    next[0] = fmin(1.0, fmax(0.02, g_hist[0][HIST - 1] + (rnd01() - 0.5) * 0.16));
    next[1] = fmin(1.0, fmax(0.02, g_hist[1][HIST - 1] + (rnd01() - 0.5) * 0.09));
    next[2] = fmin(1.0, fmax(0.02, g_hist[2][HIST - 1] + (rnd01() - 0.5) * 0.22));
    for (int i = 0; i < 3; i++) {
        push(g_hist[i], HIST, next[i]);
        fp_sparkline_set(g_sparks[i], g_hist[i], HIST);
        fp_gauge_set(g_gauges[i], next[i]);
    }
    if (g_hist_n < HIST) g_hist_n++;
    push(g_tp_a, HIST, 0.32 + 0.30 * rnd01() + 0.16 * sin(g_uptime ? (double)fp_signal_get(g_uptime) : 0.0));
    push(g_tp_b, HIST, 0.22 + 0.26 * rnd01());
    fp_chart_set(g_chart, g_series, g_series_n, 2);
    if (g_side_spark) fp_sparkline_set(g_side_spark, g_tp_a, HIST);
    if (g_side_gauge) fp_gauge_set(g_side_gauge, g_tp_a[HIST - 1]);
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

/* Repaints the skin from the current theme so both palettes look finished. */
static void restyle(void) {
    fp_theme th = *fp_app_theme(g_app);
    fp_color tint = fp_color_lerp(th.border, th.accent, 0.45);

    fp_widget_set_colors(g_root, th.text, th.bg);
    for (int i = 0; i < NPAGES; i++) fp_widget_set_colors(g_pages[i], th.text, FP_NOCOLOR);

    fp_widget_set_bg_gradient(g_header, fp_color_lerp(th.surface, th.accent, 0.20));
    fp_widget_set_border_gradient(g_header, th.accent2);
    fp_widget_set_colors(g_title_label, th.accent2, FP_NOCOLOR);

    fp_widget_set_colors(g_side, th.text, th.surface);
    fp_widget_set_bg_gradient(g_side, fp_color_lerp(th.surface, th.accent2, 0.10));
    fp_widget_set_border_gradient(g_side, fp_color_lerp(th.accent2, th.surface, 0.35));

    for (int i = 0; i < g_ncards; i++) {
        fp_widget_set_colors(g_cards[i], th.text, th.surface);
        fp_widget_set_bg_gradient(g_cards[i], fp_color_lerp(th.surface, th.accent, 0.09));
        fp_widget_set_border_gradient(g_cards[i], tint);
    }
    fp_widget_set_colors(g_footer, th.muted, FP_NOCOLOR);
    fp_widget_set_colors(g_main, th.text, FP_NOCOLOR);
}

static void on_theme_toggle(fp_widget *w) {
    fp_theme t = w->as.checkbox.checked ? fp_theme_light() : fp_theme_dark();
    fp_app_set_theme(g_app, t);
    restyle();
}

static bool global_keys(fp_app *app, const fp_event *ev, void *ctx) {
    (void)ctx;
    if (ev->key == FP_KEY_CHAR && !ev->mods && ev->cp >= '1' && ev->cp <= '3') {
        fp_signal_set(g_page, (double)(ev->cp - '1'));
        return true;
    }
    if (ev->key == FP_KEY_CHAR && !ev->mods && (ev->cp == 't' || ev->cp == 'T')) {
        bool light = !g_theme_box->as.checkbox.checked;
        g_theme_box->as.checkbox.checked = light;
        fp_app_set_theme(app, light ? fp_theme_light() : fp_theme_dark());
        restyle();
        return true;
    }
    return false;
}

/* ---- construction ---------------------------------------------------------- */

static fp_widget *card(fp_widget *parent, const char *title) {
    fp_widget *box = fp_box_new(parent);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_NOCOLOR);
    box->title = title;
    box->dir = FP_COL;
    box->grow = 1;
    box->pad_glow = 1;
    fp_widget_set_padding(box, 0, 1, 0, 1);
    fp_widget_set_shadow(box, 1);
    if (g_ncards < (int)(sizeof g_cards / sizeof g_cards[0])) g_cards[g_ncards++] = box;
    return box;
}

static fp_widget *metric_row(fp_widget *parent, const char *name, fp_widget **bar_out) {
    fp_widget *row = fp_box_new(parent);
    row->dir = FP_ROW;
    row->height = 1;
    row->gap = 1;
    fp_widget *label = fp_label_new(row, name);
    label->width = 8;
    label->attrs = FP_DIM;
    fp_widget *bar = fp_progress_new(row);
    bar->grow = 1;
    *bar_out = bar;
    return row;
}

static fp_widget *metric_card(fp_widget *parent, const char *title, int idx) {
    fp_widget *box = card(parent, title);
    box->height = 9;
    box->shrink = 2;
    fp_widget *spark = fp_sparkline_new(box);
    spark->height = 3;
    spark->grow = 0;
    spark->shrink = 1;
    fp_sparkline_set_range(spark, 0.0, 1.0);
    g_sparks[idx] = spark;
    fp_widget *gauge = fp_gauge_new(box);
    gauge->grow = 1;
    gauge->min_h = 4;
    fp_gauge_set_caption(gauge, title);
    g_gauges[idx] = gauge;
    return box;
}

static void build_dashboard(fp_widget *page) {
    fp_widget *gauges = fp_box_new(page);
    gauges->dir = FP_ROW;
    gauges->height = 9;
    gauges->gap = 1;
    gauges->shrink = 1;
    metric_card(gauges, "CPU", 0);
    metric_card(gauges, "Memory", 1);
    metric_card(gauges, "Network", 2);

    fp_widget *chart_card = card(page, "Throughput");
    chart_card->min_h = 4;
    chart_card->shrink = 3;
    g_chart = fp_chart_new(chart_card);
    g_chart->grow = 1;
    g_chart->min_h = 4;

    metric_row(page, "CPU", &g_bars[0]);
    metric_row(page, "Memory", &g_bars[1]);
    metric_row(page, "Network", &g_bars[2]);

    fp_widget *controls = fp_box_new(page);
    controls->dir = FP_ROW;
    controls->height = 3;
    controls->gap = 1;
    fp_widget *minus = fp_button_new(controls, "  -  ");
    minus->pad_glow = 1;
    minus->on_action = on_minus;
    g_count_label = fp_label_new(controls, "");
    g_count_label->grow = 1;
    g_count_label->height = 1;
    g_count_label->as.label.align = FP_TEXT_CENTER;
    fp_widget *plus = fp_button_new(controls, "  +  ");
    plus->pad_glow = 1;
    plus->on_action = on_plus;
    fp_widget *reset = fp_button_new(controls, " reset ");
    reset->pad_glow = 1;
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
    add->pad_glow = 1;
    add->on_action = on_add_task;

    fp_widget *list_card = card(page, "Queue");
    g_task_list = fp_list_new(list_card, g_tasks, 0);
    g_task_list->grow = 1;
    g_task_list->border = FP_BORDER_NONE;
    g_tasks[g_ntasks++] = "Read the felpa docs";
    g_tasks[g_ntasks++] = "Ship the release";
    fp_list_set_items(g_task_list, g_tasks, g_ntasks);
}

static void build_settings(fp_widget *page) {
    fp_widget *note_card = card(page, "About");
    note_card->grow = 0;
    note_card->height = 7;
    fp_widget *note = fp_label_new(note_card,
        "Everything here is plain C11: signals, effects, tweens,\n"
        "braille plotting and widgets, rendered with a minimal\n"
        "cell diff. Press t to flip the palette.");
    note->height = 3;
    fp_widget *theme_card = card(page, "Appearance");
    theme_card->grow = 0;
    theme_card->height = 3;
    g_theme_box = fp_checkbox_new(theme_card, " Light theme");
    g_theme_box->on_action = on_theme_toggle;
    fp_widget *about = fp_label_new(page, "felpa 1.0  -  MIT license");
    about->attrs = FP_DIM;
    (void)about;
}

int main(void) {
    g_app = fp_app_new();
    if (!g_app) return 1;
    g_root = fp_app_root(g_app);
    g_root->dir = FP_COL;

    g_page = fp_signal_new(0);
    g_count = fp_signal_new(0);
    g_uptime = fp_signal_new(0);
    g_double = fp_computed(compute_double, NULL);

    /* seed the histories so the braille widgets have something to draw */
    for (int i = 0; i < HIST; i++) {
        g_hist[0][i] = 0.45 + 0.22 * sin(i * 0.31);
        g_hist[1][i] = 0.55 + 0.14 * sin(i * 0.19 + 1.0);
        g_hist[2][i] = 0.35 + 0.24 * sin(i * 0.47 + 2.0);
        g_tp_a[i] = 0.42 + 0.18 * sin(i * 0.24);
        g_tp_b[i] = 0.26 + 0.12 * cos(i * 0.37);
    }
    g_series[0] = g_tp_a;
    g_series[1] = g_tp_b;
    g_series_n[0] = g_series_n[1] = HIST;

    /* header */
    g_header = fp_box_new(g_root);
    g_header->dir = FP_ROW;
    g_header->height = 3;
    g_header->gap = 2;
    fp_widget_set_border(g_header, FP_BORDER_ROUNDED, FP_NOCOLOR);
    fp_widget_set_padding(g_header, 0, 1, 0, 1);
    g_title_label = fp_label_new(g_header, "* felpa  ");
    g_title_label->grow = 1;
    g_title_label->attrs = FP_BOLD;
    g_clock = fp_label_new(g_header, "");
    g_clock->width = 24;
    g_clock->attrs = FP_DIM;
    g_clock->as.label.align = FP_TEXT_RIGHT;

    /* body */
    fp_widget *body = fp_box_new(g_root);
    body->dir = FP_ROW;
    body->grow = 1;
    body->gap = 1;

    g_side = card(body, "Pages");
    g_side->grow = 0;
    g_side->width = 22;
    fp_widget *nav = fp_list_new(g_side, k_side_items, NPAGES);
    nav->height = NPAGES;
    nav->border = FP_BORDER_NONE;         /* the card already has a frame */
    nav->on_change = on_side_change;
    g_nav = nav;
    fp_widget *live = fp_label_new(g_side, "traffic");
    live->attrs = FP_DIM;
    live->height = 1;
    fp_widget *live_spark = fp_sparkline_new(g_side);
    live_spark->height = 7;
    live_spark->shrink = 1;
    fp_sparkline_set_range(live_spark, 0.0, 1.0);
    fp_sparkline_set(live_spark, g_tp_a, HIST);
    g_side_spark = live_spark;
    fp_widget *load_lbl = fp_label_new(g_side, "load");
    load_lbl->attrs = FP_DIM;
    load_lbl->height = 1;
    fp_widget *load_gauge = fp_gauge_new(g_side);
    load_gauge->grow = 1;
    load_gauge->min_h = 6;
    g_side_gauge = load_gauge;

    g_main = card(body, k_page_names[0]);
    for (int i = 0; i < NPAGES; i++) {
        g_pages[i] = fp_box_new(g_main);
        g_pages[i]->dir = FP_COL;
        g_pages[i]->grow = 1;
        g_pages[i]->gap = 1;
        fp_widget_set_padding(g_pages[i], 1, 1, 1, 1);
        g_pages[i]->visible = (i == 0);
        if (i == 0) g_pages[i]->alpha = 0.0;   /* faded in by page_effect */
        else g_pages[i]->alpha = 0.0;
    }
    build_dashboard(g_pages[0]);
    build_tasks(g_pages[1]);
    build_settings(g_pages[2]);

    /* footer */
    g_footer = fp_label_new(g_root, "Tab focus   1-3 pages   t theme   Ctrl+Q quit");
    g_footer->height = 1;
    g_footer->as.label.align = FP_TEXT_CENTER;

    restyle();

    /* bindings: effects re-run whenever the signals they read change */
    e1 = fp_effect_new(count_label_effect, NULL);
    e2 = fp_effect_new(clock_effect, NULL);
    e3 = fp_effect_new(page_effect, NULL);

    /* initial values */
    for (int i = 0; i < 3; i++) fp_progress_set(g_bars[i], 0.1 + 0.2 * i);
    for (int i = 0; i < 3; i++) {
        fp_sparkline_set(g_sparks[i], g_hist[i], HIST);
        fp_gauge_set(g_gauges[i], g_hist[i][HIST - 1]);
    }
    fp_chart_set(g_chart, g_series, g_series_n, 2);
    fp_gauge_set(g_side_gauge, g_tp_a[HIST - 1]);
    fp_gauge_set_caption(g_side_gauge, "load");
    g_timer_load = fp_timer_every(g_app, 900, on_load_tick, NULL);
    g_timer_clock = fp_timer_every(g_app, 1000, on_clock_tick, NULL);
    g_timer_stream = fp_timer_every(g_app, 700, on_stream_tick, NULL);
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
