/* felpa files - a two-pane terminal file manager built entirely on felpa.
 *
 *   j/k, arrows     move          Enter / l   open (dir: descend, file: view)
 *   h / Backspace   parent        g / G       first / last
 *   /               filter        .           hidden files
 *   s / r           sort / reverse n           new folder
 *   R               rename        d           move to trash
 *   o               open externally           t  theme
 *   ?               help          q / Ctrl+Q  quit
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "felpa/felpa.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define MAXENT 8192
#define PREVIEW_LINES 400

static fp_widget *modal_box(int w, int h, const char *title, fp_color accent);

/* ---- entries -------------------------------------------------------------- */

typedef struct {
    char *name;
    unsigned long long size;
    time_t mtime;
    mode_t mode;
    unsigned char is_dir, is_link, is_exec;
} entry;

static entry g_ent[MAXENT];
static size_t g_nent;
static size_t g_view[MAXENT];      /* sorted + filtered indices */
static size_t g_nview;
static char g_cwd[PATH_MAX];

static int g_sel, g_scroll;
static int g_hidden, g_desc;
static int g_sort;                 /* 0 name, 1 size, 2 time */
static char g_filter[64];

/* ---- widgets -------------------------------------------------------------- */

static fp_app *g_app;
static fp_widget *g_list, *g_prev, *g_places, *g_disk, *g_disk_lbl;
static fp_widget *g_side_card, *g_prev_card;
static fp_widget *g_path_lbl, *g_count_lbl, *g_status, *g_filter_in, *g_files_card;
static fp_widget *g_header, *g_brand, *g_rule, *g_hints, *g_disk_title, *g_statusrow;
static fp_widget *g_prev_name, *g_prev_meta1, *g_prev_meta2;
static fp_signal *g_sel_sig;
static fp_effect *g_sel_fx;
static int g_tick_id;

/* ---- preview state -------------------------------------------------------- */

typedef struct {
    int kind;                      /* 0 empty, 1 dir, 2 text, 3 binary, 4 error */
    char **lines;
    int nlines;
    int scroll;
    long long bytes;
    char type[48];
} preview;

static preview g_pv;
static char g_modal_old[PATH_MAX];

/* ---- small helpers -------------------------------------------------------- */

static void join_path(char *out, size_t cap, const char *dir, const char *name) {
    if (!name || !name[0] || strcmp(name, ".") == 0) {
        snprintf(out, cap, "%s", dir);
        return;
    }
    size_t n = strlen(dir);
    if (n && dir[n - 1] == '/') snprintf(out, cap, "%s%s", dir, name);
    else snprintf(out, cap, "%s/%s", dir, name);
}

static void human_size(char *out, size_t cap, unsigned long long v) {
    static const char *u[] = {"B", "K", "M", "G", "T"};
    double d = (double)v;
    int i = 0;
    while (d >= 1024.0 && i < 4) { d /= 1024.0; i++; }
    if (i == 0) snprintf(out, cap, "%llu%s", v, u[0]);
    else if (d < 10.0) snprintf(out, cap, "%.1f%s", d, u[i]);
    else snprintf(out, cap, "%.0f%s", d, u[i]);
}

static void human_time(char *out, size_t cap, time_t t) {
    struct tm tm;
    if (!localtime_r(&t, &tm)) { snprintf(out, cap, "-"); return; }
    time_t now = time(NULL);
    double age = difftime(now, t);
    if (age >= 0 && age < 86400.0 && tm.tm_year == localtime(&now)->tm_year)
        strftime(out, cap, "%H:%M:%S", &tm);
    else if (age < 0 || age > 32000000.0)
        strftime(out, cap, "%Y-%m-%d", &tm);
    else strftime(out, cap, "%b %d %H:%M", &tm);
}

static void perms_string(char *out, size_t cap, mode_t m) {
    char b[11];
    b[0] = S_ISDIR(m) ? 'd' : S_ISLNK(m) ? 'l' : '-';
    const char *rwx = "rwxrwxrwx";
    for (int i = 0; i < 9; i++) b[i + 1] = (m & (1 << (8 - i))) ? rwx[i] : '-';
    if (m & S_ISUID) b[3] = 's';
    if (m & S_ISGID) b[6] = 's';
    b[10] = 0;
    snprintf(out, cap, "%s", b);
}

static void status(const char *msg) {
    if (!g_status) return;
    fp_label_set(g_status, msg);
}

/* ---- directory loading ---------------------------------------------------- */

static int g_cmp_mode;   /* 0 name, 1 size, 2 time - read by the comparator */

static int cmp_view(const void *a, const void *b) {
    size_t ia = *(const size_t *)a, ib = *(const size_t *)b;
    const entry *x = &g_ent[ia], *y = &g_ent[ib];
    if (x->is_dir != y->is_dir) return x->is_dir ? -1 : 1;   /* dirs first, always */
    int r = 0;
    switch (g_cmp_mode) {
    case 1: r = (x->size < y->size) - (x->size > y->size); break;
    case 2: r = (x->mtime < y->mtime) - (x->mtime > y->mtime); break;
    default: r = strcasecmp(x->name, y->name); break;
    }
    if (r == 0) r = strcasecmp(x->name, y->name);
    return g_desc ? -r : r;
}

static void entries_free(void) {
    for (size_t i = 0; i < g_nent; i++) free(g_ent[i].name);
    g_nent = 0;
}

static const char *selected_name(void) {
    if (g_sel < 0 || (size_t)g_sel >= g_nview) return NULL;
    return g_ent[g_view[g_sel]].name;
}

static void apply_filter_sort(void) {
    g_nview = 0;
    for (size_t i = 0; i < g_nent; i++) {
        if (!g_hidden && g_ent[i].name[0] == '.') continue;
        if (g_filter[0]) {
            /* case-insensitive substring match on the name */
            size_t fl = strlen(g_filter);
            int hit = 0;
            for (size_t k = 0; g_ent[i].name[k]; k++) {
                size_t j = 0;
                while (j < fl && g_ent[i].name[k + j] &&
                       tolower((unsigned char)g_ent[i].name[k + j]) ==
                           tolower((unsigned char)g_filter[j])) j++;
                if (j == fl) { hit = 1; break; }
            }
            if (!hit) continue;
        }
        g_view[g_nview++] = i;
    }
    g_cmp_mode = g_sort;
    qsort(g_view, g_nview, sizeof g_view[0], cmp_view);
    if ((size_t)g_sel >= g_nview) g_sel = g_nview ? (int)g_nview - 1 : 0;
    if (g_sel < 0) g_sel = 0;
}

static void load_dir(const char *path) {
    char real[PATH_MAX];
    if (!realpath(path, real)) return;
    DIR *d = opendir(real);
    if (!d) {
        char msg[PATH_MAX + 64];
        snprintf(msg, sizeof msg, "cannot open %s: %s", real, strerror(errno));
        status(msg);
        return;
    }
    char keep[NAME_MAX + 1];
    snprintf(keep, sizeof keep, "%s", selected_name() ? selected_name() : "");
    entries_free();
    snprintf(g_cwd, sizeof g_cwd, "%s", real);
    struct dirent *de;
    while ((de = readdir(d)) && g_nent < MAXENT) {
        if (strcmp(de->d_name, ".") == 0) continue;
        char full[PATH_MAX];
        join_path(full, sizeof full, g_cwd, de->d_name);
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        entry *e = &g_ent[g_nent];
        e->name = strdup(de->d_name);
        if (!e->name) break;
        e->size = (unsigned long long)st.st_size;
        e->mtime = st.st_mtime;
        e->mode = st.st_mode;
        e->is_dir = S_ISDIR(st.st_mode);
        e->is_link = S_ISLNK(st.st_mode);
        e->is_exec = !e->is_dir && (st.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH));
        g_nent++;
    }
    closedir(d);
    apply_filter_sort();
    g_sel = 0;
    g_scroll = 0;
    if (keep[0]) {
        for (size_t i = 0; i < g_nview; i++)
            if (strcmp(g_ent[g_view[i]].name, keep) == 0) { g_sel = (int)i; break; }
    }
    if (g_sel_sig) fp_signal_set(g_sel_sig, (double)g_sel + 1.0);
    fp_widget_invalidate(g_list);
}

static void set_cwd_and_load(const char *path) {
    char real[PATH_MAX];
    if (!realpath(path, real)) {
        char msg[192];
        snprintf(msg, sizeof msg, "%s: %s", path, strerror(errno));
        status(msg);
        return;
    }
    struct stat st;
    if (stat(real, &st) != 0 || !S_ISDIR(st.st_mode)) {
        status("not a directory");
        return;
    }
    load_dir(real);
}

/* ---- drawing helpers ------------------------------------------------------ */

typedef struct {
    const char *dir_icon;
} icons_t;

static void put_icon(fp_widget *w, fp_canvas *c, int x, int y, const entry *e) {
    fp_theme *t = fp_app_theme(w->app);
    fp_color col = t->muted;
    uint32_t cp = 0x00B7;                     /* middle dot for plain files */
    if (e->is_dir) { col = t->accent; cp = 0x25B8; }
    else if (e->is_link) { col = t->accent2; cp = 0x21B3; }
    else if (e->is_exec) { col = t->success; cp = 0x25C6; }
    else if (e->name[0] == '.') col = t->muted;
    fp_canvas_put(c, x, y, cp, (fp_style){col, {0}, 0});
}

/* ---- file list widget ----------------------------------------------------- */

/* Two rows of the list are chrome: the column header and its rule. */
static int list_rows(const fp_widget *w) {
    int h = w->inner.h - 2;
    return h > 0 ? h : 1;
}

static void clamp_scroll(fp_widget *w) {
    int rows = list_rows(w);
    if (g_sel < g_scroll) g_scroll = g_sel;
    if (g_sel >= g_scroll + rows) g_scroll = g_sel - rows + 1;
    if (g_scroll > (int)g_nview - rows) g_scroll = (int)g_nview - rows;
    if (g_scroll < 0) g_scroll = 0;
}

/* Drops the side panes on narrow terminals instead of clipping them. */
static void responsive(void) {
    static int last_w = -1;
    int w = 0, h = 0;
    fp_app_size(g_app, &w, &h);
    if (w == last_w) return;
    last_w = w;
    if (g_prev_card) fp_widget_set_visible(g_prev_card, w >= 100);
    if (g_side_card) fp_widget_set_visible(g_side_card, w >= 76);
}

static void list_draw(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = fp_app_theme(w->app);
    responsive();
    if (in.w < 8 || in.h < 1) return;

    if (g_nview == 0) {
        const char *msg = g_filter[0] ? "no matches" : "empty directory";
        fp_style st = {t->muted, {0}, FP_ITALIC};
        fp_canvas_text(c, in.x + 2, in.y + (in.h > 2 ? in.h / 2 : 0), msg, st, in.w - 4);
        return;
    }
    clamp_scroll(w);

    /* columns: icon | name (flex) | size (8) | modified (13) */
    int size_w = 8, time_w = 13;
    int name_w = in.w - 2 - size_w - time_w - 2;
    if (name_w < 8) { size_w = 0; time_w = 0; name_w = in.w - 2; }

    /* column header */
    fp_style hst = {t->muted, {0}, FP_BOLD};
    fp_canvas_text(c, in.x + 2, in.y, "NAME", hst, name_w);
    if (size_w) {
        int pad = size_w - 4;
        fp_canvas_text(c, in.x + 2 + name_w + (pad > 0 ? pad : 0), in.y, "SIZE", hst, size_w);
    }
    if (time_w) fp_canvas_text(c, in.x + in.w - time_w, in.y, "MODIFIED", hst, time_w);
    if (in.h > 1) {
        fp_color rule = fp_color_lerp(t->border, t->surface, 0.25);
        for (int i = 0; i < in.w; i++)
            fp_canvas_put(c, in.x + i, in.y + 1, 0x2500, (fp_style){rule, {0}, 0});
    }

    int rows = in.h - 2;
    if (rows < 1) rows = 1;
    for (int r = 0; r < rows; r++) {
        int idx = g_scroll + r;
        if (idx >= (int)g_nview) break;
        const entry *e = &g_ent[g_view[idx]];
        int y = in.y + 2 + r;
        bool sel = idx == g_sel;
        fp_color rowbg = {0};
        if (sel) {
            rowbg = w->focused ? fp_color_lerp(t->surface, t->accent, 0.42)
                               : fp_color_lerp(t->surface, t->border, 0.55);
            fp_canvas_fill(c, (fp_rect){in.x, y, in.w, 1}, rowbg);
            fp_canvas_put(c, in.x, y, 0x258C, (fp_style){t->accent2, rowbg, 0});
        }
        put_icon(w, c, in.x + 1, y, e);
        fp_color fg = sel ? t->text : (e->is_dir ? fp_color_lerp(t->text, t->accent, 0.72)
                                                 : t->muted);
        if (!sel && e->is_exec) fg = t->success;
        if (!sel && e->is_link) fg = t->accent2;
        fp_style st = {fg, rowbg, (uint8_t)(sel || e->is_dir ? FP_BOLD : 0)};
        fp_canvas_text(c, in.x + 2, y, e->name, st, name_w);
        if (size_w) {
            char sz[24];
            if (e->is_dir) sz[0] = 0;
            else human_size(sz, sizeof sz, e->size);
            int pad = size_w - fp_text_width(sz);
            fp_style ss = {sel ? t->text : t->muted, rowbg, 0};
            fp_canvas_text(c, in.x + 2 + name_w + (pad > 0 ? pad : 0), y, sz, ss, size_w);
        }
        if (time_w) {
            char ts[32];
            human_time(ts, sizeof ts, e->mtime);
            fp_style tsst = {sel ? t->text : t->muted, rowbg, 0};
            fp_canvas_text(c, in.x + in.w - time_w - 1, y, ts, tsst, time_w);
        }
    }

    /* scrollbar: a thin rail on the right edge when the view overflows */
    if ((int)g_nview > rows && rows > 1) {
        int track = rows;
        int base = in.y + 2;
        int thumb = track * rows / (int)g_nview;
        if (thumb < 1) thumb = 1;
        int maxs = (int)g_nview - rows;
        int pos = maxs > 0 ? g_scroll * (track - thumb) / maxs : 0;
        for (int i = 0; i < track; i++) {
            bool on = i >= pos && i < pos + thumb;
            fp_canvas_put(c, in.x + in.w - 1, base + i, on ? 0x2588 : 0x2502,
                          (fp_style){on ? t->muted : fp_color_lerp(t->border, t->surface, 0.4), {0}, 0});
        }
    }
}

static void list_measure(fp_widget *w, int *cw, int *ch) {
    (void)w;
    *cw = 40;
    *ch = 6;
}

static void move_sel(fp_widget *w, int delta) {
    if (g_nview == 0) return;
    int next = g_sel + delta;
    if (next < 0) next = 0;
    if (next > (int)g_nview - 1) next = (int)g_nview - 1;
    if (next != g_sel) {
        g_sel = next;
        if (g_sel_sig) fp_signal_set(g_sel_sig, (double)g_sel + 1.0);
        fp_widget_invalidate(g_list);
    }
    clamp_scroll(w);
}

static void open_selected(void);

static bool list_key(fp_widget *w, const fp_event *ev) {
    if (ev->key == FP_KEY_CHAR && !(ev->mods & (FP_MOD_CTRL | FP_MOD_ALT))) {
        switch (ev->cp) {
        case 'j': move_sel(w, 1); return true;
        case 'k': move_sel(w, -1); return true;
        case 'g': g_sel = 0; if (g_sel_sig) fp_signal_set(g_sel_sig, 1.0); clamp_scroll(w); return true;
        case 'G': g_sel = g_nview ? (int)g_nview - 1 : 0;
                  if (g_sel_sig) fp_signal_set(g_sel_sig, (double)g_sel + 1.0);
                  clamp_scroll(w); return true;
        default: return false;
        }
    }
    switch (ev->key) {
    case FP_KEY_UP: move_sel(w, -1); return true;
    case FP_KEY_DOWN: move_sel(w, 1); return true;
    case FP_KEY_PGUP: move_sel(w, -list_rows(w)); return true;
    case FP_KEY_PGDN: move_sel(w, list_rows(w)); return true;
    case FP_KEY_HOME: move_sel(w, -1000000); return true;
    case FP_KEY_END: move_sel(w, 1000000); return true;
    case FP_KEY_ENTER: open_selected(); return true;
    case FP_KEY_RIGHT:
    case FP_KEY_CHAR: open_selected(); return true;
    default: return false;
    }
}

static bool list_mouse(fp_widget *w, const fp_event *ev) {
    if (ev->button == FP_MOUSE_WHEEL_UP && ev->pressed) { move_sel(w, -3); return true; }
    if (ev->button == FP_MOUSE_WHEEL_DOWN && ev->pressed) { move_sel(w, 3); return true; }
    if (ev->button == FP_MOUSE_LEFT && ev->pressed && !ev->motion) {
        int row = g_scroll + (ev->my - w->inner.y - 2);
        if (ev->my - w->inner.y >= 2 && row >= 0 && row < (int)g_nview) {
            bool again = row == g_sel;
            g_sel = row;
            if (g_sel_sig) fp_signal_set(g_sel_sig, (double)g_sel + 1.0);
            fp_widget_invalidate(g_list);
            if (again) open_selected();
            return true;
        }
    }
    return false;
}

/* ---- preview -------------------------------------------------------------- */

static void pv_clear(void) {
    for (int i = 0; i < g_pv.nlines; i++) free(g_pv.lines[i]);
    free(g_pv.lines);
    g_pv.lines = NULL;
    g_pv.nlines = 0;
    g_pv.scroll = 0;
    g_pv.bytes = 0;
    g_pv.kind = 0;
    g_pv.type[0] = 0;
}

/* Reads up to maxlines lines of a text file; returns 0 on binary/error. */
static int read_lines(const char *path, char ***out, int maxlines, long long *bytes) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char **lines = (char **)calloc((size_t)maxlines, sizeof *lines);
    if (!lines) { fclose(f); return 0; }
    char buf[1024];
    int n = 0;
    long long total = 0;
    int binary = 0;
    while (n < maxlines && fgets(buf, (int)sizeof buf, f)) {
        size_t len = strlen(buf);
        total += (long long)len;
        if (memchr(buf, 0, len)) { binary = 1; break; }
        while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = 0;
        size_t i = 0;
        while (buf[i]) {
            unsigned char ch = (unsigned char)buf[i];
            if (ch < 9 || (ch > 13 && ch < 32)) { binary = 1; break; }
            i++;
        }
        if (binary) break;
        /* expand tabs so columns line up */
        char *line = (char *)malloc(strlen(buf) * 4 + 1);
        if (!line) break;
        size_t o = 0;
        for (size_t k = 0; buf[k]; k++) {
            if (buf[k] == '\t') { int sp = 4 - (int)(o % 4); while (sp-- > 0) line[o++] = ' '; }
            else line[o++] = buf[k];
        }
        line[o] = 0;
        lines[n++] = line;
    }
    fclose(f);
    if (bytes) *bytes = total;
    if (binary || n == 0) {
        for (int i = 0; i < n; i++) free(lines[i]);
        free(lines);
        return binary ? -1 : 0;
    }
    *out = lines;
    return n;
}

static const char *ext_of(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return "";
    return dot + 1;
}

static const char *type_label(const entry *e) {
    if (e->is_dir) return "directory";
    if (e->is_link) return "symlink";
    static const char *texts[] = {"c", "h", "txt", "md", "json", "toml", "yaml", "yml", "py",
                                  "sh", "rs", "go", "js", "ts", "css", "html", "xml", 0};
    static const char *images[] = {"png", "jpg", "jpeg", "gif", "webp", "bmp", "svg", 0};
    const char *x = ext_of(e->name);
    for (int i = 0; texts[i]; i++) if (strcasecmp(x, texts[i]) == 0) return "text source";
    for (int i = 0; images[i]; i++) if (strcasecmp(x, images[i]) == 0) return "image";
    if (e->is_exec) return "executable";
    return "file";
}

static void refresh_preview(void) {
    pv_clear();
    if (!g_prev_name) return;
    if (g_nview == 0 || g_sel < 0 || (size_t)g_sel >= g_nview) {
        fp_label_set(g_prev_name, "no selection");
        fp_label_set(g_prev_meta1, "");
        fp_label_set(g_prev_meta2, "");
        return;
    }
    const entry *e = &g_ent[g_view[g_sel]];
    char full[PATH_MAX];
    join_path(full, sizeof full, g_cwd, e->name);
    fp_label_set(g_prev_name, e->name);

    char perms[16], when[32], size[32];
    perms_string(perms, sizeof perms, e->mode);
    human_time(when, sizeof when, e->mtime);
    human_size(size, sizeof size, e->size);
    char meta[160];
    snprintf(meta, sizeof meta, "%s  %s%s", type_label(e), e->is_dir ? "" : size,
             e->is_dir ? "" : " ");
    fp_label_set(g_prev_meta1, meta);
    snprintf(meta, sizeof meta, "%s  %s", perms, when);
    fp_label_set(g_prev_meta2, meta);

    snprintf(g_pv.type, sizeof g_pv.type, "%s", type_label(e));
    if (e->is_dir) {
        g_pv.kind = 1;
        /* list the first entries of the child directory */
        DIR *d = opendir(full);
        if (!d) { g_pv.kind = 4; return; }
        char **names = (char **)calloc(24, sizeof *names);
        int n = 0;
        struct dirent *de;
        while ((de = readdir(d)) && n < 24) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
            if (!g_hidden && de->d_name[0] == '.') continue;
            char child[PATH_MAX + NAME_MAX + 2];
            join_path(child, sizeof child, full, de->d_name);
            struct stat st;
            int is_dir = 0;
            if (lstat(child, &st) == 0) is_dir = S_ISDIR(st.st_mode);
            size_t ln = strlen(de->d_name) + 3;
            names[n] = (char *)malloc(ln);
            if (!names[n]) break;
            snprintf(names[n], ln, "%s%s", is_dir ? "▸ " : "  ", de->d_name);
            n++;
        }
        closedir(d);
        g_pv.lines = names;
        g_pv.nlines = n;
        return;
    }
    g_pv.bytes = (long long)e->size;
    char **lines = NULL;
    g_pv.kind = 2;
    int n = read_lines(full, &lines, PREVIEW_LINES, &g_pv.bytes);
    if (n < 0 || (n == 0 && e->size > 0)) {
        g_pv.kind = 3;
        return;
    }
    g_pv.lines = lines;
    g_pv.nlines = n;
}

static void preview_draw(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = fp_app_theme(w->app);
    if (in.w < 6 || in.h < 1) return;
    if (g_pv.kind == 0) return;
    if (g_pv.kind == 3) {
        fp_style st = {t->muted, {0}, FP_ITALIC};
        fp_canvas_text(c, in.x + 1, in.y, "binary file", st, in.w - 2);
        char sz[32];
        human_size(sz, sizeof sz, (unsigned long long)(g_pv.bytes > 0 ? g_pv.bytes : 0));
        fp_canvas_text(c, in.x + 1, in.y + 1, sz, st, in.w - 2);
        return;
    }
    if (g_pv.kind == 4) {
        fp_style st = {t->danger, {0}, 0};
        fp_canvas_text(c, in.x + 1, in.y, "cannot read", st, in.w - 2);
        return;
    }
    int gutter = g_pv.kind == 2 ? 4 : 0;
    for (int r = 0; r < in.h; r++) {
        int idx = g_pv.scroll + r;
        if (idx >= g_pv.nlines) break;
        int y = in.y + r;
        if (gutter) {
            char num[16];
            snprintf(num, sizeof num, "%3d", idx + 1);
            fp_style gs = {fp_color_lerp(t->muted, t->surface, 0.45), {0}, 0};
            fp_canvas_text(c, in.x, y, num, gs, gutter);
        }
        const char *line = g_pv.lines[idx];
        fp_color fg = t->text;
        fp_style st = {fg, {0}, 0};
        /* a little highlighting: comments and headings read differently */
        if (g_pv.kind == 2) {
            const char *p = line;
            while (*p == ' ') p++;
            if (*p == '#' || (*p == '/' && p[1] == '/')) st.attrs = FP_DIM;
            else if (p == line && (line[0] == '#' || line[0] == '*')) st.attrs = FP_BOLD;
            if (g_pv.kind == 1 && line[0] == 0x25) st.fg = t->accent;
        } else if (g_pv.kind == 1 && line[0] && ((unsigned char)line[0] == 0xE2)) {
            st.fg = t->accent;
        }
        fp_canvas_text(c, in.x + gutter, y, line, st, in.w - gutter);
    }
    /* scroll rail for long files */
    if (g_pv.nlines > in.h && in.h > 1) {
        int thumb = in.h * in.h / g_pv.nlines;
        if (thumb < 1) thumb = 1;
        int maxs = g_pv.nlines - in.h;
        int pos = maxs > 0 ? g_pv.scroll * (in.h - thumb) / maxs : 0;
        for (int i = 0; i < in.h; i++) {
            bool on = i >= pos && i < pos + thumb;
            fp_canvas_put(c, in.x + in.w - 1, in.y + i, on ? 0x2588 : 0x2502,
                          (fp_style){on ? t->muted : fp_color_lerp(t->border, t->surface, 0.4), {0}, 0});
        }
    }
}

static void preview_measure(fp_widget *w, int *cw, int *ch) {
    (void)w;
    *cw = 30;
    *ch = 6;
}

/* ---- text viewer ---------------------------------------------------------- */

typedef struct {
    char **lines;
    int nlines;
    int scroll;
} view_state;

static view_state g_vw;

static void viewer_destroy(fp_widget *w) {
    (void)w;
    for (int i = 0; i < g_vw.nlines; i++) free(g_vw.lines[i]);
    free(g_vw.lines);
    g_vw.lines = NULL;
    g_vw.nlines = 0;
    g_vw.scroll = 0;
}

static int viewer_visible(fp_widget *w) { return w->inner.h > 0 ? w->inner.h : 1; }

static void viewer_draw(fp_widget *w, fp_canvas *c, fp_rect in) {
    fp_theme *t = fp_app_theme(w->app);
    int rows = in.h;
    for (int r = 0; r < rows; r++) {
        int idx = g_vw.scroll + r;
        if (idx >= g_vw.nlines) break;
        char num[16];
        snprintf(num, sizeof num, "%4d", idx + 1);
        fp_style gs = {fp_color_lerp(t->muted, t->surface, 0.5), {0}, 0};
        fp_canvas_text(c, in.x, in.y + r, num, gs, 5);
        fp_style st = {t->text, {0}, 0};
        fp_canvas_text(c, in.x + 5, in.y + r, g_vw.lines[idx], st, in.w - 5);
    }
    if (g_vw.nlines > rows && rows > 1) {
        int thumb = rows * rows / g_vw.nlines;
        if (thumb < 1) thumb = 1;
        int maxs = g_vw.nlines - rows;
        int pos = maxs > 0 ? g_vw.scroll * (rows - thumb) / maxs : 0;
        for (int i = 0; i < rows; i++) {
            bool on = i >= pos && i < pos + thumb;
            fp_canvas_put(c, in.x + in.w - 1, in.y + i, on ? 0x2588 : 0x2502,
                          (fp_style){on ? t->muted : fp_color_lerp(t->border, t->surface, 0.4), {0}, 0});
        }
    }
}

static void viewer_measure(fp_widget *w, int *cw, int *ch) {
    (void)w;
    *cw = 40;
    *ch = 8;
}

static void viewer_scroll(fp_widget *w, int delta) {
    int maxs = g_vw.nlines - viewer_visible(w);
    if (maxs < 0) maxs = 0;
    g_vw.scroll += delta;
    if (g_vw.scroll > maxs) g_vw.scroll = maxs;
    if (g_vw.scroll < 0) g_vw.scroll = 0;
    fp_widget_invalidate(w);
}

static bool viewer_key(fp_widget *w, const fp_event *ev) {
    if (ev->key == FP_KEY_CHAR && !(ev->mods & (FP_MOD_CTRL | FP_MOD_ALT))) {
        switch (ev->cp) {
        case 'j': viewer_scroll(w, 1); return true;
        case 'k': viewer_scroll(w, -1); return true;
        case 'g': g_vw.scroll = 0; fp_widget_invalidate(w); return true;
        case 'G': g_vw.scroll = g_vw.nlines; viewer_scroll(w, 0); return true;
        case 'q': fp_app_dismiss_modal(g_app); return true;
        default: break;
        }
    }
    switch (ev->key) {
    case FP_KEY_DOWN: viewer_scroll(w, 1); return true;
    case FP_KEY_UP: viewer_scroll(w, -1); return true;
    case FP_KEY_PGDN: viewer_scroll(w, viewer_visible(w)); return true;
    case FP_KEY_PGUP: viewer_scroll(w, -viewer_visible(w)); return true;
    case FP_KEY_HOME: g_vw.scroll = 0; fp_widget_invalidate(w); return true;
    case FP_KEY_END: g_vw.scroll = g_vw.nlines; viewer_scroll(w, 0); return true;
    default: return false;
    }
}

static bool viewer_mouse(fp_widget *w, const fp_event *ev) {
    if (ev->button == FP_MOUSE_WHEEL_DOWN && ev->pressed) { viewer_scroll(w, 3); return true; }
    if (ev->button == FP_MOUSE_WHEEL_UP && ev->pressed) { viewer_scroll(w, -3); return true; }
    return false;
}

static void view_file(void) {
    if (g_nview == 0) return;
    const entry *e = &g_ent[g_view[g_sel]];
    if (e->is_dir) { open_selected(); return; }
    char full[PATH_MAX];
    join_path(full, sizeof full, g_cwd, e->name);
    long long bytes = 0;
    char **lines = NULL;
    int n = read_lines(full, &lines, 5000, &bytes);
    if (n <= 0) {
        fp_app_toast(g_app, "nothing to show for this file", 1800);
        return;
    }
    g_vw.lines = lines;
    g_vw.nlines = n;
    g_vw.scroll = 0;

    int sw = 0, sh = 0;
    fp_app_size(g_app, &sw, &sh);
    int mw = sw - 8 < 30 ? sw - 2 : sw - 8;
    int mh = sh - 4 < 8 ? sh - 2 : sh - 4;
    fp_widget *m = modal_box(mw, mh, e->name, fp_app_theme(g_app)->accent);
    m->gap = 0;
    fp_widget *view = fp_custom_new(m, viewer_draw, viewer_measure);
    view->grow = 1;
    view->focusable = 1;
    view->on_key = viewer_key;
    view->on_mouse = viewer_mouse;
    m->on_destroy = viewer_destroy;
    fp_app_set_modal(g_app, m);
    fp_widget_focus(view);
    char msg[96];
    snprintf(msg, sizeof msg, "%d lines", n);
    status(msg);
}

/* ---- navigation ----------------------------------------------------------- */

static void open_selected(void) {
    if (g_nview == 0) return;
    const entry *e = &g_ent[g_view[g_sel]];
    char full[PATH_MAX];
    join_path(full, sizeof full, g_cwd, e->name);
    if (e->is_dir) {
        set_cwd_and_load(full);
        fp_widget_focus(g_list);
        return;
    }
    view_file();
}

static void go_parent(void) {
    char up[PATH_MAX];
    snprintf(up, sizeof up, "%s", g_cwd);
    char *slash = strrchr(up, '/');
    if (!slash) return;
    if (slash == up) up[1] = 0;
    else *slash = 0;
    char keep[PATH_MAX];
    snprintf(keep, sizeof keep, "%s", g_cwd);
    const char *last = strrchr(keep, '/');
    set_cwd_and_load(up);
    if (last) {
        for (size_t i = 0; i < g_nview; i++)
            if (strcmp(g_ent[g_view[i]].name, last + 1) == 0) { g_sel = (int)i; break; }
        if (g_sel_sig) fp_signal_set(g_sel_sig, (double)g_sel + 1.0);
    }
}

static void go_home(void) {
    const char *home = getenv("HOME");
    if (home) set_cwd_and_load(home);
}

/* ---- modals --------------------------------------------------------------- */

static void rename_commit(fp_widget *w);
static void mkdir_commit(fp_widget *w);

static fp_widget *modal_box(int w, int h, const char *title, fp_color accent) {
    fp_widget *m = fp_box_new(fp_app_overlay(g_app));
    fp_widget_set_centered(m);
    fp_widget_set_size(m, w, h);
    fp_widget_set_border(m, FP_BORDER_ROUNDED, accent);
    m->title = title;
    m->dir = FP_COL;
    m->gap = 1;
    fp_widget_set_padding(m, 0, 1, 0, 1);
    m->pad_glow = 1;
    fp_widget_set_shadow(m, 1);
    fp_widget_set_colors(m, fp_app_theme(g_app)->text, fp_app_theme(g_app)->surface);
    fp_widget_set_bg_gradient(m, fp_color_lerp(fp_app_theme(g_app)->surface,
                                               fp_app_theme(g_app)->accent, 0.10));
    return m;
}

static void modal_close(fp_widget *w) { (void)w; fp_app_dismiss_modal(g_app); }

static void help_modal(void) {
    fp_theme th = *fp_app_theme(g_app);
    fp_widget *m = modal_box(58, 19, "Keys", th.accent);
    m->gap = 0;
    static const char *rows[][2] = {
        {"j k  ↑ ↓", "move the selection"},
        {"Enter  l", "open a directory / preview a file"},
        {"h  Backspace", "go to the parent directory"},
        {"g  G", "first / last entry"},
        {"Space  PgDn", "scroll the preview"},
        {"/", "filter by name (Esc clears)"},
        {".", "toggle hidden files"},
        {"s  r", "cycle sort / reverse"},
        {"n", "new folder"},
        {"R", "rename the selection"},
        {"d", "move the selection to the trash"},
        {"o", "open with the system handler"},
        {"t", "toggle the light and dark theme"},
        {"q  Ctrl+Q", "quit"},
    };
    for (int i = 0; i < (int)(sizeof rows / sizeof rows[0]); i++) {
        fp_widget *row = fp_box_new(m);
        row->dir = FP_ROW;
        row->height = 1;
        row->gap = 2;
        fp_widget *k = fp_label_new(row, rows[i][0]);
        k->width = 14;
        fp_widget_set_colors(k, th.accent2, FP_NOCOLOR);
        fp_label_new(row, rows[i][1]);
    }
    fp_widget *hint = fp_label_new(m, "Esc closes this panel");
    hint->attrs = FP_DIM;
    fp_app_set_modal(g_app, m);
}

typedef void (*confirm_cb)(void);

static confirm_cb g_confirm_action;

static void confirm_run(fp_widget *w) {
    (void)w;
    confirm_cb cb = g_confirm_action;
    g_confirm_action = NULL;
    fp_app_dismiss_modal(g_app);
    if (cb) cb();
}

static void confirm_modal(const char *title, const char *question, confirm_cb cb) {
    fp_theme th = *fp_app_theme(g_app);
    fp_widget *m = modal_box(52, 7, title, th.danger);
    fp_widget *q = fp_label_new(m, question);
    q->wrap = true;
    q->height = 2;
    fp_widget *row = fp_box_new(m);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 1;
    fp_widget *no = fp_button_new(row, " cancel ");
    no->on_action = modal_close;
    fp_widget *spacer = fp_box_new(row);
    spacer->grow = 1;
    (void)spacer;
    fp_widget *yes = fp_button_new(row, " confirm ");
    yes->pad_glow = 1;
    yes->on_action = confirm_run;
    g_confirm_action = cb;
    fp_app_set_modal(g_app, m);
    fp_widget_focus(yes);
}

/* Trash: move instead of unlink, into ~/.local/share/felpa-files/trash. */
static const char *trash_dir(void) {
    static char dir[PATH_MAX];
    if (dir[0]) return dir;
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0]) snprintf(dir, sizeof dir, "%s/felpa-files/trash", xdg);
    else {
        const char *home = getenv("HOME");
        snprintf(dir, sizeof dir, "%s/.local/share/felpa-files/trash", home ? home : "/tmp");
    }
    return dir;
}

static int mkdir_p(const char *path) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static void do_trash(void) {
    if (g_nview == 0) return;
    const char *name = g_ent[g_view[g_sel]].name;
    char src[PATH_MAX], dst[PATH_MAX];
    join_path(src, sizeof src, g_cwd, name);
    if (mkdir_p(trash_dir()) != 0) { status("cannot create the trash directory"); return; }
    time_t now = time(NULL);
    snprintf(dst, sizeof dst, "%s/%ld-%s", trash_dir(), (long)now, name);
    if (rename(src, dst) != 0) {
        char msg[192];
        snprintf(msg, sizeof msg, "cannot move to trash: %s", strerror(errno));
        status(msg);
        fp_app_toast(g_app, msg, 2600);
        return;
    }
    char msg[192];
    snprintf(msg, sizeof msg, "moved %s to the trash", name);
    status(msg);
    fp_app_toast(g_app, msg, 1800);
    load_dir(g_cwd);
}

static void trash_selected(void) {
    if (g_nview == 0) return;
    char q[128];
    snprintf(q, sizeof q, "Move \"%.40s\" to the trash?", g_ent[g_view[g_sel]].name);
    confirm_modal("Delete", q, do_trash);
}

static void rename_selected(void) {
    if (g_nview == 0) return;
    fp_theme th = *fp_app_theme(g_app);
    const char *name = g_ent[g_view[g_sel]].name;
    join_path(g_modal_old, sizeof g_modal_old, g_cwd, name);
    fp_widget *m = modal_box(52, 7, "Rename", th.accent2);
    fp_label_new(m, "new name");
    fp_widget *in = fp_input_new(m, name);
    in->grow = 1;
    fp_input_set(in, name);
    fp_widget *row = fp_box_new(m);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 1;
    fp_widget *no = fp_button_new(row, " cancel ");
    no->on_action = modal_close;
    fp_widget *spacer = fp_box_new(row);
    spacer->grow = 1;
    (void)spacer;
    fp_widget *ok = fp_button_new(row, " rename ");
    ok->pad_glow = 1;
    (void)ok;
    /* Enter in the field commits through the same path as the button */
    in->user = (void *)in;
    fp_app_set_modal(g_app, m);
    fp_widget_focus(in);
    in->on_action = rename_commit;
    ok->on_action = rename_commit;
}



static void rename_commit(fp_widget *w) {
    fp_widget *in = w;
    if (w->kind != FP_W_INPUT) {
        /* the button was pressed: find the input inside the modal */
        in = NULL;
        for (fp_widget *c = w->parent->first; c; c = c->next)
            if (c->kind == FP_W_INPUT) in = c;
        if (!in) return;
    }
    const char *newname = fp_input_get(in);
    if (!newname[0]) return;
    char src[PATH_MAX], dst[PATH_MAX];
    join_path(dst, sizeof dst, g_cwd, newname);
    snprintf(src, sizeof src, "%s", g_modal_old);
    if (rename(src, dst) != 0) {
        char msg[160];
        snprintf(msg, sizeof msg, "rename: %s", strerror(errno));
        status(msg);
        fp_app_toast(g_app, msg, 2200);
        return;
    }
    fp_app_dismiss_modal(g_app);
    status("renamed");
    load_dir(g_cwd);
}

static void new_folder(void) {
    fp_theme th = *fp_app_theme(g_app);
    fp_widget *m = modal_box(52, 7, "New folder", th.success);
    fp_label_new(m, "name");
    fp_widget *in = fp_input_new(m, "untitled");
    in->grow = 1;
    fp_widget *row = fp_box_new(m);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 1;
    fp_widget *no = fp_button_new(row, " cancel ");
    no->on_action = modal_close;
    fp_widget *spacer = fp_box_new(row);
    spacer->grow = 1;
    (void)spacer;
    fp_widget *ok = fp_button_new(row, " create ");
    ok->pad_glow = 1;
    (void)ok;
    fp_app_set_modal(g_app, m);
    fp_widget_focus(in);
    in->on_action = mkdir_commit;
    ok->on_action = mkdir_commit;
}

static void mkdir_commit(fp_widget *w) {
    fp_widget *in = w;
    if (w->kind != FP_W_INPUT) {
        in = NULL;
        for (fp_widget *c = w->parent->first; c; c = c->next)
            if (c->kind == FP_W_INPUT) in = c;
        if (!in) return;
    }
    const char *name = fp_input_get(in);
    if (!name[0]) return;
    char full[PATH_MAX];
    join_path(full, sizeof full, g_cwd, name);
    if (mkdir(full, 0755) != 0) {
        char msg[160];
        snprintf(msg, sizeof msg, "mkdir: %s", strerror(errno));
        status(msg);
        fp_app_toast(g_app, msg, 2200);
        return;
    }
    fp_app_dismiss_modal(g_app);
    char msg[160];
    snprintf(msg, sizeof msg, "created %s", name);
    status(msg);
    fp_app_toast(g_app, msg, 1800);
    load_dir(g_cwd);
}

static void open_external(void) {
    if (g_nview == 0) return;
    char full[PATH_MAX];
    join_path(full, sizeof full, g_cwd, g_ent[g_view[g_sel]].name);
    char cmd[PATH_MAX + 64];
    snprintf(cmd, sizeof cmd, "xdg-open '%s' >/dev/null 2>&1 &", full);
    if (system(cmd) != 0) status("could not launch a handler");
    else fp_app_toast(g_app, "opened with the system handler", 1600);
}

/* ---- derived state -------------------------------------------------------- */

static void sync_headers(void *ctx) {
    (void)ctx;
    if (g_path_lbl) {
        char shown[PATH_MAX];
        const char *home = getenv("HOME");
        if (home && strncmp(g_cwd, home, strlen(home)) == 0) {
            snprintf(shown, sizeof shown, "~%s", g_cwd + strlen(home));
        } else snprintf(shown, sizeof shown, "%s", g_cwd);
        fp_label_set(g_path_lbl, shown);
    }
    if (g_count_lbl) {
        char buf[96];
        int dirs = 0;
        for (size_t i = 0; i < g_nview; i++) if (g_ent[g_view[i]].is_dir) dirs++;
        int items = (int)g_nview;
        snprintf(buf, sizeof buf, "%d item%s   %d dir%s", items, items == 1 ? "" : "s", dirs,
                 dirs == 1 ? "" : "s");
        fp_label_set(g_count_lbl, buf);
    }
    if (g_files_card) {
        static char title[64];
        snprintf(title, sizeof title, "%s", g_filter[0] ? "Files  (filtered)" : "Files");
        g_files_card->title = title;
    }
    refresh_preview();
    fp_widget_invalidate(g_list);
}

static void disk_refresh(void) {
    struct statvfs vfs;
    if (statvfs(g_cwd, &vfs) != 0) return;
    unsigned long long total = (unsigned long long)vfs.f_blocks * vfs.f_frsize;
    unsigned long long freeb = (unsigned long long)vfs.f_bavail * vfs.f_frsize;
    double used = total ? 1.0 - (double)freeb / (double)total : 0;
    fp_progress_set(g_disk, used);
    char buf[64], hf[24];
    human_size(hf, sizeof hf, freeb);
    snprintf(buf, sizeof buf, "%s free", hf);
    fp_label_set(g_disk_lbl, buf);
}

static void on_tick(void *ctx) {
    (void)ctx;
    disk_refresh();
}

/* ---- global keys ---------------------------------------------------------- */

/* Re-derives every baked colour from the active theme. */
static void restyle(void) {
    fp_theme th = *fp_app_theme(g_app);
    fp_widget *root = fp_app_root(g_app);
    fp_widget_set_colors(root, th.text, th.bg);
    if (g_header) {
        fp_widget_set_colors(g_header, th.text, th.surface);
        fp_widget_set_bg_gradient(g_header, fp_color_lerp(th.surface, th.accent, 0.22));
        fp_widget_set_border_gradient(g_header, th.accent2);
    }
    if (g_brand) fp_widget_set_colors(g_brand, th.accent2, FP_NOCOLOR);
    if (g_path_lbl) fp_widget_set_colors(g_path_lbl, th.text, FP_NOCOLOR);
    if (g_count_lbl) fp_widget_set_colors(g_count_lbl, th.muted, FP_NOCOLOR);
    fp_widget *cards[3] = {g_side_card, g_files_card, g_prev_card};
    for (int i = 0; i < 3; i++) {
        if (!cards[i]) continue;
        fp_widget_set_colors(cards[i], th.text, th.surface);
        fp_widget_set_bg_gradient(cards[i], fp_color_lerp(th.surface, th.accent, 0.08));
        if (cards[i] == g_files_card)
            fp_widget_set_border_gradient(cards[i], fp_color_lerp(th.border, th.accent, 0.4));
    }
    if (g_prev_name) fp_widget_set_colors(g_prev_name, th.accent, FP_NOCOLOR);
    if (g_prev_meta1) fp_widget_set_colors(g_prev_meta1, th.muted, FP_NOCOLOR);
    if (g_prev_meta2) fp_widget_set_colors(g_prev_meta2, th.muted, FP_NOCOLOR);
    if (g_rule) fp_widget_set_colors(g_rule, th.border, FP_NOCOLOR);
    if (g_statusrow) fp_widget_set_colors(g_statusrow, th.text, th.bg);
    if (g_status) fp_widget_set_colors(g_status, th.muted, FP_NOCOLOR);
    if (g_hints) fp_widget_set_colors(g_hints, th.muted, FP_NOCOLOR);
    if (g_disk_title) fp_widget_set_colors(g_disk_title, th.muted, FP_NOCOLOR);
    if (g_disk_lbl) fp_widget_set_colors(g_disk_lbl, th.muted, FP_NOCOLOR);
    fp_widget_invalidate(g_list);
}

static void toggle_theme(void) {
    static int light;
    light = !light;
    fp_app_set_theme(g_app, light ? fp_theme_light() : fp_theme_dark());
    restyle();
}

static bool global_keys(fp_app *app, const fp_event *ev, void *ctx) {
    (void)ctx;
    if (ev->key == FP_KEY_CHAR && (ev->mods & FP_MOD_CTRL) && (ev->cp == 'q' || ev->cp == 'Q')) {
        fp_app_quit(app);
        return true;
    }
    if (ev->key == FP_KEY_ESC) {
        if (fp_app_modal(app)) { fp_app_dismiss_modal(app); return true; }
        if (g_filter[0]) {
            g_filter[0] = 0;
            fp_input_set(g_filter_in, "");
            apply_filter_sort();
            sync_headers(NULL);
            status("filter cleared");
            return true;
        }
        return false;
    }
    if (fp_app_modal(app)) return false;
    if (ev->key == FP_KEY_CHAR && !ev->mods) {
        switch (ev->cp) {
        case 'q': fp_app_quit(app); return true;
        case '?': help_modal(); return true;
        case 't': toggle_theme(); return true;
        case 'h': go_parent(); return true;
        case 'u': go_parent(); return true;
        case '.': g_hidden = !g_hidden; apply_filter_sort(); sync_headers(NULL);
                  status(g_hidden ? "showing hidden files" : "hiding hidden files"); return true;
        case 's': g_sort = (g_sort + 1) % 3; apply_filter_sort(); sync_headers(NULL);
                  status(g_sort == 0 ? "sort: name" : g_sort == 1 ? "sort: size" : "sort: modified");
                  return true;
        case 'r': g_desc = !g_desc; apply_filter_sort(); sync_headers(NULL);
                  status(g_desc ? "reverse: on" : "reverse: off"); return true;
        case 'n': new_folder(); return true;
        case 'R': rename_selected(); return true;
        case 'd': trash_selected(); return true;
        case 'o': open_external(); return true;
        case '~': go_home(); return true;
        case '/': fp_widget_focus(g_filter_in); return true;
        case ' ': {
            int maxs = g_pv.nlines - (g_prev->inner.h > 0 ? g_prev->inner.h : 1);
            if (maxs > 0) g_pv.scroll = g_pv.scroll + 5 < maxs ? g_pv.scroll + 5 : maxs;
            fp_widget_invalidate(g_list);
            return true;
        }
        default: break;
        }
    }
    if (ev->key == FP_KEY_BACKSPACE && fp_app_focused(app) != g_filter_in) { go_parent(); return true; }
    if (ev->key == FP_KEY_PGDN && fp_app_focused(app) != g_filter_in) {
        int maxs = g_pv.nlines - (g_prev->inner.h > 0 ? g_prev->inner.h : 1);
        if (maxs > 0) {
            g_pv.scroll += (g_prev->inner.h > 0 ? g_prev->inner.h : 1);
            if (g_pv.scroll > maxs) g_pv.scroll = maxs;
        }
        fp_widget_invalidate(g_list);
        return true;
    }
    if (ev->key == FP_KEY_PGUP && fp_app_focused(app) != g_filter_in) {
        g_pv.scroll -= (g_prev->inner.h > 0 ? g_prev->inner.h : 1);
        if (g_pv.scroll < 0) g_pv.scroll = 0;
        fp_widget_invalidate(g_list);
        return true;
    }
    return false;
}

static void on_filter_change(fp_widget *w) {
    (void)w;
    snprintf(g_filter, sizeof g_filter, "%s", fp_input_get(g_filter_in));
    apply_filter_sort();
    sync_headers(NULL);
}

static void on_filter_submit(fp_widget *w) {
    (void)w;
    fp_widget_focus(g_list);
    char msg[96];
    snprintf(msg, sizeof msg, "filter: %s", g_filter[0] ? g_filter : "(none)");
    status(msg);
}

/* ---- places sidebar ------------------------------------------------------- */

typedef struct {
    const char *label;
    char path[PATH_MAX];
} place;

static place g_places_list[16];
static int g_nplaces;

static void build_places(void) {
    const char *home = getenv("HOME");
    struct { const char *label, *sub; } defs[] = {
        {"  Home", NULL},
        {"  Documents", "Documents"},
        {"  Downloads", "Downloads"},
        {"  Pictures", "Pictures"},
        {"  Music", "Music"},
        {"  Videos", "Videos"},
        {"  Projects", "Documenti/_Games_and_Projects"},
    };
    for (int i = 0; i < (int)(sizeof defs / sizeof defs[0]) && g_nplaces < 15; i++) {
        char p[PATH_MAX];
        if (!home) break;
        if (!defs[i].sub) snprintf(p, sizeof p, "%s", home);
        else snprintf(p, sizeof p, "%s/%s", home, defs[i].sub);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        g_places_list[g_nplaces].label = defs[i].label;
        snprintf(g_places_list[g_nplaces].path, sizeof g_places_list[g_nplaces].path, "%s", p);
        g_nplaces++;
    }
    if (g_nplaces < 15) {
        g_places_list[g_nplaces].label = "  Root";
        snprintf(g_places_list[g_nplaces].path, sizeof g_places_list[g_nplaces].path, "/");
        g_nplaces++;
    }
    if (g_nplaces < 15) {
        g_places_list[g_nplaces].label = "  Temp";
        snprintf(g_places_list[g_nplaces].path, sizeof g_places_list[g_nplaces].path, "/tmp");
        g_nplaces++;
    }
}

static void on_place_change(fp_widget *w) {
    int i = w->as.list.selected;
    if (i < 0 || i >= g_nplaces) return;
    set_cwd_and_load(g_places_list[i].path);
    fp_widget_focus(g_list);
}

/* ---- construction --------------------------------------------------------- */

static fp_widget *card(fp_widget *parent, const char *title, int border_grad) {
    fp_widget *b = fp_box_new(parent);
    fp_widget_set_border(b, FP_BORDER_ROUNDED, FP_NOCOLOR);
    b->title = title;
    b->dir = FP_COL;
    b->gap = 0;
    b->pad_glow = 1;
    fp_widget_set_padding(b, 0, 1, 0, 1);
    fp_widget_set_shadow(b, 1);
    fp_theme th = *fp_app_theme(g_app);
    fp_widget_set_colors(b, th.text, th.surface);
    fp_widget_set_bg_gradient(b, fp_color_lerp(th.surface, th.accent, 0.08));
    if (border_grad) fp_widget_set_border_gradient(b, fp_color_lerp(th.border, th.accent, 0.4));
    return b;
}

int main(void) {
    g_app = fp_app_new();
    if (!g_app) return 1;
    fp_widget *root = fp_app_root(g_app);
    fp_theme th = *fp_app_theme(g_app);

    const char *start = getenv("FELPA_FILES_DIR");
    if (!start || !start[0]) start = getenv("HOME");
    if (!start || !start[0]) start = ".";
    if (!realpath(start, g_cwd)) snprintf(g_cwd, sizeof g_cwd, "%s", start);

    /* header */
    fp_widget *header = fp_box_new(root);
    g_header = header;
    header->dir = FP_ROW;
    header->height = 3;
    header->gap = 2;
    fp_widget_set_border(header, FP_BORDER_ROUNDED, FP_NOCOLOR);
    fp_widget_set_padding(header, 0, 1, 0, 1);
    fp_widget_set_colors(header, th.text, th.surface);
    fp_widget_set_bg_gradient(header, fp_color_lerp(th.surface, th.accent, 0.22));
    fp_widget_set_border_gradient(header, th.accent2);
    fp_widget *brand = fp_label_new(header, "  felpa files  ");
    g_brand = brand;
    brand->attrs = FP_BOLD;
    fp_widget_set_colors(brand, th.accent2, FP_NOCOLOR);
    g_path_lbl = fp_label_new(header, "~");
    g_path_lbl->grow = 1;
    g_path_lbl->as.label.align = FP_TEXT_CENTER;
    g_path_lbl->attrs = FP_BOLD;
    g_count_lbl = fp_label_new(header, "");
    g_count_lbl->width = 26;
    g_count_lbl->attrs = FP_DIM;
    g_count_lbl->as.label.align = FP_TEXT_RIGHT;

    /* body */
    fp_widget *body = fp_box_new(root);
    body->dir = FP_ROW;
    body->grow = 1;
    body->gap = 1;

    /* places */
    fp_widget *side = card(body, "Places", 0);
    g_side_card = side;
    side->grow = 0;
    side->width = 24;
    side->shrink = 1;
    static const char *place_labels[16];
    build_places();
    for (int i = 0; i < g_nplaces; i++) place_labels[i] = g_places_list[i].label;
    g_places = fp_list_new(side, place_labels, g_nplaces);
    g_places->height = g_nplaces;
    g_places->border = FP_BORDER_NONE;
    g_places->on_change = on_place_change;
    fp_widget *gap = fp_box_new(side);
    gap->grow = 1;
    (void)gap;
    fp_widget *disk_lbl_title = fp_label_new(side, "disk");
    g_disk_title = disk_lbl_title;
    disk_lbl_title->attrs = FP_DIM;
    disk_lbl_title->height = 1;
    g_disk = fp_progress_new(side);
    g_disk->height = 1;
    g_disk_lbl = fp_label_new(side, "");
    g_disk_lbl->attrs = FP_DIM;
    g_disk_lbl->height = 1;

    /* files */
    g_files_card = card(body, "Files", 1);
    g_files_card->grow = 1;
    g_files_card->min_w = 30;
    g_list = fp_custom_new(g_files_card, list_draw, list_measure);
    g_list->grow = 1;
    g_list->focusable = 1;
    g_list->on_key = list_key;
    g_list->on_mouse = list_mouse;

    /* preview */
    fp_widget *prev = card(body, "Preview", 0);
    g_prev_card = prev;
    prev->grow = 0;
    prev->width = 38;
    prev->shrink = 2;
    prev->min_w = 18;
    g_prev_name = fp_label_new(prev, "no selection");
    g_prev_name->height = 1;
    g_prev_name->attrs = FP_BOLD;
    fp_widget_set_colors(g_prev_name, th.accent, FP_NOCOLOR);
    g_prev_meta1 = fp_label_new(prev, "");
    g_prev_meta1->height = 1;
    g_prev_meta1->attrs = FP_DIM;
    g_prev_meta2 = fp_label_new(prev, "");
    g_prev_meta2->height = 1;
    g_prev_meta2->attrs = FP_DIM;
    fp_widget *rule = fp_label_new(prev, "────────────────────────────────");
    g_rule = rule;
    rule->height = 1;
    fp_widget_set_colors(rule, th.border, FP_NOCOLOR);
    (void)rule;
    g_prev = fp_custom_new(prev, preview_draw, preview_measure);
    g_prev->grow = 1;

    /* status bar: filter field on the left, message on the right */
    fp_widget *statusrow = fp_box_new(root);
    g_statusrow = statusrow;
    statusrow->dir = FP_ROW;
    statusrow->height = 3;
    statusrow->gap = 1;
    fp_widget_set_colors(statusrow, th.text, th.bg);
    g_filter_in = fp_input_new(statusrow, "/ filter");
    g_filter_in->width = 26;
    g_filter_in->on_change = on_filter_change;
    g_filter_in->on_action = on_filter_submit;
    g_status = fp_label_new(statusrow, "ready");
    g_status->grow = 1;
    g_status->attrs = FP_DIM;
    g_status->height = 1;
    g_status->as.label.align = FP_TEXT_CENTER;
    fp_widget *hints = fp_label_new(statusrow, "t theme  q quit");
    g_hints = hints;
    hints->attrs = FP_DIM;
    hints->width = 16;
    hints->as.label.align = FP_TEXT_RIGHT;

    /* data */
    g_sel_sig = fp_signal_new(1.0);
    g_sel_fx = fp_effect_new(sync_headers, NULL);
    (void)g_sel_fx;

    restyle();
    set_cwd_and_load(g_cwd);
    sync_headers(NULL);
    disk_refresh();
    g_tick_id = fp_timer_every(g_app, 4000, on_tick, NULL);
    (void)g_tick_id;

    fp_app_on_key(g_app, global_keys, NULL);
    fp_widget_focus(g_list);
    status("j/k move   Enter open   / filter   ? help");

    int rc = fp_app_run(g_app);
    if (rc != 0) fprintf(stderr, "felpa files: needs an interactive terminal\n");

    fp_effect_free(g_sel_fx);
    fp_signal_free(g_sel_sig);
    pv_clear();
    fp_app_free(g_app);
    return rc == 0 ? 0 : 1;
}
