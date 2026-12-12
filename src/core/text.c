/* Word wrapping helpers used by labels and the text area. */
#include "internal.h"

size_t fp__fit_bytes(const char *s, size_t len, int width) {
    size_t i = 0;
    int w = 0;
    while (i < len) {
        uint32_t cp;
        size_t k = fp_utf8_decode(s + i, len - i, &cp);
        int cw = fp_cp_width(cp);
        if (w + cw > width) break;
        w += cw;
        i += k;
    }
    if (i == 0 && len > 0) {            /* always make progress */
        uint32_t cp;
        i = fp_utf8_decode(s, len, &cp);
    }
    return i;
}

typedef struct { char **v; int n, cap; } line_list;

static void line_push(line_list *L, const char *s, size_t len) {
    if (L->n == L->cap) {
        int nc = L->cap ? L->cap * 2 : 8;
        char **nv = (char **)realloc(L->v, sizeof(char *) * (size_t)nc);
        if (!nv) abort();
        L->v = nv;
        L->cap = nc;
    }
    /* trim trailing spaces of the visible line */
    while (len > 0 && s[len - 1] == ' ') len--;
    L->v[L->n++] = fp__strndup(s, len);
}

char **fp__wrap_text(const char *s, int width, int *n) {
    line_list L = {NULL, 0, 0};
    if (width < 1) width = 1;
    const char *p = s ? s : "";
    for (;;) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        size_t pos = 0;
        if (len == 0) line_push(&L, p, 0);
        while (pos < len) {
            size_t rest = len - pos;
            size_t fit = fp__fit_bytes(p + pos, rest, width);
            if (fit >= rest) {
                line_push(&L, p + pos, rest);
                break;
            }
            /* break at the last space that fits, if any */
            size_t brk = 0;
            for (size_t k = fit; k > 0; k--) {
                if (p[pos + k] == ' ') { brk = k; break; }
            }
            if (brk > 0) {
                line_push(&L, p + pos, brk);
                pos += brk + 1;
                while (pos < len && p[pos] == ' ') pos++;
            } else {
                line_push(&L, p + pos, fit);
                pos += fit;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    *n = L.n;
    return L.v;
}

void fp__free_lines(char **lines, int n) {
    if (!lines) return;
    for (int i = 0; i < n; i++) free(lines[i]);
    free(lines);
}
