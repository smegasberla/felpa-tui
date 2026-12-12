#define _DEFAULT_SOURCE
/* OpenCode terminal UI rebuilt with felpa.
 *
 * Screens (matching the reference screenshots):
 *   home     block-font logo, prompt, hint row, MCP/plugin footer
 *   palette  "/" command list above the prompt (also Ctrl+P)
 *   model    "Select model" dialog with search and sections
 *   session  tab bar, message column, animated sidebar, prompt, status row
 *
 *   Type a message and press Enter to start a session.   "/" opens commands
 *   Ctrl+P opens commands     Shift+Tab switches agent     Esc closes overlays
 *   Up/Down move in lists     Tab completes a command      Ctrl+Q quits
 */
#include "felpa/felpa.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define C_BG       FP_RGB(20, 20, 20)
#define C_PANEL    FP_RGB(31, 31, 31)
#define C_TAB      FP_RGB(44, 44, 44)
#define C_TEXT     FP_RGB(232, 232, 232)
#define C_MUTED    FP_RGB(120, 124, 132)
#define C_BLUE     FP_RGB(78, 162, 255)
#define C_YELLOW   FP_RGB(232, 190, 110)
#define C_PINK     FP_RGB(235, 90, 150)
#define C_GREEN    FP_RGB(120, 210, 140)
#define C_LOGO_DIM FP_RGB(118, 122, 132)
#define C_LOGO_HI  FP_RGB(242, 244, 248)
#define C_LOGO_G2  FP_RGB(77, 78, 79)
#define C_LOGO_W2  FP_RGB(48, 50, 52)
#define C_BORDER   FP_RGB(58, 58, 58)
#define C_INK      FP_RGB(16, 16, 16)

#define MAX_MSGS   512
#define HOME_W     66
#define SIDE_W     30
#define BASE_TOKENS 38514
#define CTX_LIMIT  3000000
#define BAR_CP     0x258C          /* left half block: the accent bar */

typedef struct { const char *name, *desc; } cmd_t;
static const cmd_t k_cmds[] = {
    {"agents", "Switch agent"},
    {"aside", "Answer a quick side question without leaving the session"},
    {"auto-update", "Pull the latest ECC repo changes"},
    {"btw", "One-shot answer from the session"},
    {"build-fix", "Fix build and TypeScript errors"},
    {"cd", "Change working directory"},
    {"checkpoint", "Save verification state and progress"},
    {"clear", "Clear session"},
    {"code-review", "Review code for quality, security"},
    {"connect", "Connect an integration"},
    {"mcps", "Manage MCP servers"},
    {"models", "Select model"},
    {"new", "Start a new session"},
    {"plugins", "Manage plugins"},
    {"share", "Share this session"},
    {"update", "Install the latest version"},
};
#define NCMDS ((int)(sizeof k_cmds / sizeof k_cmds[0]))
#define PALETTE_ROWS 10

typedef struct { const char *name, *desc, *badge; int header; } model_t;
static const model_t k_models[] = {
    {"Favorites", NULL, NULL, 1},
    {"Big Pickle", "Default / OpenCode", "Free", 0},
    {"Recent", NULL, NULL, 1},
    {"SubQ Savant 1.4 Free", "Default / OpenCode", "Free", 0},
    {"Beam Contributor", "OpenCode Go", "Free", 0},
    {"deepseek-v4.1-flash", "Open Design", NULL, 0},
    {"Claude Haiku 5.5", "OpenCode Go", NULL, 0},
    {"glm-5.3-flash", "Open Design", NULL, 0},
    {"OpenCode Go", NULL, NULL, 1},
    {"Muse Ember 1.1", NULL, "Free", 0},
    {"SubQ Savant 1.4", NULL, "Free", 0},
    {"Iceman Contributor", NULL, "Free", 0},
    {"DeepSeek V4.1 Flash Fast", NULL, NULL, 0},
};
#define NMODELS ((int)(sizeof k_models / sizeof k_models[0]))
#define DEFAULT_MODEL 3

static const char *k_spin[] = {"\xe2\xa0\x8b", "\xe2\xa0\x99", "\xe2\xa0\xb9", "\xe2\xa0\xb8", "\xe2\xa0\xbc",
                               "\xe2\xa0\xb4", "\xe2\xa0\xa6", "\xe2\xa0\xa7", "\xe2\xa0\x87", "\xe2\xa0\x8f"};

/* Logo pixels, sampled from the reference image-7 (the real OpenCode mark): 39 units wide, 8 units tall.
 * Stored as 4 text rows; each char pair is the top and bottom unit of one half-block cell.
 * Unit codes: 0 empty, 1 gray (open), 2 white (code), 3 dark gray (inner shade), 4 darkest (inner shade). */
#define LOGO_W 39
#define LOGO_H 4
static const char *k_logo[LOGO_H] = {
    "010101010001010101000101010100010101000002020202000202020200020202220002020202",
    "110000110011000011001100001100110000110022000000002200002200220000220022000022",
    "114444110011444411001114141400114444110022333333002233332200223333220022232323",
    "101010100011101010001010101000104040100020202020002020202000202020200020202020"
};

typedef struct { int user; char *text; size_t shown; } msg_t;

typedef struct {
    fp_app *app;
    int on_session;
    fp_widget *home, *sess, *ta_home, *ta_sess;
    fp_widget *msgs, *sidebar, *popup, *dialog;
    msg_t msgs_list[MAX_MSGS];
    int nmsgs;
    double side_w, logo_t, popup_t, dlg_t;
    int pm[NCMDS], npm, pm_sel, pop_shown;
    char pm_filter[32];
    int dlg_open, dlg_sel;
    int dlg_rows[32];          /* screen row offset -> model index, -1 when not a model row */
    int scroll, scroll_max;    /* message column: lines scrolled up from the bottom */
    char dlg_query[48];
    int model;
    int busy, spin, tokens;
    bool (*orig_key)(fp_widget *self, const fp_event *ev);
} app_state;

static app_state S;

/* ---- drawing helpers ------------------------------------------------------ */

typedef struct { const char *s; fp_color fg; int attrs; } seg_t;

/* Draws one run of text and returns the x after it. With c == NULL it only measures. */
static int put(fp_canvas *c, int x, int y, const char *s, fp_color fg, fp_color bg, int attrs) {
    if (!s || !*s) return x;
    if (c) fp_canvas_text(c, x, y, s, (fp_style){fg, bg, (uint8_t)attrs}, 10000);
    return x + fp_text_width(s);
}

static int run(fp_canvas *c, int x, int y, const seg_t *g, int n, fp_color bg) {
    for (int i = 0; i < n; i++) x = put(c, x, y, g[i].s, g[i].fg, bg, g[i].attrs);
    return x;
}

static int run_w(const seg_t *g, int n) { return run(NULL, 0, 0, g, n, C_BG) ; }

static void fill(fp_canvas *c, int x, int y, int w, int h, fp_color bg) {
    if (w > 0 && h > 0) fp_canvas_fill(c, (fp_rect){x, y, w, h}, bg);
}

/* Word-wraps s[0..n) into width w. Draws when c is set; always returns the row count. */
static void wrap_emit(fp_canvas *c, int x, int y, const char *line, fp_color fg, fp_color bg, int attrs, int w) {
    if (c) fp_canvas_text(c, x, y, line, (fp_style){fg, bg, (uint8_t)attrs}, w);
}

static int wrap_text(fp_canvas *c, int x, int y, int w, const char *s, size_t n,
                     fp_color fg, fp_color bg, int attrs) {
    char line[1024];
    int ll = 0, rows = 0;
    line[0] = '\0';
    if (w < 1) w = 1;
    size_t i = 0;
    for (;;) {
        size_t ws = i;
        while (i < n && s[i] != ' ' && s[i] != '\n') i++;
        size_t wl = i - ws;
        if (wl > 0) {
            char word[512];
            size_t cw = wl < sizeof word - 1 ? wl : sizeof word - 1;
            memcpy(word, s + ws, cw);
            word[cw] = '\0';
            int ww = fp_text_width(word);
            if (ll && fp_text_width(line) + 1 + ww > w) {
                wrap_emit(c, x, y + rows, line, fg, bg, attrs, w);
                rows++;
                ll = 0;
                line[0] = '\0';
            }
            if (ll && (size_t)ll + 1 < sizeof line) line[ll++] = ' ';
            if ((size_t)ll + cw < sizeof line - 1) {
                memcpy(line + ll, word, cw);
                ll += (int)cw;
                line[ll] = '\0';
            }
        }
        if (i >= n) break;
        if (s[i] == '\n') {
            wrap_emit(c, x, y + rows, line, fg, bg, attrs, w);
            rows++;
            ll = 0;
            line[0] = '\0';
        }
        i++;
    }
    if (ll > 0 || rows == 0) {
        wrap_emit(c, x, y + rows, line, fg, bg, attrs, w);
        rows++;
    }
    return rows;
}

static void fmt_commas(char *out, size_t cap, long v) {
    char raw[32];
    snprintf(raw, sizeof raw, "%ld", v);
    int n = (int)strlen(raw), o = 0;
    for (int i = 0; i < n && (size_t)o + 2 < cap; i++) {
        if (i > 0 && (n - i) % 3 == 0) out[o++] = ',';
        out[o++] = raw[i];
    }
    out[o] = '\0';
}

static int icontains(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    if (nl == 0) return 1;
    for (; *hay; hay++) {
        size_t k = 0;
        while (k < nl && hay[k] && tolower((unsigned char)hay[k]) == tolower((unsigned char)needle[k])) k++;
        if (k == nl) return 1;
    }
    return 0;
}

static fp_widget *active_ta(void) { return S.on_session ? S.ta_sess : S.ta_home; }

static const char *model_name(void) { return k_models[S.model].name; }

/* ---- command palette ----------------------------------------------------- */

/* Recomputes the palette from the prompt text. Returns true when it should be shown. */
static int palette_update(const char *text) {
    S.npm = 0;
    if (!text || text[0] != '/') return 0;
    const char *f = text + 1;
    if (strchr(f, ' ') || strchr(f, '\n')) return 0;
    if (strcmp(f, S.pm_filter) != 0) {
        snprintf(S.pm_filter, sizeof S.pm_filter, "%s", f);
        S.pm_sel = 0;
    }
    for (int i = 0; i < NCMDS; i++)
        if (strncmp(k_cmds[i].name, f, strlen(f)) == 0) S.pm[S.npm++] = i;
    if (S.npm == 0) return 0;
    if (S.pm_sel >= S.npm) S.pm_sel = 0;
    return 1;
}

static int prefix_width(const char *s, size_t n) {
    char t[256];
    if (n >= sizeof t) n = sizeof t - 1;
    memcpy(t, s, n);
    t[n] = '\0';
    return fp_text_width(t);
}

/* Shortens buf to maxw cells, cutting at a word boundary and adding an ellipsis. */
static void fit_text(char *buf, size_t cap, int maxw) {
    size_t n = strlen(buf);
    if (prefix_width(buf, n) <= maxw) return;
    while (n > 0 && prefix_width(buf, n) > maxw - 1) n--;
    while (n > 0 && buf[n - 1] != ' ') n--;
    while (n > 0 && buf[n - 1] == ' ') n--;
    buf[n] = '\0';
    if (n + 4 < cap) strcat(buf, "\xe2\x80\xa6");
}

static void palette_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    fill(c, in.x, in.y, in.w, in.h, C_PANEL);
    int top = S.pm_sel >= in.h ? S.pm_sel - in.h + 1 : 0;
    for (int row = 0; row < in.h && top + row < S.npm; row++) {
        int idx = S.pm[top + row];
        int y = in.y + row;
        int selected = top + row == S.pm_sel;
        fp_color fg = selected ? C_INK : C_TEXT;
        fp_color desc_fg = selected ? C_INK : C_MUTED;
        if (selected) fill(c, in.x, y, in.w, 1, C_BLUE);
        char name[40];
        snprintf(name, sizeof name, "/%s", k_cmds[idx].name);
        put(c, in.x + 2, y, name, fg, selected ? C_BLUE : C_PANEL, FP_BOLD);
        int dx = in.x + 18;
        if (in.w > 20) {
            /* truncate the description to what fits */
            char desc[160];
            snprintf(desc, sizeof desc, "%s", k_cmds[idx].desc);
            fit_text(desc, sizeof desc, in.x + in.w - dx - 1);
            put(c, dx, y, desc, desc_fg, selected ? C_BLUE : C_PANEL, 0);
        }
    }
}

static void run_command(int idx);

static bool palette_mouse(fp_widget *self, const fp_event *ev) {
    if (ev->motion == 0 && ev->button == FP_MOUSE_WHEEL_UP) {
        if (S.pm_sel > 0) S.pm_sel--;
        return true;
    }
    if (ev->motion == 0 && ev->button == FP_MOUSE_WHEEL_DOWN) {
        if (S.pm_sel + 1 < S.npm) S.pm_sel++;
        return true;
    }
    int h = self->rect.h;
    int top = S.pm_sel >= h ? S.pm_sel - h + 1 : 0;
    int row = ev->my - self->rect.y;
    if (row < 0 || row >= h || top + row >= S.npm) return true;
    int idx = top + row;
    if (ev->motion) {                       /* hover */
        S.pm_sel = idx;
        return true;
    }
    if (ev->button == FP_MOUSE_LEFT && ev->pressed) {
        int cmd = S.pm[idx];
        fp_textarea_set(active_ta(), "");
        run_command(cmd);
    }
    return true;
}

/* ---- model dialog -------------------------------------------------------- */

static int dlg_visible(int i) {
    if (k_models[i].header) return S.dlg_query[0] == '\0';
    return icontains(k_models[i].name, S.dlg_query);
}

static void dlg_first_visible(void) {
    for (int i = 0; i < NMODELS; i++)
        if (!k_models[i].header && dlg_visible(i)) { S.dlg_sel = i; return; }
}

static void dlg_move(int d) {
    int i = S.dlg_sel;
    for (int step = 0; step < NMODELS; step++) {
        i = (i + d + NMODELS) % NMODELS;
        if (!k_models[i].header && dlg_visible(i)) { S.dlg_sel = i; return; }
    }
}

static void dlg_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    fill(c, in.x, in.y, in.w, in.h, C_PANEL);
    int x = in.x + 2, right = in.x + in.w - 3;
    int y = in.y + 1;
    put(c, x, y, "Select model", C_TEXT, C_PANEL, FP_BOLD);
    put(c, right - fp_text_width("esc") + 1, y, "esc", C_MUTED, C_PANEL, 0);
    y += 2;
    if (S.dlg_query[0] == '\0') {
        fill(c, x, y, 1, 1, C_BLUE);
        put(c, x, y, "S", C_INK, C_BLUE, 0);
        put(c, x + 1, y, "earch", C_MUTED, C_PANEL, 0);
    } else {
        int e = put(c, x, y, S.dlg_query, C_TEXT, C_PANEL, 0);
        fill(c, e, y, 1, 1, C_BLUE);
    }
    y += 2;
    int first_section = 1;
    for (int r = 0; r < 32; r++) S.dlg_rows[r] = -1;
    for (int i = 0; i < NMODELS; i++) {
        if (!dlg_visible(i) && !k_models[i].header) continue;
        if (k_models[i].header) {
            if (S.dlg_query[0]) continue;
            if (!first_section) y++;
            first_section = 0;
            put(c, x, y, k_models[i].name, C_PINK, C_PANEL, FP_BOLD);
            y++;
            continue;
        }
        if (y - in.y >= 0 && y - in.y < 32) S.dlg_rows[y - in.y] = i;
        int selected = i == S.dlg_sel;
        fp_color bg = selected ? C_BLUE : C_PANEL;
        fp_color fg = selected ? C_INK : C_TEXT;
        fp_color muted = selected ? C_INK : C_MUTED;
        fill(c, in.x + 1, y, in.w - 2, 1, bg);
        if (i == S.model) put(c, x, y, "\xe2\x97\x8f", fg, bg, 0);   /* filled dot: current model */
        int e = put(c, x + 3, y, k_models[i].name, fg, bg, 0);
        if (k_models[i].desc) e = put(c, e + 2, y, k_models[i].desc, muted, bg, 0);
        if (k_models[i].badge) put(c, right - fp_text_width(k_models[i].badge) + 1, y, k_models[i].badge, muted, bg, 0);
        y++;
    }
    /* footer row, two lines above the bottom edge */
    int fy = in.y + in.h - 2;
    seg_t g[] = {{"Connect an integration ", C_MUTED, 0}, {"ctrl+a", C_TEXT, 0}, {"  Favorite ", C_MUTED, 0}, {"ctrl+f", C_TEXT, 0}};
    run(c, x, fy, g, 4, C_PANEL);
}

static void dlg_close(void) {
    S.dlg_open = 0;
    fp_widget_set_visible(S.dialog, 0);
    fp_app_dismiss_modal(S.app);
}

static void dlg_open(void) {
    S.dlg_open = 1;
    S.dlg_sel = S.model;
    S.dlg_query[0] = '\0';
    fp_widget_set_visible(S.dialog, 1);
    fp_app_set_modal(S.app, S.dialog);
    fp_widget_focus(S.dialog);
    fp_tween_from(&S.dlg_t, 0, 1, 180, FP_EASE_OUT_CUBIC, NULL, NULL);
}

static bool dlg_mouse(fp_widget *self, const fp_event *ev) {
    if (ev->motion == 0 && ev->button == FP_MOUSE_WHEEL_UP) { dlg_move(-1); return true; }
    if (ev->motion == 0 && ev->button == FP_MOUSE_WHEEL_DOWN) { dlg_move(1); return true; }
    int row = ev->my - self->rect.y;
    int idx = (row >= 0 && row < 32) ? S.dlg_rows[row] : -1;
    if (idx < 0) return true;
    if (ev->motion) {
        S.dlg_sel = idx;
        return true;
    }
    if (ev->button == FP_MOUSE_LEFT && ev->pressed) {
        S.model = idx;
        dlg_close();
        fp_app_toast(S.app, model_name(), 1500);
    }
    return true;
}

static bool dlg_key(fp_widget *self, const fp_event *ev) {
    (void)self;
    if (ev->type != FP_EV_KEY) return true;
    switch (ev->key) {
    case FP_KEY_ESC:
        dlg_close();
        return true;
    case FP_KEY_UP:   dlg_move(-1); return true;
    case FP_KEY_DOWN: dlg_move(1);  return true;
    case FP_KEY_ENTER:
        S.model = S.dlg_sel;
        dlg_close();
        fp_app_toast(S.app, model_name(), 1500);
        return true;
    case FP_KEY_BACKSPACE: {
        size_t n = strlen(S.dlg_query);
        if (n) S.dlg_query[n - 1] = '\0';
        dlg_first_visible();
        return true;
    }
    case FP_KEY_CHAR: {
        if (ev->mods & FP_MOD_CTRL) return true;
        if (ev->cp < 0x20 || ev->cp > 0x7e) return true;
        size_t n = strlen(S.dlg_query);
        if (n + 1 < sizeof S.dlg_query) {
            S.dlg_query[n] = (char)ev->cp;
            S.dlg_query[n + 1] = '\0';
        }
        dlg_first_visible();
        return true;
    }
    default:
        return true;   /* modal: swallow everything else */
    }
}

/* ---- messages and session ------------------------------------------------ */

static void add_msg(int user, const char *text) {
    if (S.nmsgs >= MAX_MSGS) return;
    msg_t *m = &S.msgs_list[S.nmsgs++];
    m->user = user;
    m->text = strdup(text);
    m->shown = user ? strlen(text) : 0;   /* assistant text types out */
}

static void clear_msgs(void) {
    for (int i = 0; i < S.nmsgs; i++) free(S.msgs_list[i].text);
    S.nmsgs = 0;
    S.busy = 0;
}

static const char *reply_for(const char *text) {
    char low[256];
    size_t n = strlen(text);
    if (n >= sizeof low) n = sizeof low - 1;
    for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)text[i]);
    low[n] = '\0';
    if (strstr(low, "hello") || strcmp(low, "hi") == 0)
        return "Hello! How can I help you today?";
    return "Got it. I will read the affected files first, make the smallest change that fixes it, and then run the tests.";
}

static void msg_draw_h(fp_canvas *c, const msg_t *m, int x, int y, int w, int *rows_out) {
    size_t len = m->shown < strlen(m->text) ? m->shown : strlen(m->text);
    if (m->user) {
        int rows = wrap_text(NULL, 0, 0, w - 4, m->text, len, C_TEXT, C_PANEL, 0);
        if (c) {
            fill(c, x, y, w, rows + 2, C_PANEL);
            for (int r = 0; r < rows + 2; r++) put(c, x, y + r, "\xe2\x96\x8c", C_BLUE, C_PANEL, 0);
            wrap_text(c, x + 2, y + 1, w - 4, m->text, len, C_TEXT, C_PANEL, 0);
        }
        if (rows_out) *rows_out = rows + 3;   /* box + gap */
        return;
    }
    int rows = wrap_text(NULL, 0, 0, w - 2, m->text, len, C_TEXT, C_BG, 0);
    if (c) {
        wrap_text(c, x + 2, y, w - 2, m->text, len, C_TEXT, C_BG, 0);
        if (len >= strlen(m->text)) {
            seg_t g[] = {{"Build", C_BLUE, 0}, {" \xc2\xb7 ", C_MUTED, 0}, {model_name(), C_TEXT, 0},
                         {" \xc2\xb7 1.1s \xc2\xb7 10.1 tok/s", C_MUTED, 0}};
            run(c, x + 2, y + rows + 1, g, 4, C_BG);
        }
    }
    if (rows_out) *rows_out = rows + 3;
}

static void msgs_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    int total = 0;
    for (int i = 0; i < S.nmsgs; i++) {
        int r = 0;
        msg_draw_h(NULL, &S.msgs_list[i], in.x, 0, in.w, &r);
        total += r;
    }
    S.scroll_max = total > in.h ? total - in.h : 0;
    if (S.scroll > S.scroll_max) S.scroll = S.scroll_max;
    int y = in.y - (S.scroll_max - S.scroll);
    fp_rect saved = fp_canvas_set_clip(c, in);
    for (int i = 0; i < S.nmsgs; i++) {
        int r = 0;
        msg_draw_h(c, &S.msgs_list[i], in.x + 1, y, in.w - 2, &r);
        y += r;
    }
    fp_canvas_set_clip(c, saved);
}

static bool msgs_mouse(fp_widget *self, const fp_event *ev) {
    (void)self;
    if (ev->motion) return false;
    if (ev->button == FP_MOUSE_WHEEL_UP) {
        S.scroll += 3;
        if (S.scroll > S.scroll_max) S.scroll = S.scroll_max;
        return true;
    }
    if (ev->button == FP_MOUSE_WHEEL_DOWN) {
        S.scroll -= 3;
        if (S.scroll < 0) S.scroll = 0;
        return true;
    }
    return false;
}

static void go_session(void) {
    S.on_session = 1;
    fp_widget_set_visible(S.home, 0);
    fp_widget_set_visible(S.sess, 1);
    fp_tween_from(&S.side_w, 0, SIDE_W, 320, FP_EASE_OUT_CUBIC, NULL, NULL);
    fp_widget_focus(S.ta_sess);
}

static void send_message(const char *text) {
    if (!S.on_session) go_session();
    add_msg(1, text);
    add_msg(0, reply_for(text));
    S.scroll = 0;
    S.busy = 1;
    S.tokens += (int)strlen(text) / 4 + 120;
}

/* ---- prompts ------------------------------------------------------------- */

static void clear_prompt_cb(fp_app *app, void *ctx) {
    (void)app;
    fp_textarea_set((fp_widget *)ctx, "");
}

static void on_submit(fp_widget *self) {
    const char *t = fp_textarea_get(self);
    if (!t) return;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", t);
    size_t n = strlen(buf);
    while (n && isspace((unsigned char)buf[n - 1])) buf[--n] = '\0';
    size_t lead = 0;
    while (buf[lead] == ' ') lead++;
    memmove(buf, buf + lead, strlen(buf + lead) + 1);
    if (buf[0] == '\0') return;
    if (buf[0] == '/' && palette_update(buf) && S.npm > 0 && !strchr(buf, ' ')) {
        run_command(S.pm[S.pm_sel]);
    } else {
        send_message(buf);
    }
    fp_app_post(S.app, clear_prompt_cb, self);
}

static void run_command(int idx) {
    const char *name = k_cmds[idx].name;
    if (strcmp(name, "models") == 0) {
        dlg_open();
    } else if (strcmp(name, "clear") == 0 || strcmp(name, "new") == 0) {
        clear_msgs();
        if (strcmp(name, "new") == 0) fp_app_toast(S.app, "New session", 1200);
    } else {
        char msg[120];
        snprintf(msg, sizeof msg, "/%s: %s", name, k_cmds[idx].desc);
        fp_app_toast(S.app, msg, 1500);
    }
}

static bool prompt_key(fp_widget *self, const fp_event *ev) {
    if (ev->type == FP_EV_KEY) {
        if (ev->key == FP_KEY_CHAR && (ev->mods & FP_MOD_CTRL) && ev->cp == 'p') {
            fp_textarea_set(self, "/");
            return true;
        }
        if (ev->key == FP_KEY_BACKTAB) {
            fp_app_toast(S.app, "Agent: Build", 1200);
            return true;
        }
        if (palette_update(fp_textarea_get(self))) {
            if (ev->key == FP_KEY_UP || ev->key == FP_KEY_DOWN) {
                int d = ev->key == FP_KEY_UP ? -1 : 1;
                S.pm_sel = (S.pm_sel + d + S.npm) % S.npm;
                return true;
            }
            if (ev->key == FP_KEY_ENTER && !(ev->mods & FP_MOD_SHIFT)) {
                int idx = S.pm[S.pm_sel];
                fp_textarea_set(self, "");
                run_command(idx);
                return true;
            }
            if (ev->key == FP_KEY_TAB) {
                char buf[64];
                snprintf(buf, sizeof buf, "/%s ", k_cmds[S.pm[S.pm_sel]].name);
                fp_textarea_set(self, buf);
                return true;
            }
            if (ev->key == FP_KEY_ESC) {
                fp_textarea_set(self, "");
                return true;
            }
        }
    }
    return S.orig_key ? S.orig_key(self, ev) : false;
}

static void promptbox_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)in;
    fill(c, self->rect.x, self->rect.y, self->rect.w, self->rect.h, C_PANEL);
    for (int y = self->rect.y; y < self->rect.y + self->rect.h; y++)
        put(c, self->rect.x, y, "\xe2\x96\x8c", C_BLUE, C_PANEL, 0);
}

static void prompt_meta_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    fill(c, in.x, in.y, in.w, in.h, C_PANEL);
    seg_t g[] = {
        {"Build", C_BLUE, 0}, {" \xc2\xb7 ", C_MUTED, 0}, {model_name(), C_TEXT, 0},
        {" ", C_TEXT, 0}, {k_models[S.model].desc ? k_models[S.model].desc : "", C_MUTED, 0},
        {" \xc2\xb7 ", C_MUTED, 0}, {"max", C_YELLOW, 0},
    };
    run(c, in.x, in.y, g, 7, C_PANEL);
}

static fp_widget *make_prompt(fp_widget *parent, const char *placeholder, fp_widget **ta_out) {
    fp_widget *box = fp_custom_new(parent, promptbox_draw, NULL);
    box->dir = FP_COL;
    box->pad_t = 1;
    box->pad_l = 2;
    box->pad_r = 1;
    fp_widget *ta = fp_textarea_new(box, placeholder);
    fp_widget_set_size(ta, 0, 1);
    fp_widget_set_colors(ta, C_TEXT, C_PANEL);
    fp_textarea_set_submit(ta, true);
    ta->on_action = on_submit;
    S.orig_key = ta->on_key;
    ta->on_key = prompt_key;
    fp_widget *meta = fp_custom_new(box, prompt_meta_draw, NULL);
    fp_widget_set_size(meta, 0, 1);
    fp_widget_set_colors(meta, C_TEXT, C_PANEL);
    *ta_out = ta;
    return box;
}

/* ---- home screen --------------------------------------------------------- */

static fp_color logo_color(int code) {
    fp_color base;
    switch (code) {
    case 1: base = C_LOGO_DIM; break;
    case 2: base = C_LOGO_HI; break;
    case 3: base = C_LOGO_G2; break;
    case 4: base = C_LOGO_W2; break;
    default: return C_BG;
    }
    return fp_color_lerp_oklab(C_BG, base, S.logo_t);
}

static void logo_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    int x = in.x + (in.w - LOGO_W) / 2;
    for (int row = 0; row < LOGO_H; row++) {
        for (int col = 0; col < LOGO_W; col++) {
            int top = k_logo[row][2 * col] - '0';
            int bot = k_logo[row][2 * col + 1] - '0';
            if (!top && !bot) continue;
            fp_color tc = logo_color(top), bc = logo_color(bot);
            int cx = x + col, cy = in.y + row;
            if (top && bot && top == bot) put(c, cx, cy, "\xe2\x96\x88", tc, C_BG, 0);     /* full block */
            else if (top && !bot) put(c, cx, cy, "\xe2\x96\x80", tc, C_BG, 0);             /* upper half */
            else if (!top && bot) put(c, cx, cy, "\xe2\x96\x84", bc, C_BG, 0);             /* lower half */
            else put(c, cx, cy, "\xe2\x96\x80", tc, bc, 0);                              /* two colors */
        }
    }
}

static void update_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    seg_t g[] = {{"/update", C_BLUE, 0}, {" to install v2.5.1", C_MUTED, 0}};
    int w = run_w(g, 2);
    run(c, in.x + (in.w - w) / 2, in.y, g, 2, C_BG);
}

static void hint_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    put(c, in.x, in.y, "~", C_MUTED, C_BG, 0);
    seg_t g[] = {{"shift+tab", C_TEXT, FP_BOLD}, {" agents", C_MUTED, 0}, {"   ", C_MUTED, 0},
                 {"ctrl+p", C_TEXT, FP_BOLD}, {" commands", C_MUTED, 0}};
    int w = run_w(g, 5);
    run(c, in.x + in.w - w, in.y, g, 5, C_BG);
}

static void footer_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    seg_t g[] = {{"\xe2\x8a\x99 ", C_PINK, 0}, {"2 MCP failed", C_TEXT, 0}, {" /mcps", C_MUTED, 0},
                 {"   ", C_MUTED, 0}, {"\xe2\x8a\x99 ", C_PINK, 0}, {"4 plugins failed", C_TEXT, 0},
                 {" /plugins", C_MUTED, 0}};
    run(c, in.x + 1, in.y, g, 7, C_BG);
    put(c, in.x + in.w - fp_text_width("2.2.7") - 1, in.y, "2.2.7", C_MUTED, C_BG, 0);
}

/* ---- session chrome ------------------------------------------------------ */

static void tabs_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    fill(c, in.x, in.y, in.w, 1, C_BG);
    int w = fp_text_width(" \xe2\x80\xa2 New session ") ;
    fill(c, in.x, in.y, w, 1, C_TAB);
    int x = put(c, in.x, in.y, " ", C_TEXT, C_TAB, 0);
    x = put(c, x, in.y, "\xe2\x80\xa2", C_PINK, C_TAB, 0);
    x = put(c, x, in.y, " New session ", C_TEXT, C_TAB, FP_BOLD);
    put(c, x + 1, in.y, "+", C_MUTED, C_BG, 0);
}

static void status_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    fill(c, in.x, in.y, in.w, 1, C_BG);
    put(c, in.x + 1, in.y, "~", C_MUTED, C_BG, 0);
    if (S.busy) {
        int idx = (S.spin / 4) % 10;
        int e = put(c, in.x + 4, in.y, k_spin[idx], C_BLUE, C_BG, 0);
        put(c, e + 1, in.y, "generating", C_MUTED, C_BG, 0);
    }
    char tok[32], pct[16];
    long total = BASE_TOKENS + S.tokens;
    snprintf(pct, sizeof pct, "%ld%%", total * 100 / CTX_LIMIT < 1 ? 1 : total * 100 / CTX_LIMIT);
    snprintf(tok, sizeof tok, "%.1fK (%s)", total / 1000.0, pct);
    seg_t g[] = {{tok, C_MUTED, 0}, {"  ", C_MUTED, 0}, {"ctrl+p", C_TEXT, FP_BOLD}, {" commands", C_MUTED, 0}};
    int w = run_w(g, 4);
    run(c, in.x + in.w - w - 1, in.y, g, 4, C_BG);
}

static void sidebar_draw(fp_widget *self, fp_canvas *c, fp_rect in) {
    (void)self;
    fill(c, in.x, in.y, in.w, in.h, C_BG);
    if (in.w < 12) return;
    int x = in.x + 2, w = in.w - 4, y = in.y + 1;
    char title[96];
    snprintf(title, sizeof title, "New session - %s", "2026-12-12T08:17:40.657Z");
    y += wrap_text(c, x, y, w, title, strlen(title), C_TEXT, C_BG, FP_BOLD) + 1;
    put(c, x, y++, "Context", C_TEXT, C_BG, FP_BOLD);
    char tok[64];
    long total = BASE_TOKENS + S.tokens;
    char num[32];
    fmt_commas(num, sizeof num, total);
    snprintf(tok, sizeof tok, "%s tokens", num);
    put(c, x, y++, tok, C_MUTED, C_BG, 0);
    long pct = total * 100 / CTX_LIMIT;
    snprintf(tok, sizeof tok, "%ld%% used", pct < 1 ? 1 : pct);
    put(c, x, y++, tok, C_MUTED, C_BG, 0);
    y++;
    put(c, x, y++, "\xe2\x96\xbc MCP", C_TEXT, C_BG, FP_BOLD);
    struct { const char *name, *state; fp_color col; } mcp[] = {
        {"blender", "Error", C_PINK}, {"blockbench", "Error", C_PINK}, {"rea", "Connected", C_GREEN}};
    for (int i = 0; i < 3; i++) {
        put(c, x, y, "\xe2\x80\xa2", mcp[i].col, C_BG, 0);
        put(c, x + 2, y, mcp[i].name, C_TEXT, C_BG, FP_BOLD);
        put(c, x + w - fp_text_width(mcp[i].state), y, mcp[i].state, mcp[i].col, C_BG, 0);
        y++;
    }
    put(c, x - 1, in.y + in.h - 1, "~", C_MUTED, C_BG, 0);
}

/* ---- palette placement and tick ---------------------------------------- */

static void tick(void *ctx) {
    (void)ctx;
    S.spin++;
    if (S.busy && S.nmsgs > 0 && !S.msgs_list[S.nmsgs - 1].user) {
        msg_t *m = &S.msgs_list[S.nmsgs - 1];
        m->shown += 3;
        size_t len = strlen(m->text);
        if (m->shown >= len) {
            m->shown = len;
            S.busy = 0;
        }
    }
    fp_widget_set_size(S.sidebar, (int)(S.side_w + 0.5), 0);

    fp_widget *ta = active_ta();
    int vis = palette_update(fp_textarea_get(ta)) != 0 && !S.dlg_open;
    if (vis && !S.pop_shown) fp_tween_from(&S.popup_t, 0, 1, 160, FP_EASE_OUT_CUBIC, NULL, NULL);
    if (!vis) {
        fp_tween_cancel(&S.popup_t);
        S.popup_t = 0;
    }
    S.pop_shown = vis;
    fp_widget_set_visible(S.popup, vis);
    if (vis) {
        fp_widget *box = ta->parent;
        int rows = S.npm < PALETTE_ROWS ? S.npm : PALETTE_ROWS;
        int shown = (int)(rows * S.popup_t + 0.999);
        if (shown < 1) shown = 1;
        fp_widget_set_absolute(S.popup, box->rect.x, box->rect.y - shown);
        fp_widget_set_size(S.popup, box->rect.w, shown);
    }
}

/* ---- layout -------------------------------------------------------------- */

static void build_ui(void) {
    fp_app *app = S.app;
    fp_theme t = fp_theme_dark();
    t.bg = C_BG; t.surface = C_PANEL; t.text = C_TEXT; t.muted = C_MUTED;
    t.accent = C_BLUE; t.accent2 = C_YELLOW; t.success = C_GREEN; t.warning = C_YELLOW;
    t.danger = C_PINK; t.border = C_BORDER;
    fp_app_set_theme(app, t);

    fp_widget *root = fp_app_root(app);
    root->dir = FP_COL;
    fp_widget_set_colors(root, C_TEXT, C_BG);

    /* home */
    S.home = fp_box_new(root);
    S.home->grow = 1;
    S.home->dir = FP_COL;
    fp_widget *top = fp_box_new(S.home);
    top->grow = 1;
    fp_widget *logo = fp_custom_new(S.home, logo_draw, NULL);
    fp_widget_set_size(logo, LOGO_W, LOGO_H);
    logo->align = FP_ALIGN_CENTER;
    fp_widget *upd = fp_custom_new(S.home, update_draw, NULL);
    fp_widget_set_size(upd, HOME_W, 1);
    upd->align = FP_ALIGN_CENTER;
    fp_widget *gap = fp_box_new(S.home);
    fp_widget_set_size(gap, 0, 1);
    fp_widget *home_prompt = make_prompt(S.home, "Ask anything\xe2\x80\xa6 \"Fix broken tests\"", &S.ta_home);
    fp_widget_set_size(home_prompt, HOME_W, 4);
    home_prompt->align = FP_ALIGN_CENTER;
    fp_widget *hint = fp_custom_new(S.home, hint_draw, NULL);
    fp_widget_set_size(hint, HOME_W, 1);
    hint->align = FP_ALIGN_CENTER;
    fp_widget *bottom = fp_box_new(S.home);
    bottom->grow = 1;
    fp_widget *footer = fp_custom_new(S.home, footer_draw, NULL);
    fp_widget_set_size(footer, 0, 1);
    (void)top; (void)bottom;

    /* session */
    S.sess = fp_box_new(root);
    S.sess->grow = 1;
    S.sess->dir = FP_ROW;
    S.sess->visible = 0;
    fp_widget *left = fp_box_new(S.sess);
    left->grow = 1;
    left->dir = FP_COL;
    left->pad_l = 2;
    left->pad_r = 2;
    fp_widget *tabs = fp_custom_new(left, tabs_draw, NULL);
    fp_widget_set_size(tabs, 0, 1);
    S.msgs = fp_custom_new(left, msgs_draw, NULL);
    S.msgs->grow = 1;
    S.msgs->on_mouse = msgs_mouse;
    fp_widget *sess_prompt = make_prompt(left, NULL, &S.ta_sess);
    fp_widget_set_size(sess_prompt, 0, 4);
    fp_widget *status = fp_custom_new(left, status_draw, NULL);
    fp_widget_set_size(status, 0, 1);
    S.sidebar = fp_custom_new(S.sess, sidebar_draw, NULL);
    fp_widget_set_size(S.sidebar, 0, 0);

    /* overlay layer: palette and the model dialog */
    S.popup = fp_custom_new(fp_app_overlay(app), palette_draw, NULL);
    S.popup->on_mouse = palette_mouse;
    fp_widget_set_visible(S.popup, 0);
    S.dialog = fp_custom_new(fp_app_overlay(app), dlg_draw, NULL);
    fp_widget_set_size(S.dialog, 60, 23);
    fp_widget_set_centered(S.dialog);
    S.dialog->focusable = 1;
    S.dialog->on_key = dlg_key;
    S.dialog->on_mouse = dlg_mouse;
    fp_widget_set_visible(S.dialog, 0);

    S.model = DEFAULT_MODEL;
    fp_tween_from(&S.logo_t, 0, 1, 700, FP_EASE_OUT_CUBIC, NULL, NULL);
    fp_widget_focus(S.ta_home);
    (void)tabs; (void)status; (void)footer; (void)sess_prompt;
}

int main(void) {
    S.app = fp_app_new();
    if (!S.app) return 1;
    build_ui();
    fp_timer_every(S.app, 16, tick, NULL);
    int rc = fp_app_run(S.app);
    clear_msgs();
    fp_app_free(S.app);
    return rc < 0 ? 1 : 0;
}
