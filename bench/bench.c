#define _DEFAULT_SOURCE
/* felpa benchmark suite. Headless, so numbers measure the library only.
 * Usage: build/bench [frames]   (prints one line per scenario) */
#include "../src/internal.h"
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void report(const char *name, int frames, double ms) {
    printf("%-34s %9.3f us/frame  %10.0f frames/s\n", name, ms * 1000.0 / frames, frames * 1000.0 / ms);
}

/* A wide dashboard: a column of rows, each a label plus a progress bar and a button. */
static void build_list(fp_app *app, int rows) {
    fp_widget *root = fp_app_root(app);
    fp_widget *list = fp_box_new(root);
    fp_widget_set_scrollable(list, true);
    list->grow = 1;
    for (int i = 0; i < rows; i++) {
        fp_widget *row = fp_box_new(list);
        row->dir = FP_ROW;
        row->height = 1;
        fp_label_new(row, "service-name ........");
        fp_progress_set(fp_progress_new(row), 0.25 + (i % 7) * 0.1);
        fp_button_new(row, "open");
    }
}

static void bench_layout_draw(int w, int h, int rows, int frames) {
    fp_app *app = fp_app_new_headless(w, h);
    build_list(app, rows);
    fp_app_step(app, 16, NULL);
    char name[64];
    snprintf(name, sizeof name, "layout+draw %dx%d, %d rows", w, h, rows);
    double t0 = now_ms();
    for (int i = 0; i < frames; i++) fp_app_step(app, 16, NULL);   /* no change: diff is empty */
    report(name, frames, now_ms() - t0);
    fp_app_free(app);
}

static void bench_scroll(int w, int h, int rows, int frames) {
    fp_app *app = fp_app_new_headless(w, h);
    build_list(app, rows);
    fp_app_step(app, 16, NULL);
    fp_widget *list = fp_app_root(app)->first;
    char name[64];
    snprintf(name, sizeof name, "scroll %dx%d, %d rows", w, h, rows);
    double t0 = now_ms();
    for (int i = 0; i < frames; i++) {
        fp_widget_scroll_by(list, (i & 1) ? 1 : -1);
        fp_app_step(app, 16, NULL);
    }
    report(name, frames, now_ms() - t0);
    fp_app_free(app);
}

static void bench_render_diff(int w, int h, int frames, bool full) {
    fp_app *app = fp_app_new_headless(w, h);
    build_list(app, h);
    fp_app_step(app, 16, NULL);
    fp_buffer *a = fp__buffer_new(w, h), *b = fp__buffer_new(w, h);
    fp__buffer_clear(a, FP_NOCOLOR);
    fp__buffer_clear(b, FP_NOCOLOR);
    fp__buffer_put(b, 3, 3, 'X', 1, (fp_style){{0}, {0}, 0});   /* one changed cell */
    char *out = NULL;
    size_t cap = 0;
    char name[64];
    snprintf(name, sizeof name, "render diff %dx%d %s", w, h, full ? "full" : "one cell");
    double t0 = now_ms();
    size_t bytes = 0;
    for (int i = 0; i < frames; i++) {
        bytes = fp__render_diff(full ? NULL : a, b, 1, full, &out, &cap);
    }
    report(name, frames, now_ms() - t0);
    printf("%-34s %zu bytes per frame\n", "  (output)", bytes);
    free(out);
    fp__buffer_free(a);
    fp__buffer_free(b);
    fp_app_free(app);
}

int main(int argc, char **argv) {
    int frames = argc > 1 ? atoi(argv[1]) : 300;
    if (frames < 1) frames = 1;
    printf("felpa benchmarks (%d frames each)\n", frames);
    bench_layout_draw(120, 40, 20, frames);
    bench_layout_draw(200, 60, 200, frames);
    bench_scroll(120, 40, 500, frames);
    bench_render_diff(200, 60, frames, true);
    bench_render_diff(200, 60, frames, false);
    return 0;
}
