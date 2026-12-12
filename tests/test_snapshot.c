/* Snapshot tests: render a fixed screen headless and compare the text with a golden file.
 * Run with FELPA_UPDATE_GOLDEN=1 to rewrite the golden files after an intended change. */
#include "../src/internal.h"

/* Golden files live next to this test; CMake passes the source path in. */
#ifndef FELPA_SRC_DIR
#define FELPA_SRC_DIR "."
#endif

static int g_failed = 0;

static int check_golden(const char *name, const char *text) {
    char path[256];
    snprintf(path, sizeof path, "%s/tests/golden/%s.txt", FELPA_SRC_DIR, name);
    if (getenv("FELPA_UPDATE_GOLDEN")) {
        FILE *f = fopen(path, "wb");
        if (!f) return 0;
        fputs(text, f);
        fclose(f);
        printf("[updated] %s\n", path);
        return 1;
    }
    FILE *f = fopen(path, "rb");
    if (!f) { printf("[FAIL] %s: golden file missing (run with FELPA_UPDATE_GOLDEN=1)\n", path); g_failed++; return 0; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *want = malloc((size_t)n + 1);
    size_t got = fread(want, 1, (size_t)n, f);
    want[got] = '\0';
    fclose(f);
    int same = strcmp(want, text) == 0;
    if (!same) {
        printf("[FAIL] %s differs from golden\n--- expected\n%s--- got\n%s", name, want, text);
        g_failed++;
    } else {
        printf("[ ok ] snapshot %s\n", name);
    }
    free(want);
    return same;
}

static void snap_form(void) {
    fp_app *app = fp_app_new_headless(36, 9);
    fp_widget *root = fp_app_root(app);
    fp_widget *box = fp_box_new(root);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_RGB(120, 120, 120));
    box->grow = 1;
    fp_label_new(box, "Sign in");
    fp_input_new(box, "user");
    fp_button_new(box, "Continue");
    fp_app_step(app, 16, NULL);
    char *t = fp_app_dump_text(app);
    check_golden("form", t);
    free(t);
    fp_app_free(app);
}

static void snap_tabs_table(void) {
    fp_app *app = fp_app_new_headless(40, 7);
    fp_widget *root = fp_app_root(app);
    const char *labels[] = {"Files", "Jobs"};
    fp_widget *tabs = fp_tabs_new(root, labels, 2);
    fp_widget *page = fp_tabs_page(tabs, 0);
    const char *hdr[] = {"Name", "Size"};
    fp_widget *t = fp_table_new(page, hdr, 2);
    const char *r1[] = {"notes.md", "2 KB"};
    const char *r2[] = {"build.log", "88 KB"};
    fp_table_add_row(t, r1);
    fp_table_add_row(t, r2);
    fp_app_step(app, 16, NULL);
    char *s = fp_app_dump_text(app);
    check_golden("tabs_table", s);
    free(s);
    fp_app_free(app);
}

int main(void) {
    snap_form();
    snap_tabs_table();
    printf("\nsnapshots: %s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
