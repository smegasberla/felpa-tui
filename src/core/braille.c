/* Braille plotting canvas: 2x4 sub-cell resolution per terminal cell.
 *
 * Charts, gauges and sparklines are all drawn through this, which is what makes
 * them look smooth at terminal resolution: a 40x10 cell area is an 80x40 dot
 * grid.
 */
#include "internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct fp_braille {
    int cols, rows;
    int gw, gh;          /* dot grid dimensions */
    uint8_t *dots;
    fp_color *colors;
};

/* Braille bit for (dx = 0..1, dy = 0..3) inside a cell. */
static const uint8_t k_dot_bit[8] = {0x01, 0x02, 0x04, 0x40, 0x08, 0x10, 0x20, 0x80};

fp_braille *fp_braille_new(int cols, int rows) {
    fp_braille *b = (fp_braille *)calloc(1, sizeof *b);
    if (!b) return NULL;
    fp_braille_resize(b, cols, rows);
    return b;
}

void fp_braille_free(fp_braille *b) {
    if (!b) return;
    free(b->dots);
    free(b->colors);
    free(b);
}

void fp_braille_resize(fp_braille *b, int cols, int rows) {
    if (!b) return;
    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;
    if (cols == b->cols && rows == b->rows && b->dots) return;
    free(b->dots);
    free(b->colors);
    b->cols = cols;
    b->rows = rows;
    b->gw = cols * 2;
    b->gh = rows * 4;
    b->dots = (uint8_t *)calloc((size_t)cols * (size_t)rows, 1);
    b->colors = (fp_color *)calloc((size_t)cols * (size_t)rows, sizeof(fp_color));
}

void fp_braille_clear(fp_braille *b) {
    if (!b) return;
    memset(b->dots, 0, (size_t)b->cols * (size_t)b->rows);
    memset(b->colors, 0, (size_t)b->cols * (size_t)b->rows * sizeof(fp_color));
}

void fp_braille_dot(fp_braille *b, double x, double y, fp_color c, double alpha) {
    if (!b || alpha <= 0.0) return;
    int ix = (int)lround(x), iy = (int)lround(y);
    if (ix < 0 || iy < 0 || ix >= b->gw || iy >= b->gh) return;
    int cell = (iy >> 2) * b->cols + (ix >> 1);
    b->dots[cell] |= k_dot_bit[((ix & 1) << 2) | (iy & 3)];
    fp_color *col = &b->colors[cell];
    if (!col->set) {
        *col = c;
        col->set = 1;
    } else {
        *col = fp_color_lerp(*col, c, FP_CLAMP(alpha, 0.0, 1.0));
        col->set = 1;
    }
}

void fp_braille_line(fp_braille *b, double x0, double y0, double x1, double y1, fp_color c,
                     double alpha) {
    if (!b) return;
    double dx = x1 - x0, dy = y1 - y0;
    double steps = fabs(dx) > fabs(dy) ? fabs(dx) : fabs(dy);
    int n = (int)steps;
    if (n <= 0) {
        fp_braille_dot(b, x0, y0, c, alpha);
        return;
    }
    for (int i = 0; i <= n; i++) {
        double t = (double)i / (double)n;
        fp_braille_dot(b, x0 + dx * t, y0 + dy * t, c, alpha);
    }
}

void fp_braille_rect(fp_braille *b, fp_rect r, fp_color c) {
    if (!b) return;
    for (int x = r.x; x < r.x + r.w; x++) {
        fp_braille_dot(b, x, r.y, c, 1.0);
        fp_braille_dot(b, x, r.y + r.h - 1, c, 1.0);
    }
    for (int y = r.y; y < r.y + r.h; y++) {
        fp_braille_dot(b, r.x, y, c, 1.0);
        fp_braille_dot(b, r.x + r.w - 1, y, c, 1.0);
    }
}

void fp_braille_series(fp_braille *b, const double *data, int n, double min, double max,
                       fp_color a, fp_color b2) {
    if (!b || !data || n < 2) return;
    if (max <= min) max = min + 1.0;
    double gw = (double)(b->gw - 1);
    double gh = (double)(b->gh - 1);
    int span = (int)gw + 1;

    /* Pass 1: area fill under the curve, one solid run per dot column, so it
     * reads as a wash instead of a speckle. */
    for (int x = 0; x < span; x++) {
        double t = span > 1 ? (double)x / (double)(span - 1) : 0.0;
        double pos = t * (double)(n - 1);
        int i0 = (int)pos;
        if (i0 > n - 2) i0 = n - 2;
        double f = pos - (double)i0;
        double v = data[i0] + (data[i0 + 1] - data[i0]) * f;
        double u = FP_CLAMP((v - min) / (max - min), 0.0, 1.0);
        int y = (int)lround(gh - u * gh);
        fp_color col = fp_color_lerp(a, b2, t);
        for (int fy = y + 1; fy <= (int)gh; fy++) fp_braille_dot(b, (double)x, (double)fy, col, 0.22);
    }
    /* Pass 2: the curve itself on top of its fill. */
    int px = -1, py = -1;
    for (int i = 0; i < n; i++) {
        double t = (double)i / (double)(n - 1);
        double v = FP_CLAMP((data[i] - min) / (max - min), 0.0, 1.0);
        int x = (int)lround(t * gw);
        int y = (int)lround(gh - v * gh);
        fp_color col = fp_color_lerp(a, b2, t);
        if (px >= 0) fp_braille_line(b, (double)px, (double)py, (double)x, (double)y, col, 1.0);
        px = x;
        py = y;
    }
}

void fp_braille_render(const fp_braille *b, fp_canvas *c, fp_rect r) {
    if (!b || !c) return;
    int cols = r.w < b->cols ? r.w : b->cols;
    int rows = r.h < b->rows ? r.h : b->rows;
    for (int y = 0; y < rows; y++) {
        for (int x = 0; x < cols; x++) {
            uint8_t bits = b->dots[y * b->cols + x];
            if (!bits) continue;
            fp_color col = b->colors[y * b->cols + x];
            if (!col.set) continue;
            fp_style st = {col, {0}, 0};
            fp_canvas_put(c, r.x + x, r.y + y, 0x2800u + bits, st);
        }
    }
}
