/*
 * felpa - a small, fast C/C++ editor built on the felpa TUI framework.
 *
 *   build:  make build/felpa
 *   run:    ./build/felpa path/to/file.c
 *   flags:  --light (light theme), --dump (render once, print text, exit)
 */
#include <felpa/felpa.h>

#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* UTF-8 and display width                                                   */
/* ------------------------------------------------------------------------- */

static int cp_width(uint32_t cp) {
    if (cp < 0x20) return 1;
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF) ||
        cp >= 0x20000)
        return 2;
    return 1;
}

static int u8_decode(const char *s, uint32_t *cp) {
    unsigned char b = (unsigned char)s[0];
    if (b < 0x80) { *cp = b; return 1; }
    int n = (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 0;
    if (!n) { *cp = '?'; return 1; }
    uint32_t v = b & (uint32_t)(0x7F >> n);
    for (int i = 1; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) != 0x80) { *cp = '?'; return 1; }
        v = (v << 6) | (c & 0x3F);
    }
    *cp = v;
    return n;
}

static int u8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static int text_width(const char *s) {
    int w = 0;
    while (*s) {
        uint32_t cp;
        s += u8_decode(s, &cp);
        w += cp_width(cp);
    }
    return w;
}

static int ndigits(int n) {
    int d = 1;
    while (n >= 10) { n /= 10; d++; }
    return d;
}

/* Display column of a byte offset, expanding tabs to 4-cell stops. */
static int dcol(const char *s, int byte) {
    int col = 0;
    for (int i = 0; i < byte && s[i]; ) {
        uint32_t cp;
        int n = u8_decode(s + i, &cp);
        if (cp == '\t') col += 4 - (col % 4);
        else col += cp_width(cp);
        i += n;
    }
    return col;
}

/* Byte offset nearest to a display column. */
static int bcol(const char *s, int col) {
    int c = 0;
    for (int i = 0; s[i]; ) {
        uint32_t cp;
        int n = u8_decode(s + i, &cp);
        int w = cp == '\t' ? 4 - (c % 4) : cp_width(cp);
        if (col < c + w) return i;
        c += w;
        i += n;
    }
    return (int)strlen(s);
}

/* ------------------------------------------------------------------------- */
/* Syntax highlighting (C / C++)                                             */
/* ------------------------------------------------------------------------- */

enum { TK_TEXT, TK_COMMENT, TK_STRING, TK_NUMBER, TK_KEYWORD,
       TK_TYPE, TK_FUNC, TK_PREPROC, TK_PUNCT, TK_MACRO };

typedef struct { int start, len; uint8_t cls; } tok;

static const char *const k_keywords[] = {
    "_Alignas", "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic",
    "_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local",
    "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor",
    "break", "case", "catch", "class", "compl", "concept", "const",
    "constexpr", "consteval", "constinit", "const_cast", "continue",
    "co_await", "co_return", "co_yield", "decltype", "default", "delete",
    "do", "dynamic_cast", "else", "enum", "explicit", "export", "extern",
    "false", "final", "for", "friend", "goto", "if", "inline", "long",
    "mutable", "namespace", "new", "noexcept", "not", "not_eq", "nullptr",
    "operator", "or", "or_eq", "override", "private", "protected", "public",
    "reinterpret_cast", "register", "requires", "restrict", "return",
    "short", "signed", "sizeof", "static", "static_assert", "static_cast",
    "struct", "switch", "template", "this", "thread_local", "throw", "true",
    "try", "typedef", "typeid", "typename", "union", "unsigned", "using",
    "virtual", "void", "volatile", "while", "xor", "xor_eq"
};

static const char *const k_types[] = {
    "FILE", "bool", "char", "char8_t", "char16_t", "char32_t", "double",
    "float", "int", "int8_t", "int16_t", "int32_t", "int64_t", "intptr_t",
    "nullptr_t", "ptrdiff_t", "size_t", "ssize_t", "uint8_t", "uint16_t",
    "uint32_t", "uint64_t", "uintptr_t", "va_list", "wchar_t"
};

static bool in_list(const char *s, int n, const char *const *list, int count) {
    for (int i = 0; i < count; i++) {
        if ((int)strlen(list[i]) == n && memcmp(list[i], s, (size_t)n) == 0)
            return true;
    }
    return false;
}

static bool id_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool id_char(char c) {
    return id_start(c) || (c >= '0' && c <= '9') || c == '$';
}

static void tok_push(tok *t, int *n, int max, int start, int len, int cls) {
    if (len <= 0) return;
    if (*n > 0 && t[*n - 1].cls == cls && t[*n - 1].start + t[*n - 1].len == start) {
        t[*n - 1].len += len;
        return;
    }
    if (*n < max) t[(*n)++] = (tok){start, len, (uint8_t)cls};
}

/* Tokenizes one line. st: 0 = normal, 1 = inside a block comment.
 * Returns the number of tokens; add trailing whitespace as usual. */
static int tokenize(const char *s, int st, tok *t, int max) {
    int n = (int)strlen(s), i = 0, nt = 0, ws_only = 1;
    if (st == 1) {
        int a = 0;
        while (i < n) {
            if (s[i] == '*' && i + 1 < n && s[i + 1] == '/') { i += 2; st = 0; break; }
            i++;
        }
        tok_push(t, &nt, max, a, i - a, TK_COMMENT);
        ws_only = 0;
        if (st) return nt;
    }
    while (i < n) {
        char c = s[i];
        if (c == ' ' || c == '\t') { i++; continue; }
        if (c == '#' && ws_only) {
            tok_push(t, &nt, max, i, n - i, TK_PREPROC);
            break;
        }
        ws_only = 0;
        if (c == '/' && i + 1 < n && s[i + 1] == '/') {
            tok_push(t, &nt, max, i, n - i, TK_COMMENT);
            break;
        }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            int a = i;
            i += 2;
            while (i < n && !(s[i] == '*' && i + 1 < n && s[i + 1] == '/')) i++;
            if (i < n) i += 2;
            else st = 1;
            tok_push(t, &nt, max, a, i - a, TK_COMMENT);
            continue;
        }
        if (c == '"' || c == '\'') {
            char q = c;
            int a = i++;
            while (i < n) {
                if (s[i] == '\\' && i + 1 < n) { i += 2; continue; }
                if (s[i] == q) { i++; break; }
                i++;
            }
            tok_push(t, &nt, max, a, i - a, TK_STRING);
            continue;
        }
        if ((c >= '0' && c <= '9') ||
            (c == '.' && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9')) {
            int a = i;
            while (i < n && (id_char(s[i]) || s[i] == '.' || s[i] == '\'')) i++;
            tok_push(t, &nt, max, a, i - a, TK_NUMBER);
            continue;
        }
        if (id_start(c)) {
            int a = i;
            while (i < n && id_char(s[i])) i++;
            int len = i - a, cls = TK_TEXT;
            bool is_kw = in_list(s + a, len, k_keywords,
                                 (int)(sizeof k_keywords / sizeof *k_keywords));
            bool is_ty = in_list(s + a, len, k_types,
                                 (int)(sizeof k_types / sizeof *k_types));
            if (is_kw) cls = TK_KEYWORD;
            else if (is_ty) cls = TK_TYPE;
            else {
                int j = i;
                while (j < n && (s[j] == ' ' || s[j] == '\t')) j++;
                bool call = j < n && s[j] == '(';
                bool caps = len > 1;
                for (int k = 0; k < len && caps; k++)
                    if (!((s[a + k] >= 'A' && s[a + k] <= 'Z') ||
                          (s[a + k] >= '0' && s[a + k] <= '9') || s[a + k] == '_'))
                        caps = false;
                if (call) cls = TK_FUNC;
                else if (caps) cls = TK_MACRO;
            }
            tok_push(t, &nt, max, a, len, cls);
            continue;
        }
        int a = i;
        while (i < n) {
            char p = s[i];
            if (p == '"' || p == '\'' || p == ' ' || p == '\t' || p == '#' || id_char(p))
                break;
            if (p == '/' && i + 1 < n && (s[i + 1] == '/' || s[i + 1] == '*'))
                break;
            i++;
        }
        if (i == a) i++;
        tok_push(t, &nt, max, a, i - a, TK_PUNCT);
    }
    return nt;
}

/* Block-comment state at the end of a line. */
static int scan_state(const char *s, int st) {
    int n = (int)strlen(s);
    for (int i = 0; i < n; ) {
        if (st == 1) {
            if (s[i] == '*' && i + 1 < n && s[i + 1] == '/') { st = 0; i += 2; }
            else i++;
        } else if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') {
            st = 1;
            i += 2;
        } else if (s[i] == '"' || s[i] == '\'') {
            char q = s[i++];
            while (i < n) {
                if (s[i] == '\\' && i + 1 < n) i += 2;
                else if (s[i] == q) { i++; break; }
                else i++;
            }
        } else if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') {
            break;
        } else {
            i++;
        }
    }
    return st;
}

static fp_color pal(const fp_theme *t, int cls) {
    int light = (int)t->bg.r + t->bg.g + t->bg.b > 384;
    if (light) {
        switch (cls) {
        case TK_COMMENT: return FP_RGB(0x6A, 0x73, 0x7D);
        case TK_STRING:  return FP_RGB(0xA3, 0x15, 0x15);
        case TK_NUMBER:  return FP_RGB(0x09, 0x86, 0x58);
        case TK_KEYWORD: return FP_RGB(0x00, 0x00, 0xFF);
        case TK_TYPE:    return FP_RGB(0x26, 0x7F, 0x99);
        case TK_FUNC:    return FP_RGB(0x79, 0x5E, 0x26);
        case TK_PREPROC: return FP_RGB(0xAF, 0x00, 0xDB);
        case TK_PUNCT:   return FP_RGB(0x6E, 0x6E, 0x6E);
        case TK_MACRO:   return FP_RGB(0x00, 0x70, 0xC1);
        default:         return t->text;
        }
    }
    switch (cls) {
    case TK_COMMENT: return FP_RGB(0x6A, 0x99, 0x55);
    case TK_STRING:  return FP_RGB(0xCE, 0x91, 0x78);
    case TK_NUMBER:  return FP_RGB(0xB5, 0xCE, 0xA8);
    case TK_KEYWORD: return FP_RGB(0xC5, 0x86, 0xC0);
    case TK_TYPE:    return FP_RGB(0x4E, 0xC9, 0xB0);
    case TK_FUNC:    return FP_RGB(0xDC, 0xDC, 0xAA);
    case TK_PREPROC: return FP_RGB(0xD7, 0xBA, 0x7D);
    case TK_PUNCT:   return FP_RGB(0x80, 0x80, 0x80);
    case TK_MACRO:   return FP_RGB(0x9C, 0xDC, 0xFE);
    default:         return t->text;
    }
}

/* ------------------------------------------------------------------------- */
/* Document model                                                            */
/* ------------------------------------------------------------------------- */

typedef struct { char *txt; int cx, cy; } snapshot;

typedef struct {
    fp_app *app;
    fp_widget *header, *editor, *footer, *help;

    char path[1024];
    char name[128];
    char msg[256];

    char **lines;
    int nlines, cap;
    uint8_t *hl;                /* block-comment state at each line start */

    int cx, cy;                 /* byte offset, line */
    int want_col;               /* sticky display column for up/down */
    int sx, sy;                 /* scroll offsets */
    int vx, vy, vw, vh;         /* last visible text area */

    int dirty, confirm, help_open;
    int typing;                 /* a plain insertion run is in progress */

    snapshot *undo, *redo;
    int nundo, nredo, capundo, capredo;
} ed;

static char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static char *ed_serialize(const ed *E) {
    size_t n = 0;
    for (int i = 0; i < E->nlines; i++) n += strlen(E->lines[i]) + 1;
    char *p = malloc(n + 1);
    if (!p) return NULL;
    char *q = p;
    for (int i = 0; i < E->nlines; i++) {
        size_t l = strlen(E->lines[i]);
        memcpy(q, E->lines[i], l);
        q += l;
        if (i < E->nlines - 1) *q++ = '\n';
    }
    *q = '\0';
    return p;
}

static void ensure_line_cap(ed *E, int need) {
    if (need <= E->cap) return;
    int cap = E->cap ? E->cap * 2 : 32;
    while (cap < need) cap *= 2;
    E->lines = realloc(E->lines, (size_t)cap * sizeof *E->lines);
    E->cap = cap;
}

static void hl_fix(ed *E, int from);

/* Splits buf (borrowed) into lines, replacing the document. */
static void set_text(ed *E, const char *buf) {
    for (int i = 0; i < E->nlines; i++) free(E->lines[i]);
    free(E->lines);
    free(E->hl);
    E->lines = NULL;
    E->hl = NULL;
    E->nlines = E->cap = 0;

    size_t n = strlen(buf);
    int count = 1;
    for (size_t i = 0; i < n; i++)
        if (buf[i] == '\n') count++;
    ensure_line_cap(E, count);

    const char *start = buf;
    int idx = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || buf[i] == '\n') {
            size_t len = (size_t)((buf + i) - start);
            if (len && start[len - 1] == '\r') len--;
            char *line = malloc(len + 1);
            memcpy(line, start, len);
            line[len] = '\0';
            E->lines[idx++] = line;
            start = buf + i + 1;
        }
    }
    E->nlines = idx;
    E->hl = malloc((size_t)E->nlines);
    for (int i = 0; i < E->nlines; i++) E->hl[i] = 0xFF;
    hl_fix(E, 0);
}

static void hl_fix(ed *E, int from) {
    if (!E->hl || E->nlines <= 0) return;
    if (from < 0) from = 0;
    if (from > E->nlines) return;
    int st = from > 0 ? scan_state(E->lines[from - 1], E->hl[from - 1]) : 0;
    for (int y = from; y < E->nlines; y++) {
        if (y > from && E->hl[y] == st) break;
        E->hl[y] = (uint8_t)st;
        st = scan_state(E->lines[y], st);
    }
}

static void insert_line_at(ed *E, int at, char *line) {
    ensure_line_cap(E, E->nlines + 1);
    int old = E->nlines;
    memmove(E->lines + at + 1, E->lines + at, (size_t)(old - at) * sizeof *E->lines);
    E->lines[at] = line;
    E->nlines = old + 1;
    E->hl = realloc(E->hl, (size_t)E->nlines);
    memmove(E->hl + at + 1, E->hl + at, (size_t)(old - at));
    E->hl[at] = 0xFF;
    hl_fix(E, at);
}

static void remove_line_at(ed *E, int at) {
    free(E->lines[at]);
    memmove(E->lines + at, E->lines + at + 1,
            (size_t)(E->nlines - at - 1) * sizeof *E->lines);
    E->nlines--;
    memmove(E->hl + at, E->hl + at + 1, (size_t)(E->nlines - at));
    hl_fix(E, at > 0 ? at - 1 : 0);
}

static void line_insert(ed *E, int y, int at, const char *s, int n) {
    if (y < 0 || y >= E->nlines || n <= 0) return;
    char *p = E->lines[y];
    size_t len = strlen(p);
    if (at < 0) at = 0;
    if ((size_t)at > len) at = (int)len;
    p = realloc(p, len + (size_t)n + 1);
    memmove(p + at + n, p + at, len - (size_t)at + 1);
    memcpy(p + at, s, (size_t)n);
    E->lines[y] = p;
    hl_fix(E, y);
}

static void line_erase(ed *E, int y, int at, int n) {
    if (y < 0 || y >= E->nlines || n <= 0) return;
    char *p = E->lines[y];
    size_t len = strlen(p);
    if (at < 0 || (size_t)at >= len) return;
    if ((size_t)(at + n) > len) n = (int)(len - (size_t)at);
    memmove(p + at, p + at + n, len - (size_t)at - (size_t)n + 1);
    hl_fix(E, y);
}

static void snap_free(snapshot *s, int n) {
    for (int i = 0; i < n; i++) free(s[i].txt);
}

static void snap_push(snapshot **arr, int *n, int *cap, snapshot s) {
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 32;
        *arr = realloc(*arr, (size_t)nc * sizeof **arr);
        *cap = nc;
    }
    (*arr)[(*n)++] = s;
}

/* Pushes the current state so the edit that follows can be undone. */
static void snapshot_now(ed *E) {
    if (E->nundo >= 300) {
        free(E->undo[0].txt);
        memmove(E->undo, E->undo + 1, (size_t)(E->nundo - 1) * sizeof *E->undo);
        E->nundo--;
    }
    snap_push(&E->undo, &E->nundo, &E->capundo,
              (snapshot){ed_serialize(E), E->cx, E->cy});
    snap_free(E->redo, E->nredo);
    E->nredo = 0;
}

/* Character runs share one snapshot so undo removes a whole word typed in one go. */
static void begin_edit(ed *E, bool typing) {
    if (typing && E->typing) return;
    snapshot_now(E);
    E->typing = typing;
}

static void clamp_cursor(ed *E) {
    if (E->nlines < 1) {
        insert_line_at(E, 0, xstrdup(""));
    }
    if (E->cy < 0) E->cy = 0;
    if (E->cy >= E->nlines) E->cy = E->nlines - 1;
    int len = (int)strlen(E->lines[E->cy]);
    if (E->cx < 0) E->cx = 0;
    if (E->cx > len) E->cx = len;
}

static void notify(ed *E, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(E->msg, sizeof E->msg, fmt, ap);
    va_end(ap);
    if (E->app) fp_app_toast(E->app, E->msg, 1800);
}

static void ed_save(ed *E) {
    if (!E->path[0]) snprintf(E->path, sizeof E->path, "untitled.c");
    FILE *f = fopen(E->path, "wb");
    if (!f) {
        notify(E, "cannot write %s: %s", E->path, strerror(errno));
        return;
    }
    for (int i = 0; i < E->nlines; i++) {
        fputs(E->lines[i], f);
        fputc('\n', f);
    }
    if (ferror(f)) notify(E, "write failed: %s", strerror(errno));
    else notify(E, "saved %s (%d lines)", E->name, E->nlines);
    fclose(f);
    E->dirty = 0;
}

static void ed_undo(ed *E) {
    if (!E->nundo) { notify(E, "nothing to undo"); return; }
    snap_push(&E->redo, &E->nredo, &E->capredo,
              (snapshot){ed_serialize(E), E->cx, E->cy});
    snapshot s = E->undo[--E->nundo];
    set_text(E, s.txt);
    free(s.txt);
    E->cx = s.cx;
    E->cy = s.cy;
    clamp_cursor(E);
    E->want_col = -1;
    E->typing = 0;
    E->dirty = 1;
}

static void ed_redo(ed *E) {
    if (!E->nredo) { notify(E, "nothing to redo"); return; }
    snap_push(&E->undo, &E->nundo, &E->capundo,
              (snapshot){ed_serialize(E), E->cx, E->cy});
    snapshot s = E->redo[--E->nredo];
    set_text(E, s.txt);
    free(s.txt);
    E->cx = s.cx;
    E->cy = s.cy;
    clamp_cursor(E);
    E->want_col = -1;
    E->typing = 0;
    E->dirty = 1;
}

/* ------------------------------------------------------------------------- */
/* Editing operations                                                        */
/* ------------------------------------------------------------------------- */

static void ed_put_cp(ed *E, uint32_t cp) {
    if (cp == '\r') return;
    if (cp == '\n') {
        /* handled by caller path via ed_enter */
        return;
    }
    char buf[4];
    int n = u8_encode(cp, buf);
    begin_edit(E, true);
    line_insert(E, E->cy, E->cx, buf, n);
    E->cx += n;
    E->want_col = -1;
    E->dirty = 1;
}

static void ed_enter(ed *E) {
    begin_edit(E, false);
    char *cur = E->lines[E->cy];
    size_t len = strlen(cur);
    size_t at = (size_t)E->cx > len ? len : (size_t)E->cx;

    char indent[256];
    size_t ni = 0, maxi = sizeof indent - 8;
    while (ni < at && ni < maxi && (cur[ni] == ' ' || cur[ni] == '\t')) {
        indent[ni] = cur[ni];
        ni++;
    }
    for (long k = (long)at - 1; k >= 0; k--) {
        if (cur[k] == ' ' || cur[k] == '\t') continue;
        if (cur[k] == '{') {
            memcpy(indent + ni, "    ", 4);
            ni += 4;
        }
        break;
    }
    indent[ni] = '\0';

    char *right = xstrdup(cur + at);
    cur[at] = '\0';
    size_t rl = strlen(right);
    char *nl = malloc(ni + rl + 1);
    memcpy(nl, indent, ni);
    memcpy(nl + ni, right, rl + 1);
    free(right);

    insert_line_at(E, E->cy + 1, nl);
    E->cy++;
    E->cx = (int)ni;
    E->want_col = -1;
    E->dirty = 1;
}

static void ed_backspace(ed *E) {
    if (E->cx > 0) {
        begin_edit(E, false);
        const char *s = E->lines[E->cy];
        int k = E->cx - 1;
        while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
        line_erase(E, E->cy, k, E->cx - k);
        E->cx = k;
        E->dirty = 1;
    } else if (E->cy > 0) {
        begin_edit(E, false);
        size_t plen = strlen(E->lines[E->cy - 1]);
        const char *cur = E->lines[E->cy];
        line_insert(E, E->cy - 1, (int)plen, cur, (int)strlen(cur));
        remove_line_at(E, E->cy);
        E->cy--;
        E->cx = (int)plen;
        E->dirty = 1;
    }
    E->want_col = -1;
    clamp_cursor(E);
}

static void ed_delete(ed *E) {
    const char *s = E->lines[E->cy];
    int len = (int)strlen(s);
    if (E->cx < len) {
        begin_edit(E, false);
        int k = E->cx + 1;
        while (k < len && ((unsigned char)s[k] & 0xC0) == 0x80) k++;
        line_erase(E, E->cy, E->cx, k - E->cx);
        E->dirty = 1;
    } else if (E->cy < E->nlines - 1) {
        begin_edit(E, false);
        line_insert(E, E->cy, (int)strlen(s), E->lines[E->cy + 1],
                    (int)strlen(E->lines[E->cy + 1]));
        remove_line_at(E, E->cy + 1);
        E->dirty = 1;
    }
    E->want_col = -1;
    clamp_cursor(E);
}

static void ed_move_home(ed *E) { E->cx = 0; E->want_col = -1; E->typing = 0; }
static void ed_move_end(ed *E) { E->cx = (int)strlen(E->lines[E->cy]); E->want_col = -1; E->typing = 0; }

static void ed_move_left(ed *E) {
    if (E->cx > 0) {
        const char *s = E->lines[E->cy];
        int k = E->cx - 1;
        while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
        E->cx = k;
    } else if (E->cy > 0) {
        E->cy--;
        E->cx = (int)strlen(E->lines[E->cy]);
    }
    E->want_col = -1;
    E->typing = 0;
}

static void ed_move_right(ed *E) {
    const char *s = E->lines[E->cy];
    int len = (int)strlen(s);
    if (E->cx < len) {
        int k = E->cx + 1;
        while (k < len && ((unsigned char)s[k] & 0xC0) == 0x80) k++;
        E->cx = k;
    } else if (E->cy < E->nlines - 1) {
        E->cy++;
        E->cx = 0;
    }
    E->want_col = -1;
    E->typing = 0;
}

static void ed_move_vert(ed *E, int dy) {
    int want = E->want_col;
    if (want < 0) want = dcol(E->lines[E->cy], E->cx);
    int target = E->cy + dy;
    if (target < 0) target = 0;
    if (target >= E->nlines) target = E->nlines - 1;
    E->cy = target;
    E->cx = bcol(E->lines[E->cy], want);
    E->want_col = want;
    E->typing = 0;
}

static void ed_page(ed *E, int dir) {
    int h = E->vh > 1 ? E->vh - 1 : 10;
    ed_move_vert(E, dir * h);
}

/* ------------------------------------------------------------------------- */
/* Rendering                                                                 */
/* ------------------------------------------------------------------------- */

static int put(fp_canvas *c, int x, int y, const char *s, fp_color fg,
               fp_color bg, int attrs) {
    if (!s || !*s) return x;
    fp_canvas_text(c, x, y, s, (fp_style){fg, bg, (uint8_t)attrs}, 10000);
    return x + text_width(s);
}

static void fill(fp_canvas *c, int x, int y, int w, int h, fp_color bg) {
    if (w > 0 && h > 0) fp_canvas_fill(c, (fp_rect){x, y, w, h}, bg);
}

static void draw_code(fp_canvas *c, int x, int y, int w, int sx,
                      const char *s, int st, const fp_theme *t) {
    tok toks[256];
    int nt = tokenize(s, st, toks, 256);
    int n = (int)strlen(s), i = 0, col = 0, ti = 0;
    while (i < n) {
        while (ti < nt && toks[ti].start + toks[ti].len <= i) ti++;
        int cls = ti < nt && i >= toks[ti].start ? toks[ti].cls : TK_TEXT;
        fp_style sty = {pal(t, cls), FP_NOCOLOR, 0};
        uint32_t cp;
        int nb = u8_decode(s + i, &cp);
        int cw = cp == '\t' ? 4 - (col % 4) : cp_width(cp);
        if (cp < 0x20 && cp != '\t') cw = 1;
        if (col >= sx && col + cw <= sx + w) {
            int px = x + col - sx;
            if (cp == '\t' || cp < 0x20) {
                for (int k = 0; k < cw; k++) fp_canvas_put(c, px + k, y, ' ', sty);
            } else {
                fp_canvas_put(c, px, y, cp, sty);
            }
        }
        col += cw;
        i += nb;
    }
}

static void draw_cursor(fp_canvas *c, int x, int y, int w, int sx, int col,
                        const char *line, int at, const fp_theme *t,
                        fp_color rowbg) {
    if (col < sx || col >= sx + w) return;
    uint32_t cp = ' ';
    if (line[at]) u8_decode(line + at, &cp);
    int span = cp == '\t' ? 4 - (col % 4) : cp_width(cp);
    if (span < 1) span = 1;
    if (col + span > sx + w) span = sx + w - col;
    fp_style st = {rowbg, t->accent, FP_BOLD};
    for (int k = 0; k < span; k++) {
        uint32_t ch = k == 0 && cp != '\t' ? cp : ' ';
        fp_canvas_put(c, x + col - sx + k, y, ch, st);
    }
}

static fp_color mix(fp_color a, fp_color b, double t) {
    return fp_color_lerp(a, b, t);
}

static void editor_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    ed *E = w->user;
    const fp_theme *t = fp_app_theme(E->app);
    if (r.w < 4 || r.h < 1) return;
    fp_rect oc = fp_canvas_set_clip(c, r);
    fp_canvas_fill(c, r, t->bg);

    int digits = ndigits(E->nlines);
    int g = digits + 3;
    if (g > r.w - 4) g = r.w / 2;
    int bar = E->nlines > r.h;
    int tx = r.x + g, tw = r.w - g - bar;
    if (tw < 1) tw = 1;
    E->vx = tx;
    E->vy = r.y;
    E->vw = tw;
    E->vh = r.h;

    int ccol = dcol(E->lines[E->cy], E->cx);
    if (E->cy < E->sy) E->sy = E->cy;
    if (E->cy >= E->sy + r.h) E->sy = E->cy - r.h + 1;
    int maxsy = E->nlines - r.h;
    if (maxsy < 0) maxsy = 0;
    if (E->sy > maxsy) E->sy = maxsy;
    if (E->sy < 0) E->sy = 0;
    if (ccol < E->sx) E->sx = ccol;
    if (ccol >= E->sx + tw) E->sx = ccol - tw + 1;
    if (E->sx < 0) E->sx = 0;

    fp_color gut_bg = mix(t->bg, t->surface, 0.55);
    fp_color cur_bg = mix(t->bg, t->accent, 0.07);

    for (int row = 0; row < r.h; row++) {
        int y = E->sy + row;
        int ry = r.y + row;
        int cur = y == E->cy;
        fp_color gbg = cur ? mix(gut_bg, t->accent, 0.16) : gut_bg;
        fp_color tbg = cur ? cur_bg : t->bg;
        fill(c, r.x, ry, g, 1, gbg);
        fill(c, tx, ry, tw, 1, tbg);

        if (y < E->nlines) {
            if (cur) put(c, r.x, ry, "\u258e", t->accent, gbg, FP_BOLD);
            char num[24];
            int len = snprintf(num, sizeof num, "%d", y + 1);
            int pad = digits - len;
            if (pad < 0) pad = 0;
            if (pad > 20) pad = 20;
            char padded[24];
            memset(padded, ' ', (size_t)pad);
            memcpy(padded + pad, num, (size_t)len + 1);
            put(c, r.x + 1, ry, padded, cur ? t->accent : t->muted, gbg,
                cur ? FP_BOLD : 0);
            put(c, r.x + g - 1, ry, "\u2502", t->border, gbg, 0);
            draw_code(c, tx, ry, tw, E->sx, E->lines[y], E->hl[y], t);
            if (cur) draw_cursor(c, tx, ry, tw, E->sx, ccol, E->lines[y],
                                 E->cx, t, tbg);
        } else {
            put(c, r.x + g - 1, ry, "\u2502", t->border, gbg, 0);
            put(c, tx, ry, "~", mix(t->muted, t->bg, 0.5), tbg, FP_DIM);
        }
    }

    if (E->nlines > r.h) {
        int track = r.h;
        int thumb = track * track / E->nlines;
        if (thumb < 1) thumb = 1;
        int maxsy2 = E->nlines - track;
        int pos = maxsy2 > 0 ? E->sy * (track - thumb) / maxsy2 : 0;
        for (int k = 0; k < track; k++)
            fp_canvas_put(c, r.x + r.w - 1, r.y + k,
                          k >= pos && k < pos + thumb ? 0x2588 : 0x2595,
                          (fp_style){t->border, FP_NOCOLOR, 0});
    }
    fp_canvas_set_clip(c, oc);
}

static void header_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    ed *E = w->user;
    const fp_theme *t = fp_app_theme(E->app);
    fp_rect oc = fp_canvas_set_clip(c, r);
    fill(c, r.x, r.y, r.w, r.h, t->surface);
    int y = r.y, x = r.x + 1;
    x = put(c, x, y, "\u25c6", t->accent, t->surface, FP_BOLD);
    x = put(c, x + 1, y, "felpa", t->text, t->surface, FP_BOLD);
    x = put(c, x + 2, y, "\u2502", t->border, t->surface, 0);
    x = put(c, x + 1, y, E->name, t->text, t->surface, 0);
    if (E->dirty) x = put(c, x + 1, y, "\u25cf", t->accent2, t->surface, 0);

    char info[96];
    snprintf(info, sizeof info, "Ln %d, Col %d ", E->cy + 1,
             dcol(E->lines[E->cy], E->cx) + 1);
    int bx = r.x + r.w - text_width(info) - 8;
    if (bx > x + 2) put(c, bx, y, info, t->muted, t->surface, 0);
    int badge = r.x + r.w - 8;
    if (badge > x + 2) put(c, badge, y, " C/C++ ", t->bg, t->accent, FP_BOLD);
    fp_canvas_set_clip(c, oc);
}

static void footer_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    ed *E = w->user;
    const fp_theme *t = fp_app_theme(E->app);
    fp_rect oc = fp_canvas_set_clip(c, r);
    fill(c, r.x, r.y, r.w, r.h, t->surface);
    int y = r.y, x = r.x + 1;
    struct { const char *key, *what; } hints[] = {
        {"Ctrl+S", " save"}, {"Ctrl+Z", " undo"}, {"F1", " keys"}, {"Ctrl+Q", " quit"},
    };
    for (size_t i = 0; i < sizeof hints / sizeof *hints; i++) {
        if (x + text_width(hints[i].key) + text_width(hints[i].what) + 3 > r.x + r.w)
            break;
        x = put(c, x, y, hints[i].key, t->accent, t->surface, FP_BOLD);
        x = put(c, x, y, hints[i].what, t->muted, t->surface, 0);
        x = put(c, x, y, "  \u00b7 ", t->border, t->surface, 0);
    }
    char right[96];
    snprintf(right, sizeof right, " %d lines  \u00b7  UTF-8  \u00b7  LF ", E->nlines);
    int rw = text_width(right);
    if (r.x + r.w - rw > x)
        put(c, r.x + r.w - rw, y, right, t->muted, t->surface, 0);
    fp_canvas_set_clip(c, oc);
}

static void help_measure(fp_widget *w, int *ww, int *hh) {
    (void)w;
    *ww = 64;
    *hh = 16;
}

static void help_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    ed *E = w->user;
    const fp_theme *t = fp_app_theme(E->app);
    fp_rect oc = fp_canvas_set_clip(c, r);
    fill(c, r.x, r.y, r.w, r.h, t->surface);
    int x = r.x + 2, y = r.y + 1;

    struct { const char *key, *what; } rows[] = {
        {"\u2191 \u2193 \u2190 \u2192", "move the cursor"},
        {"Home / End", "line start / line end"},
        {"PgUp / PgDn", "page up / page down"},
        {"Tab", "insert four spaces"},
        {"Ctrl+Z / Ctrl+Y", "undo / redo"},
        {"Ctrl+S", "save the file"},
        {"Ctrl+Q", "quit (twice when unsaved)"},
        {"F1 / Esc", "close this panel"},
    };
    put(c, x, y++, "navigation", t->accent2, t->surface, FP_BOLD);
    for (int i = 0; i < 4; i++) {
        put(c, x + 2, y, rows[i].key, t->text, t->surface, FP_BOLD);
        put(c, x + 26, y, rows[i].what, t->muted, t->surface, 0);
        y++;
    }
    y++;
    put(c, x, y++, "editing", t->accent2, t->surface, FP_BOLD);
    for (int i = 4; i < 7; i++) {
        put(c, x + 2, y, rows[i].key, t->text, t->surface, FP_BOLD);
        put(c, x + 26, y, rows[i].what, t->muted, t->surface, 0);
        y++;
    }
    y++;
    put(c, x, y++, "view", t->accent2, t->surface, FP_BOLD);
    put(c, x + 2, y, rows[7].key, t->text, t->surface, FP_BOLD);
    put(c, x + 26, y, rows[7].what, t->muted, t->surface, 0);
    fp_canvas_set_clip(c, oc);
}

/* ------------------------------------------------------------------------- */
/* Input                                                                     */
/* ------------------------------------------------------------------------- */

static void help_close(ed *E) {
    E->help_open = 0;
    fp_app_dismiss_modal(E->app);
    fp_widget_set_visible(E->help, false);
    fp_widget_focus(E->editor);
}

static void help_show(ed *E) {
    if (E->help_open) return;
    E->help_open = 1;
    fp_widget_set_visible(E->help, true);
    fp_app_set_modal(E->app, E->help);
    fp_widget_focus(E->help);
}

static bool help_key(fp_widget *w, const fp_event *ev) {
    ed *E = w->user;
    if (ev->type != FP_EV_KEY) return false;
    if (ev->key == FP_KEY_ESC || ev->key == FP_KEY_F1) {
        help_close(E);
        return true;
    }
    return true; /* modal: swallow everything else */
}

static bool editor_key(fp_widget *w, const fp_event *ev) {
    ed *E = w->user;
    if (ev->type != FP_EV_KEY) return false;
    int ctrl = ev->mods & FP_MOD_CTRL;
    if (ctrl) {
        uint32_t ch = ev->cp;
        if (ch >= 'A' && ch <= 'Z') ch += 32;
        if (ch == 's' || ch == 'q') return false; /* global hook */
        if (ch == 'z') { ed_undo(E); return true; }
        if (ch == 'y') { ed_redo(E); return true; }
        return false;
    }
    if (ev->key != FP_KEY_CHAR) E->confirm = 0;

    if (ev->key == FP_KEY_CHAR) {
        if (ev->cp == '\n') ed_enter(E);
        else if (ev->cp == '\t') {
            begin_edit(E, false);
            line_insert(E, E->cy, E->cx, "    ", 4);
            E->cx += 4;
            E->dirty = 1;
            E->want_col = -1;
        } else if (ev->cp >= 0x20) {
            ed_put_cp(E, ev->cp);
        }
        return true;
    }

    switch (ev->key) {
    case FP_KEY_ENTER: ed_enter(E); return true;
    case FP_KEY_TAB: {
        begin_edit(E, false);
        line_insert(E, E->cy, E->cx, "    ", 4);
        E->cx += 4;
        E->dirty = 1;
        E->want_col = -1;
        return true;
    }
    case FP_KEY_BACKSPACE: ed_backspace(E); return true;
    case FP_KEY_DELETE: ed_delete(E); return true;
    case FP_KEY_LEFT: ed_move_left(E); return true;
    case FP_KEY_RIGHT: ed_move_right(E); return true;
    case FP_KEY_UP: ed_move_vert(E, -1); return true;
    case FP_KEY_DOWN: ed_move_vert(E, 1); return true;
    case FP_KEY_PGUP: ed_page(E, -1); return true;
    case FP_KEY_PGDN: ed_page(E, 1); return true;
    case FP_KEY_HOME: ed_move_home(E); return true;
    case FP_KEY_END: ed_move_end(E); return true;
    default: return false;
    }
}

static bool editor_mouse(fp_widget *w, const fp_event *ev) {
    ed *E = w->user;
    if (ev->type != FP_EV_MOUSE) return false;
    if (ev->pressed && ev->button == FP_MOUSE_WHEEL_UP) {
        E->sy -= 3;
        if (E->sy < 0) E->sy = 0;
        return true;
    }
    if (ev->pressed && ev->button == FP_MOUSE_WHEEL_DOWN) {
        E->sy += 3;
        return true;
    }
    if (ev->button == FP_MOUSE_LEFT && (ev->pressed || ev->motion == 2)) {
        int row = ev->my - E->vy + E->sy;
        if (row < 0) row = 0;
        if (row >= E->nlines) row = E->nlines - 1;
        int col = ev->mx - E->vx + E->sx;
        if (col < 0) col = 0;
        E->cy = row;
        E->cx = bcol(E->lines[E->cy], col);
        E->want_col = -1;
        E->typing = 0;
        return true;
    }
    return false;
}

static bool global_key(fp_app *app, const fp_event *ev, void *ctx) {
    ed *E = ctx;
    if (ev->type != FP_EV_KEY) return false;
    if (ev->key == FP_KEY_F1) {
        if (E->help_open) help_close(E);
        else help_show(E);
        return true;
    }
    if (!(ev->mods & FP_MOD_CTRL)) return false;
    uint32_t ch = ev->cp;
    if (ch >= 'A' && ch <= 'Z') ch += 32;
    if (ch == 's') { ed_save(E); return true; }
    if (ch == 'q') {
        if (E->dirty && !E->confirm) {
            E->confirm = 1;
            notify(E, "unsaved changes: press Ctrl+Q again to quit");
            return true;
        }
        fp_app_quit(app);
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* Setup                                                                     */
/* ------------------------------------------------------------------------- */

static void ed_open(ed *E, const char *path) {
    snprintf(E->path, sizeof E->path, "%s", path);
    const char *base = strrchr(path, '/');
    snprintf(E->name, sizeof E->name, "%s", base ? base + 1 : path);

    FILE *f = fopen(path, "rb");
    if (!f) {
        set_text(E, "");
        if (errno != ENOENT) notify(E, "cannot open %s: %s", path, strerror(errno));
        return;
    }
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    size_t got;
    while ((got = fread(buf + len, 1, cap - len, f)) > 0) {
        len += got;
        if (len == cap) {
            cap *= 2;
            buf = realloc(buf, cap);
        }
    }
    fclose(f);
    buf[len] = '\0';
    set_text(E, buf);
    free(buf);
    E->dirty = 0;
}

static ed *ed_new(fp_app *app, const char *path) {
    ed *E = calloc(1, sizeof *E);
    E->app = app;
    E->want_col = -1;
    const char *p = path && *path ? path : "untitled.c";
    ed_open(E, p);
    clamp_cursor(E);
    return E;
}

static void build_ui(ed *E) {
    fp_app *app = E->app;
    const fp_theme *t = fp_app_theme(app);
    fp_widget *root = fp_app_root(app);
    fp_widget_set_padding(root, 0, 0, 0, 0);
    fp_widget_set_gap(root, 0);

    E->header = fp_custom_new(root, header_draw, NULL);
    fp_widget_set_size(E->header, 0, 1);
    E->header->user = E;

    E->editor = fp_custom_new(root, editor_draw, NULL);
    fp_widget_set_grow(E->editor, 1);
    fp_widget_set_border(E->editor, FP_BORDER_ROUNDED, t->border);
    E->editor->title = E->name;
    E->editor->user = E;
    E->editor->focusable = 1;
    E->editor->on_key = editor_key;
    E->editor->on_mouse = editor_mouse;

    E->footer = fp_custom_new(root, footer_draw, NULL);
    fp_widget_set_size(E->footer, 0, 1);
    E->footer->user = E;

    E->help = fp_custom_new(fp_app_overlay(app), help_draw, help_measure);
    fp_widget_set_size(E->help, 64, 16);
    fp_widget_set_border(E->help, FP_BORDER_HEAVY, t->accent);
    E->help->title = " keys ";
    fp_widget_set_centered(E->help);
    E->help->user = E;
    E->help->focusable = 1;
    E->help->on_key = help_key;
    fp_widget_set_visible(E->help, false);

    fp_widget_focus(E->editor);
    fp_app_on_key(app, global_key, E);
}

static void ed_free(ed *E) {
    for (int i = 0; i < E->nlines; i++) free(E->lines[i]);
    free(E->lines);
    free(E->hl);
    snap_free(E->undo, E->nundo);
    snap_free(E->redo, E->nredo);
    free(E->undo);
    free(E->redo);
    free(E);
}

int main(int argc, char **argv) {
    const char *path = NULL;
    int light = 0, dump = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--light") == 0) light = 1;
        else if (strcmp(argv[i], "--dump") == 0) dump = 1;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("usage: felpa [--light] [--dump] [file]\n");
            return 0;
        } else if (!path) path = argv[i];
    }

    fp_app *app = dump ? fp_app_new_headless(100, 28) : fp_app_new();
    if (!app) {
        fprintf(stderr, "felpa: cannot start the app\n");
        return 1;
    }
    if (light) fp_app_set_theme(app, fp_theme_light());

    ed *E = ed_new(app, path);
    build_ui(E);

    int rc = 0;
    if (dump) {
        fp_app_step(app, 16, NULL);
        fp_app_step(app, 16, NULL);
        char *text = fp_app_dump_text(app);
        if (text) {
            fputs(text, stdout);
            free(text);
        }
    } else {
        rc = fp_app_run(app);
    }
    ed_free(E);
    fp_app_free(app);
    return rc;
}
