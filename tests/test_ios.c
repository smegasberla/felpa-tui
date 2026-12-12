/* Runs a real app through the iOS backend (src/platform/ios.c) on Linux.
 * The host side is simulated: output is captured, input is queued before the
 * loop starts, and Ctrl+Q ends the run. */
#include "felpa/felpa.h"
#include "felpa/felpa_ios.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0, g_failed = 0;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failed++; \
    fprintf(stderr, "    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static char g_capture[1 << 16];
static size_t g_len = 0;
static void capture(const char *bytes, size_t n, void *ctx) {
    (void)ctx;
    if (g_len + n < sizeof g_capture) {
        memcpy(g_capture + g_len, bytes, n);
        g_len += n;
    }
}

static int g_clicks = 0;
static void on_click(fp_widget *w) { (void)w; g_clicks++; }

int main(void) {
    fp_ios_set_output(capture, NULL);
    fp_ios_set_size(40, 6);

    fp_app *app = fp_app_new();
    fp_widget *root = fp_app_root(app);
    fp_label_new(root, "hello from ios");
    fp_widget *b = fp_button_new(root, "tap");
    b->on_action = on_click;
    fp_widget_focus(b);

    /* Input: Enter presses the focused button, then Ctrl+Q ends the run. */
    const uint8_t keys[] = {'\r', 0x11};
    CHECK(fp_ios_input(keys, sizeof keys) == 0);

    int rc = fp_app_run(app);
    CHECK(rc == 0);
    CHECK(g_clicks == 1);
    CHECK(g_len > 0);
    CHECK(strstr(g_capture, "hello from ios") != NULL);
    CHECK(strstr(g_capture, "\x1b[?1049h") != NULL);   /* alternate screen entered */
    CHECK(strstr(g_capture, "\x1b[?1049l") != NULL);   /* and left */
    fp_app_free(app);

    /* Host closes the surface: a fresh run must end without input. */
    fp_ios_close();
    app = fp_app_new();
    fp_label_new(fp_app_root(app), "closing");
    g_len = 0;
    rc = fp_app_run(app);
    CHECK(rc == 0);
    CHECK(strstr(g_capture, "closing") != NULL);
    fp_app_free(app);

    printf("%s: %d checks, %d failures\n", "test_ios", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
