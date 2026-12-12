/* Minimal felpa app: a reactive counter. Press + / - or Ctrl+Q to quit. */
#include "felpa/felpa.h"
#include <stdio.h>

static fp_signal *count;
static fp_widget *label;

static void show(void *ctx) {
    (void)ctx;
    char buf[64];
    snprintf(buf, sizeof buf, "count: %d", (int)fp_signal_get(count));
    fp_label_set(label, buf);
}
static void inc(fp_widget *w) { (void)w; fp_signal_set(count, fp_signal_get(count) + 1); }
static void dec(fp_widget *w) { (void)w; fp_signal_set(count, fp_signal_get(count) - 1); }

int main(void) {
    fp_app *app = fp_app_new();
    fp_widget *root = fp_app_root(app);
    count = fp_signal_new(0);
    label = fp_label_new(root, "");
    label->as.label.align = FP_TEXT_CENTER;
    label->grow = 1;

    fp_widget *row = fp_box_new(root);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 2;
    fp_widget_set_padding(row, 0, 2, 0, 2);
    fp_button_new(row, " - ")->on_action = dec;
    fp_button_new(row, " + ")->on_action = inc;

    fp_effect *e = fp_effect_new(show, NULL);   /* re-runs when count changes */
    int rc = fp_app_run(app);
    fp_effect_free(e);
    fp_signal_free(count);
    fp_app_free(app);
    return rc;
}
