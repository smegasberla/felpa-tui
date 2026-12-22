/* Tests for the features added in felpa 1.1: layout extensions, overlays,
 * modals, toasts, tabs, tables, text areas, keyed sync, scopes, springs,
 * timelines, OKLab, extended input, Unicode widths, color depth, hover, wheel,
 * and cross-thread posting. Headless, no terminal needed. */
#include "../src/internal.h"
#include <math.h>
#include <pthread.h>

static int g_checks = 0, g_failed = 0, g_current_failed = 0;

#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failed++; g_current_failed++; \
    fprintf(stderr, "    FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_INT(a, b) do { long long _a = (long long)(a), _b = (long long)(b); g_checks++; \
    if (_a != _b) { g_failed++; g_current_failed++; fprintf(stderr, "    FAIL %s:%d: %s == %s (%lld != %lld)\n", \
    __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
#define CHECK_NEAR(a, b, eps) do { double _a = (a), _b = (b); g_checks++; if (fabs(_a - _b) > (eps)) { \
    g_failed++; g_current_failed++; fprintf(stderr, "    FAIL %s:%d: %s ~= %s (%g vs %g)\n", \
    __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)

#define CHECK_STR(a, b) do { const char *_a = (a); g_checks++; if (strcmp(_a, (b)) != 0) { g_failed++; \
    g_current_failed++; fprintf(stderr, "    FAIL %s:%d: got \"%s\" expected \"%s\"\n", __FILE__, __LINE__, _a, (b)); } } while (0)

static void step(fp_app *app, int ms) { fp_app_step(app, ms, NULL); }

/* Does the rendered screen contain the text? */
static bool screen_has(fp_app *app, const char *needle) {
    char *t = fp_app_dump_text(app);
    bool found = t && strstr(t, needle) != NULL;
    free(t);
    return found;
}

/* The text of one screen row, trimmed; caller frees. */
static char *row_text(fp_app *app, int y) {
    char *t = fp_app_dump_text(app);
    if (!t) return NULL;
    char *p = t;
    for (int i = 0; i < y && p; i++) {
        p = strchr(p, '\n');
        if (p) p++;
    }
    char *out = NULL;
    if (p) {
        char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        out = fp__strndup(p, n);
    }
    free(t);
    return out;
}

static int g_counter = 0;
static void inc_counter(fp_widget *w) { (void)w; g_counter++; }
static void inc_post(fp_app *app, void *ctx) { (void)app; (*(int *)ctx)++; }

/* ---- layout ------------------------------------------------------------- */

static void test_flex_shrink_and_min(void) {
    fp_app *app = fp_app_new_headless(40, 5);
    fp_widget *root = fp_app_root(app);
    root->dir = FP_ROW;
    fp_widget *a = fp_box_new(root);
    a->width = 30; a->shrink = 1; a->min_w = 25;
    fp_widget *b = fp_box_new(root);
    b->width = 30; b->shrink = 1; b->min_w = 10;
    step(app, 16);
    CHECK_INT(a->rect.w, 25);       /* clamped at its minimum */
    CHECK_INT(b->rect.w, 15);       /* the rest comes from b */
    CHECK_INT(a->rect.w + b->rect.w, 40);
    fp_app_free(app);
}

static void test_min_max_limits(void) {
    fp_app *app = fp_app_new_headless(40, 5);
    fp_widget *root = fp_app_root(app);
    root->dir = FP_ROW;
    fp_widget *a = fp_box_new(root);
    a->grow = 1;
    fp_widget_set_limits(a, 0, 0, 10, 0);   /* grows, but no wider than 10 */
    fp_widget *b = fp_box_new(root);
    b->grow = 1;
    step(app, 16);
    CHECK_INT(a->rect.w, 10);
    CHECK_INT(b->rect.w, 30);
    fp_app_free(app);
}

static void test_label_wrap(void) {
    fp_app *app = fp_app_new_headless(12, 6);
    fp_widget *label = fp_label_new(fp_app_root(app), "the quick brown fox");
    fp_widget_set_wrap(label, true);
    step(app, 16);
    CHECK(label->rect.h >= 2);
    char *r0 = row_text(app, 0), *r1 = row_text(app, 1);
    CHECK(r0 && strcmp(r0, "the quick") == 0);
    CHECK(r1 && strcmp(r1, "brown fox") == 0);
    free(r0);
    free(r1);
    fp_app_free(app);
}

static void test_scroll_container(void) {
    fp_app *app = fp_app_new_headless(12, 5);
    fp_widget *root = fp_app_root(app);
    fp_widget *box = fp_box_new(root);
    fp_widget_set_scrollable(box, true);
    box->grow = 1;
    char names[20][8];
    for (int i = 0; i < 20; i++) {
        snprintf(names[i], sizeof names[i], "L%02d", i);
        fp_label_new(box, names[i]);
    }
    step(app, 16);
    CHECK_INT(box->content_h, 20);
    char *r = row_text(app, 0);
    CHECK(r && strncmp(r, "L00", 3) == 0);   /* row ends with the scrollbar */
    free(r);

    fp_widget_scroll_by(box, 10);
    step(app, 16);
    r = row_text(app, 0);
    CHECK(r && strncmp(r, "L10", 3) == 0);
    free(r);

    fp_widget_scroll_end(box);
    step(app, 16);
    r = row_text(app, 4);
    CHECK(r && strncmp(r, "L19", 3) == 0);
    free(r);
    CHECK(!screen_has(app, "L00"));

    /* clamped at both ends */
    fp_widget_scroll_by(box, -1000);
    CHECK_INT(box->scroll_y, 0);
    fp_app_free(app);
}

static void test_wheel_scrolls(void) {
    fp_app *app = fp_app_new_headless(12, 5);
    fp_widget *box = fp_box_new(fp_app_root(app));
    fp_widget_set_scrollable(box, true);
    box->grow = 1;
    for (int i = 0; i < 20; i++) fp_label_new(box, "x");
    step(app, 16);
    fp_event wheel = fp_ev_mouse(2, 2, FP_MOUSE_WHEEL_DOWN, 1);
    fp_app_step(app, 16, &wheel);
    CHECK_INT(box->scroll_y, 3);
    fp_app_free(app);
}

/* ---- overlays, modal, toasts --------------------------------------------- */

static void test_overlay_absolute(void) {
    fp_app *app = fp_app_new_headless(20, 6);
    fp_widget *pop = fp_box_new(fp_app_overlay(app));
    fp_widget_set_absolute(pop, 5, 2);
    fp_widget_set_size(pop, 3, 1);
    fp_label_new(pop, "POP");
    step(app, 16);
    fp_style st;
    CHECK_INT(fp_app_cell(app, 5, 2, &st), 'P');
    CHECK_INT(fp_app_cell(app, 7, 2, NULL), 'P');
    fp_app_free(app);
}

static void test_modal_traps_focus_and_dismisses(void) {
    fp_app *app = fp_app_new_headless(40, 12);
    fp_widget *root = fp_app_root(app);
    fp_widget *bg = fp_button_new(root, "background");
    fp_widget_focus(bg);
    step(app, 16);
    fp_style before;
    fp_app_cell(app, 0, 0, &before);

    fp_widget *m = fp_box_new(fp_app_overlay(app));
    fp_widget_set_centered(m);
    fp_widget_set_size(m, 24, 5);
    fp_widget_set_border(m, FP_BORDER_ROUNDED, FP_RGB(200, 200, 200));
    fp_widget *ok = fp_button_new(m, "ok");
    fp_widget *in = fp_input_new(m, "type");
    (void)in;
    fp_app_set_modal(app, m);
    step(app, 16);

    /* focus moved into the modal, and Tab stays inside it */
    fp_widget *f = fp_app_focused(app);
    bool inside = false;
    for (fp_widget *p = f; p; p = p->parent) if (p == m) inside = true;
    CHECK(inside);
    fp_app_step(app, 16, &(fp_event){0});  /* no-op event */
    fp_event tab = fp_ev_key(FP_KEY_TAB, 0, 0);
    for (int i = 0; i < 4; i++) fp_app_step(app, 16, &tab);
    inside = false;
    for (fp_widget *p = fp_app_focused(app); p; p = p->parent) if (p == m) inside = true;
    CHECK(inside);

    /* background dims while the modal is up */
    fp_style dim;
    fp_app_cell(app, 0, 0, &dim);
    CHECK(dim.bg.r < before.bg.r || before.bg.r == 0);

    /* Esc dismisses; focus returns to the background button */
    fp_event esc = fp_ev_key(FP_KEY_ESC, 0, 0);
    fp_app_step(app, 16, &esc);
    CHECK(fp_app_modal(app) == NULL);
    CHECK(fp_app_focused(app) == bg);
    (void)ok;
    fp_app_free(app);
}

static void test_toast_shows_and_expires(void) {
    fp_app *app = fp_app_new_headless(40, 10);
    fp_app_toast(app, "Saved file", 1000);
    step(app, 16);
    CHECK(screen_has(app, "Saved file"));
    for (int i = 0; i < 40; i++) step(app, 100);   /* 4 s: fade out, then removed */
    CHECK(!screen_has(app, "Saved file"));
    fp_app_free(app);
}

/* ---- tabs, table, text area ---------------------------------------------- */

static void test_tabs(void) {
    fp_app *app = fp_app_new_headless(40, 8);
    fp_widget *root = fp_app_root(app);
    const char *labels[] = {"One", "Two"};
    fp_widget *tabs = fp_tabs_new(root, labels, 2);
    fp_label_new(fp_tabs_page(tabs, 0), "page-one");
    fp_label_new(fp_tabs_page(tabs, 1), "page-two");
    fp_widget_focus(tabs);
    step(app, 16);
    CHECK(screen_has(app, "page-one"));
    CHECK(!screen_has(app, "page-two"));
    CHECK(screen_has(app, " One "));

    fp_event right = fp_ev_key(FP_KEY_RIGHT, 0, 0);
    fp_app_step(app, 16, &right);
    CHECK_INT(fp_tabs_selected(tabs), 1);
    CHECK(screen_has(app, "page-two"));
    CHECK(!screen_has(app, "page-one"));

    fp_tabs_select(tabs, 0);
    step(app, 16);
    CHECK(screen_has(app, "page-one"));
    fp_app_free(app);
}

static void test_table(void) {
    fp_app *app = fp_app_new_headless(40, 10);
    fp_widget *root = fp_app_root(app);
    const char *headers[] = {"Name", "Qty"};
    fp_widget *t = fp_table_new(root, headers, 2);
    const char *r1[] = {"apples", "3"};
    const char *r2[] = {"pears", "12"};
    fp_table_add_row(t, r1);
    fp_table_add_row(t, r2);
    g_counter = 0;
    t->on_action = inc_counter;
    fp_widget_focus(t);
    step(app, 16);
    CHECK(screen_has(app, "apples"));
    CHECK(screen_has(app, "pears"));
    CHECK_INT(fp_table_rows(t), 2);
    CHECK_INT(fp_table_selected(t), 0);

    fp_event down = fp_ev_key(FP_KEY_DOWN, 0, 0);
    fp_app_step(app, 16, &down);
    CHECK_INT(fp_table_selected(t), 1);
    fp_event enter = fp_ev_key(FP_KEY_ENTER, 0, 0);
    fp_app_step(app, 16, &enter);
    CHECK_INT(g_counter, 1);
    fp_table_clear(t);
    CHECK_INT(fp_table_rows(t), 0);
    fp_app_free(app);
}

static void test_textarea_editing(void) {
    fp_app *app = fp_app_new_headless(30, 6);
    fp_widget *root = fp_app_root(app);
    fp_widget *ta = fp_textarea_new(root, "message");
    fp_widget_focus(ta);
    step(app, 16);
    /* the focused cursor sits on the first placeholder cell */
    CHECK(screen_has(app, "essage"));
    fp_style cur;
    fp_app_cell(app, 0, 0, &cur);
    CHECK(cur.bg.r == app->theme.accent.r && cur.bg.g == app->theme.accent.g && cur.bg.b == app->theme.accent.b);

    fp_app_step(app, 16, &(fp_event){0});
    fp_event e;
    e = fp_ev_char('h'); fp_app_step(app, 16, &e);
    e = fp_ev_char('i'); fp_app_step(app, 16, &e);
    e = fp_ev_key(FP_KEY_ENTER, 0, 0); fp_app_step(app, 16, &e);
    for (const char *p = "there"; *p; p++) { e = fp_ev_char((uint32_t)*p); fp_app_step(app, 16, &e); }
    CHECK_STR(fp_textarea_get(ta), "hi\nthere");

    e = fp_ev_key(FP_KEY_BACKSPACE, 0, 0); fp_app_step(app, 16, &e);
    CHECK_STR(fp_textarea_get(ta), "hi\nther");

    /* arrows move by visual row; Home goes to the line start */
    e = fp_ev_key(FP_KEY_UP, 0, 0); fp_app_step(app, 16, &e);
    e = fp_ev_key(FP_KEY_HOME, 0, 0); fp_app_step(app, 16, &e);
    e = fp_ev_char('>'); fp_app_step(app, 16, &e);
    CHECK_STR(fp_textarea_get(ta), ">hi\nther");

    /* submit mode: Enter calls on_action, Shift+Enter inserts a newline */
    fp_textarea_set(ta, "a");
    fp_textarea_set_submit(ta, true);
    g_counter = 0;
    ta->on_action = inc_counter;
    e = fp_ev_key(FP_KEY_ENTER, 0, 0); fp_app_step(app, 16, &e);
    CHECK_INT(g_counter, 1);
    CHECK_STR(fp_textarea_get(ta), "a");
    e = fp_ev_key(FP_KEY_ENTER, 0, FP_MOD_SHIFT); fp_app_step(app, 16, &e);
    CHECK_STR(fp_textarea_get(ta), "a\n");
    fp_app_free(app);
}

/* ---- keyed sync ----------------------------------------------------------- */

static int g_made = 0;
static fp_widget *make_item(fp_widget *parent, int index, void *ctx) {
    (void)ctx;
    g_made++;
    char buf[16];
    snprintf(buf, sizeof buf, "item%d", index);
    return fp_label_new(parent, buf);
}

static void test_keyed_sync(void) {
    fp_app *app = fp_app_new_headless(20, 6);
    fp_widget *root = fp_app_root(app);
    uint64_t k1[] = {1, 2, 3};
    g_made = 0;
    fp_keyed_sync(root, k1, 3, make_item, NULL);
    CHECK_INT(g_made, 3);
    fp_widget *w2 = root->first->next;
    fp_widget *w3 = root->last;
    CHECK_INT(root->nchildren, 3);

    uint64_t k2[] = {3, 2};            /* 1 removed, order changed */
    g_made = 0;
    fp_keyed_sync(root, k2, 2, make_item, NULL);
    CHECK_INT(g_made, 0);              /* nothing new to create */
    CHECK_INT(root->nchildren, 2);
    CHECK(root->first == w3);
    CHECK(root->last == w2);           /* the same widget object was reused */

    uint64_t k3[] = {4, 3, 2};         /* one new key */
    g_made = 0;
    fp_keyed_sync(root, k3, 3, make_item, NULL);
    CHECK_INT(g_made, 1);
    CHECK_INT(root->nchildren, 3);
    CHECK(root->first->next->next == w2);
    fp_app_free(app);
}

/* ---- scopes ---------------------------------------------------------------- */

static int g_runs = 0;
static void count_effect(void *ctx) {
    (void)ctx;
    g_runs++;
}

static void test_scope_frees_owned_signals(void) {
    fp_scope *s = fp_scope_new();
    fp_scope_enter(s);
    fp_signal *sig = fp_signal_new(1);
    fp_effect *eff = fp_effect_new(count_effect, NULL);
    fp_scope_leave();
    (void)eff;
    CHECK(sig != NULL);
    fp_scope_free(s);          /* frees sig and eff; ASan checks for leaks and double frees */
}

static void test_widget_scope_is_freed_with_widget(void) {
    fp_app *app = fp_app_new_headless(20, 4);
    fp_widget *root = fp_app_root(app);
    fp_widget *w = fp_box_new(root);
    fp_scope *s = fp_scope_new();
    fp_widget_bind_scope(w, s);
    fp_scope_enter(s);
    fp_signal_new(5);
    fp_scope_leave();
    fp_widget_destroy(w);     /* frees the signal through the scope */
    fp_app_free(app);
}

/* ---- springs, timelines, color --------------------------------------------- */

static void test_spring_settles_and_overshoots(void) {
    double x = 0;
    fp_spring(&x, 10, 170, 10);   /* underdamped: overshoot expected */
    double maxv = 0;
    for (int i = 0; i < 200; i++) {
        fp__anim_tick(16);
        if (x > maxv) maxv = x;
    }
    CHECK_NEAR(x, 10.0, 1e-9);     /* snapped exactly to the target */
    CHECK(maxv > 10.0);
    CHECK(!isnan(maxv));
}

static void test_timeline_sequence(void) {
    double a = 0, b = 0, c = 0;
    fp_timeline *tl = fp_timeline_new();
    fp_timeline_then(tl, &a, 0, 1, 200, FP_EASE_LINEAR);
    fp_timeline_then(tl, &b, 0, 1, 300, FP_EASE_LINEAR);   /* starts after a */
    fp_timeline_with(tl, &c, 0, 1, 100, FP_EASE_LINEAR);   /* starts with b */
    CHECK_NEAR(fp_timeline_duration(tl), 500, 1e-9);
    fp_timeline_play(tl);
    fp__anim_tick(100);
    CHECK_NEAR(a, 0.5, 0.01);
    CHECK_NEAR(b, 0.0, 1e-9);
    fp__anim_tick(200);            /* t = 300 */
    CHECK_NEAR(a, 1.0, 1e-9);
    CHECK_NEAR(b, 100.0 / 300.0, 0.01);
    CHECK_NEAR(c, 1.0, 1e-9);      /* c ran 200..300 and is done */
    fp__anim_tick(250);            /* run the rest so no tween outlives this stack frame */
    CHECK_NEAR(b, 1.0, 1e-9);
    CHECK(!fp_tween_active());
    fp_timeline_free(tl);
}

static void test_oklab_blend(void) {
    fp_color red = FP_RGB(255, 0, 0), blue = FP_RGB(0, 0, 255);
    fp_color a0 = fp_color_lerp_oklab(red, blue, 0.0);
    fp_color a1 = fp_color_lerp_oklab(red, blue, 1.0);
    CHECK(abs(a0.r - 255) <= 1 && a0.g <= 1 && a0.b <= 1);
    CHECK(abs(a1.b - 255) <= 1 && a1.r <= 1 && a1.g <= 1);
    fp_color mid_rgb = fp_color_lerp(red, blue, 0.5);
    fp_color mid_ok = fp_color_lerp_oklab(red, blue, 0.5);
    CHECK(abs(mid_ok.r - mid_rgb.r) > 2 || abs(mid_ok.g - mid_rgb.g) > 2 || abs(mid_ok.b - mid_rgb.b) > 2);
}

/* ---- input ------------------------------------------------------------------ */

static int parse(const char *bytes, size_t n, fp_event *out, int max) {
    fp_input in;
    memset(&in, 0, sizeof in);
    return fp__input_feed(&in, (const uint8_t *)bytes, n, out, max);
}

static void test_bracketed_paste(void) {
    fp_event ev[16];
    int n = parse("\x1b[200~ab\r\x1b[201~", 16, ev, 16);
    CHECK_INT(n, 4);
    CHECK_INT(ev[0].cp, 'a');
    CHECK_INT(ev[0].mods & FP_MOD_PASTE, FP_MOD_PASTE);
    CHECK_INT(ev[1].cp, 'b');
    CHECK_INT(ev[2].cp, '\n');
    /* ESC inside a paste is dropped; the end marker is honored */
    n = parse("\x1b[200~x\x1b" "y\x1b[201~z", 16, ev, 16);
    CHECK_INT(n, 3);
    CHECK_INT(ev[2].cp, 'z');
    CHECK_INT(ev[2].mods & FP_MOD_PASTE, 0);
}

static void test_focus_and_kitty_keys(void) {
    fp_event ev[8];
    int n = parse("\x1b[I\x1b[O", 6, ev, 8);
    CHECK_INT(n, 2);
    CHECK_INT(ev[0].type, FP_EV_FOCUS);
    CHECK_INT(ev[0].pressed, 1);
    CHECK_INT(ev[1].pressed, 0);

    n = parse("\x1b[13;2u", 7, ev, 8);       /* Shift+Enter */
    CHECK_INT(ev[0].key, FP_KEY_ENTER);
    CHECK_INT(ev[0].mods, FP_MOD_SHIFT);
    n = parse("\x1b[97;5u", 7, ev, 8);       /* Ctrl+a, as kitty reports it */
    CHECK_INT(ev[0].key, FP_KEY_CHAR);
    CHECK_INT(ev[0].cp, 'a');
    CHECK_INT(ev[0].mods, FP_MOD_CTRL);
    n = parse("\x1b[106;6u", 8, ev, 8);      /* Ctrl+Shift+j: distinguishable now */
    CHECK_INT(ev[0].mods, FP_MOD_CTRL | FP_MOD_SHIFT);
    (void)n;
}

static void test_hover_events(void) {
    fp_app *app = fp_app_new_headless(20, 4);
    fp_widget *b = fp_button_new(fp_app_root(app), "hover me");
    step(app, 16);
    fp_event in = fp_ev_mouse_move(b->rect.x + 1, b->rect.y, -1);
    fp_app_step(app, 16, &in);
    CHECK_INT(b->hovered, 1);
    fp_event out = fp_ev_mouse_move(19, 3, -1);
    fp_app_step(app, 16, &out);
    CHECK_INT(b->hovered, 0);
    fp_app_free(app);
}

/* ---- Unicode and color depth ---------------------------------------------- */

static void test_widths(void) {
    CHECK_INT(fp_cp_width(0x4E2D), 2);     /* CJK */
    CHECK_INT(fp_cp_width(0x0301), 0);     /* combining acute */
    CHECK_INT(fp_cp_width('a'), 1);
    CHECK_INT(fp_cp_width(0x1F600), 2);    /* emoji */
    CHECK_INT(fp_cp_width(0x200D), 0);     /* zero width joiner */
    CHECK_INT(fp_text_width("a\xe4\xb8\xad"), 3);
    CHECK_STR(fp__unicode_version(), "15.1.0");
}

static void test_combining_mark_attaches(void) {
    fp_buffer *b = fp__buffer_new(4, 1);
    fp_canvas c = {b, {0, 0, 4, 1}, 1.0};
    fp_style st = {{0}, {0}, 0};
    fp_canvas_put(&c, 0, 0, 'e', st);
    fp_canvas_put(&c, 1, 0, 0x0301, st);
    CHECK_INT(b->cells[0].cp, 'e');
    CHECK_INT(b->cells[0].mark, 0x0301);
    char *out = NULL;
    size_t cap = 0;
    size_t len = fp__render_diff(NULL, b, 1, 1, &out, &cap);
    CHECK(len > 0 && strstr(out, "e\xcc\x81") != NULL);
    free(out);
    fp__buffer_free(b);
}

static void test_color_depth_16(void) {
    fp_app *app = fp_app_new_headless(4, 1);
    fp_app_set_color_depth(app, 0);
    CHECK_INT(fp_app_color_depth(app), 0);
    fp_buffer *b = fp__buffer_new(2, 1);
    fp__buffer_clear(b, FP_NOCOLOR);
    fp__buffer_put(b, 0, 0, 'x', 1, (fp_style){FP_RGB(205, 0, 0), {0}, 0});
    char *out = NULL;
    size_t cap = 0;
    fp__render_diff(NULL, b, 1, 1, &out, &cap);
    CHECK(strstr(out, "38;2") == NULL);
    CHECK(strstr(out, "38;5") == NULL);
    CHECK(strstr(out, ";31;") != NULL);     /* ANSI red */
    free(out);
    fp__buffer_free(b);
    fp_app_set_color_depth(app, 1);
    fp_app_free(app);
}

/* ---- threads ----------------------------------------------------------------- */

static void *poster(void *arg) {
    fp_app *app = (fp_app *)arg;
    for (int i = 0; i < 10; i++) fp_app_post(app, inc_post, &g_counter);
    return NULL;
}

static void test_post_from_thread(void) {
    fp_app *app = fp_app_new_headless(4, 1);
    g_counter = 0;
    pthread_t th;
    pthread_create(&th, NULL, poster, app);
    pthread_join(th, NULL);
    step(app, 16);
    CHECK_INT(g_counter, 10);
    fp_app_free(app);
}

/* ---- visual layer: canvas primitives, braille, data widgets -------------- */

static void paint_primitives(fp_widget *w, fp_canvas *c, fp_rect in) {
    (void)w;
    fp_rect r = {in.x, in.y, in.w, in.h};
    fp_canvas_gradient(c, r, FP_RGB(10, 20, 30), FP_RGB(200, 100, 40), 1);
    fp_canvas_shadow(c, r, 1, 1, 0.8);
    fp_canvas_box_gradient(c, r, FP_BORDER_ROUNDED, FP_RGB(255, 0, 0), FP_RGB(0, 0, 255), NULL);
    fp_canvas_put_alpha(c, in.x + 1, in.y + 1, 'x', FP_RGB(255, 255, 255), 0.5);
    fp_canvas_dim(c, r, FP_RGB(0, 0, 0), 0.2);
}

static void test_canvas_primitives(void) {
    fp_app *app = fp_app_new_headless(20, 6);
    fp_widget *root = fp_app_root(app);
    fp_widget_set_colors(root, FP_RGB(255, 255, 255), FP_RGB(5, 5, 5));
    fp_widget *w = fp_custom_new(root, paint_primitives, NULL);
    w->height = 6;
    step(app, 16);

    fp_style top, bottom;
    fp_app_cell(app, 4, 0, &top);
    fp_app_cell(app, 4, 5, &bottom);
    CHECK(top.bg.set && bottom.bg.set);
    /* The vertical gradient runs light to dark, so the rows must differ. */
    CHECK_INT(top.bg.r == bottom.bg.r && top.bg.g == bottom.bg.g, 0);
    /* A shadow darkens the cells just outside the rect. */
    fp_style shadow_cell;
    fp_app_cell(app, 19, 1, &shadow_cell);
    CHECK(shadow_cell.bg.set);
    fp_app_cell(app, 4, 0, &top);
    fp_color bg_at_top = fp_canvas_get_bg(NULL == NULL ? NULL : NULL, 0, 0);   /* NULL canvas is safe */
    CHECK_INT(bg_at_top.set, 0);
    fp_app_free(app);
}

static void paint_braille(fp_widget *w, fp_canvas *c, fp_rect in) {
    (void)w;
    static fp_braille *bb;
    static int n;
    if (!n) { bb = fp_braille_new(in.w, in.h); n = 1; }
    fp_braille_resize(bb, in.w, in.h);
    fp_braille_clear(bb);
    fp_braille_dot(bb, 1, 1, FP_RGB(255, 255, 255), 1.0);
    fp_braille_line(bb, 0, 0, 20, 12, FP_RGB(255, 255, 255), 1.0);
    fp_braille_rect(bb, (fp_rect){1, 1, 2, 1}, FP_RGB(255, 255, 255));
    double data[8] = {0, 1, 2, 3, 4, 5, 4, 3};
    fp_braille_series(bb, data, 8, 0, 5, FP_RGB(0, 255, 0), FP_RGB(0, 0, 255));
    fp_braille_render(bb, c, in);
}

static void test_braille_canvas(void) {
    fp_app *app = fp_app_new_headless(20, 6);
    fp_widget *root = fp_app_root(app);
    fp_widget *w = fp_custom_new(root, paint_braille, NULL);
    w->height = 6;
    step(app, 16);

    int braille_cells = 0;
    for (int y = 0; y < 6; y++)
        for (int x = 0; x < 20; x++) {
            uint32_t cp = fp_app_cell(app, x, y, NULL);
            if (cp >= 0x2800 && cp <= 0x28FF) braille_cells++;
        }
    CHECK(braille_cells > 5);
    fp_app_free(app);
}

static void test_braille_resize_and_reuse(void) {
    fp_braille *bb = fp_braille_new(4, 2);
    CHECK(bb != NULL);
    fp_braille_resize(bb, 8, 3);
    fp_braille_clear(bb);
    /* Out-of-range dots are dropped instead of corrupting the buffer. */
    fp_braille_dot(bb, 999, 999, FP_RGB(255, 255, 255), 1.0);
    fp_braille_dot(bb, -5, -5, FP_RGB(255, 255, 255), 1.0);
    fp_braille_dot(bb, 0, 0, FP_RGB(255, 255, 255), 0.0);   /* zero alpha: nothing */
    fp_braille_free(bb);
    fp_braille_free(NULL);                                 /* must not crash */
    CHECK(1);
}

static void test_sparkline_gauge_chart_draw(void) {
    fp_app *app = fp_app_new_headless(60, 24);
    fp_widget *root = fp_app_root(app);
    root->dir = FP_COL;

    static const double series[16] = {1, 3, 2, 5, 4, 7, 6, 8, 5, 9, 7, 6, 8, 4, 5, 6};
    fp_widget *spark = fp_sparkline_new(root);
    spark->height = 3;
    fp_sparkline_set(spark, series, 16);
    fp_sparkline_set_range(spark, 0, 10);

    fp_widget *gauge = fp_gauge_new(root);
    gauge->height = 6;
    gauge->width = 24;
    fp_gauge_set_caption(gauge, "CPU");
    fp_gauge_set(gauge, 0.42);

    static const double s1[8] = {1, 2, 3, 4, 3, 2, 1, 2};
    static const double s2[8] = {2, 1, 2, 3, 4, 3, 2, 1};
    const double *all[2] = {s1, s2};
    int lens[2] = {8, 8};
    fp_widget *chart = fp_chart_new(root);
    chart->height = 8;
    fp_chart_set(chart, all, lens, 2);

    /* The draw-in animation needs a few frames, then becomes static. */
    for (int i = 0; i < 80; i++) step(app, 16);
    CHECK(screen_has(app, "42%"));
    CHECK(screen_has(app, "CPU"));

    int braille_cells = 0;
    for (int y = 0; y < 24; y++)
        for (int x = 0; x < 60; x++) {
            uint32_t cp = fp_app_cell(app, x, y, NULL);
            if (cp >= 0x2800 && cp <= 0x28FF) braille_cells++;
        }
    CHECK(braille_cells > 10);

    for (int i = 0; i < 60; i++) step(app, 16);
    CHECK_NEAR(spark->as.spark.reveal, 1.0, 1e-9);
    CHECK_NEAR(chart->as.chart.reveal, 1.0, 1e-9);
    /* Nothing animates once the reveal is done. */
    fp_app_step(app, 16, NULL);
    CHECK_INT(app->want_frames, 0);
    fp_app_free(app);
}

static void test_gauge_eases_and_compact_fallback(void) {
    fp_app *app = fp_app_new_headless(40, 20);
    fp_widget *root = fp_app_root(app);
    root->dir = FP_COL;
    fp_widget *big = fp_gauge_new(root);
    big->height = 8;
    big->width = 30;
    fp_gauge_set(big, 1.0);
    step(app, 16);
    /* The needle eases towards the value instead of jumping. */
    CHECK(big->as.gauge.shown < 1.0);
    CHECK_INT(app->want_frames, 1);
    for (int i = 0; i < 80; i++) step(app, 16);
    CHECK_NEAR(big->as.gauge.shown, 1.0, 1e-6);

    /* A one-row gauge degrades to a rail with the readout. */
    fp_widget *flat = fp_gauge_new(root);
    flat->height = 1;
    flat->width = 20;
    fp_gauge_set(flat, 0.5);
    for (int i = 0; i < 80; i++) step(app, 16);
    CHECK(screen_has(app, "50%"));
    fp_app_free(app);
}

static void test_skin_gradient_shadow_and_glow(void) {
    fp_app *app = fp_app_new_headless(40, 12);
    fp_widget *root = fp_app_root(app);
    fp_widget_set_colors(root, FP_RGB(255, 255, 255), FP_RGB(4, 4, 6));
    fp_widget *card = fp_box_new(root);
    fp_widget_set_border(card, FP_BORDER_ROUNDED, FP_NOCOLOR);
    fp_widget_set_colors(card, FP_RGB(240, 240, 240), FP_RGB(20, 20, 28));
    fp_widget_set_bg_gradient(card, FP_RGB(90, 40, 140));
    fp_widget_set_border_gradient(card, FP_RGB(0, 200, 255));
    fp_widget_set_shadow(card, 1);
    card->height = 8;
    card->pad_glow = 1;
    fp_app_step(app, 16, NULL);

    fp_style top, bottom;
    fp_app_cell(app, 5, 1, &top);
    fp_app_cell(app, 5, 6, &bottom);
    CHECK(top.bg.set && bottom.bg.set);
    CHECK(bottom.bg.b > top.bg.b);        /* gradient runs from bg to bg_grad */

    /* Border gradient: top and bottom border cells differ in hue. */
    fp_style bt, bb;
    fp_app_cell(app, 5, 0, &bt);
    fp_app_cell(app, 5, 7, &bb);
    CHECK(bt.fg.set && bb.fg.set);
    CHECK_INT(bt.fg.r == bb.fg.r && bt.fg.g == bb.fg.g && bt.fg.b == bb.fg.b, 0);

    /* Focus lifts the border towards the accent colour. */
    card->focusable = 1;
    fp_widget_focus(card);
    for (int i = 0; i < 60; i++) step(app, 16);
    fp_style focused_border;
    fp_app_cell(app, 5, 0, &focused_border);
    CHECK(focused_border.fg.set);
    CHECK_INT(focused_border.fg.r == bt.fg.r && focused_border.fg.g == bt.fg.g &&
              focused_border.fg.b == bt.fg.b, 0);
    fp_app_free(app);
}

static void touch_from_draw(fp_widget *w, fp_canvas *c, fp_rect in) {
    (void)c; (void)in;
    static int n;
    if (n++ == 0) fp_widget_invalidate(w);   /* asks for a second frame */
}

static void test_invalidate_during_draw(void) {
    fp_app *app = fp_app_new_headless(20, 4);
    fp_widget *root = fp_app_root(app);
    fp_widget *w = fp_custom_new(root, touch_from_draw, NULL);
    w->height = 4;
    fp_app_step(app, 16, NULL);
    /* Redraw requests made while drawing survive into the next frame. */
    CHECK_INT(app->frames >= 1, 1);
    fp_app_request_frame(app);        /* public entry point, must not crash */
    fp_widget_invalidate(NULL);       /* null-safe */
    fp_app_step(app, 16, NULL);
    CHECK_INT(app->frames >= 2, 1);
    fp_app_free(app);
}

/* ---- runner -------------------------------------------------------------- */

typedef void (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_case;
#define T(f) { #f, f }

static const test_case tests[] = {
    T(test_flex_shrink_and_min), T(test_min_max_limits), T(test_label_wrap),
    T(test_scroll_container), T(test_wheel_scrolls), T(test_overlay_absolute),
    T(test_modal_traps_focus_and_dismisses), T(test_toast_shows_and_expires),
    T(test_tabs), T(test_table), T(test_textarea_editing), T(test_keyed_sync),
    T(test_scope_frees_owned_signals), T(test_widget_scope_is_freed_with_widget),
    T(test_spring_settles_and_overshoots), T(test_timeline_sequence), T(test_oklab_blend),
    T(test_bracketed_paste), T(test_focus_and_kitty_keys), T(test_hover_events),
    T(test_widths), T(test_combining_mark_attaches), T(test_color_depth_16),
    T(test_post_from_thread), T(test_canvas_primitives), T(test_braille_canvas),
    T(test_braille_resize_and_reuse), T(test_sparkline_gauge_chart_draw),
    T(test_gauge_eases_and_compact_fallback), T(test_skin_gradient_shadow_and_glow),
    T(test_invalidate_during_draw),
};

int main(void) {
    int failed_tests = 0;
    size_t n = sizeof tests / sizeof tests[0];
    for (size_t i = 0; i < n; i++) {
        g_current_failed = 0;
        tests[i].fn();
        if (g_current_failed) {
            failed_tests++;
            printf("[FAIL] %s\n", tests[i].name);
        } else {
            printf("[ ok ] %s\n", tests[i].name);
        }
    }
    printf("\n%zu tests, %d failed, %d checks, %d check failures\n",
           n, failed_tests, g_checks, g_failed);
    return failed_tests ? 1 : 0;
}
