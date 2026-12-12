/* Text, color, geometry and theme utilities. */
#include "internal.h"
#include <stdio.h>
#include <math.h>

char *fp__strndup(const char *s, size_t n) {
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

fp_rect fp__rect_intersect(fp_rect a, fp_rect b) {
    int x1 = FP_MAX(a.x, b.x), y1 = FP_MAX(a.y, b.y);
    int x2 = FP_MIN(a.x + a.w, b.x + b.w), y2 = FP_MIN(a.y + a.h, b.y + b.h);
    fp_rect r = {x1, y1, x2 - x1, y2 - y1};
    if (r.w < 0) r.w = 0;
    if (r.h < 0) r.h = 0;
    return r;
}

bool fp__rect_contains(fp_rect r, int x, int y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

/* ---- UTF-8 --------------------------------------------------------------- */

size_t fp_utf8_decode(const char *s, size_t n, uint32_t *cp) {
    const unsigned char *u = (const unsigned char *)s;
    if (n == 0) { *cp = 0; return 0; }
    unsigned c = u[0];
    size_t need;
    uint32_t v;
    if (c < 0x80) { *cp = c; return 1; }
    if ((c & 0xE0) == 0xC0) { need = 1; v = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { need = 2; v = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { need = 3; v = c & 0x07; }
    else { *cp = 0xFFFD; return 1; }           /* invalid lead byte */
    if (n < need + 1) { *cp = 0xFFFD; return 1; }
    for (size_t i = 1; i <= need; i++) {
        if ((u[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        v = (v << 6) | (u[i] & 0x3F);
    }
    *cp = v;
    return need + 1;
}

size_t fp_utf8_encode(uint32_t cp, char *out) {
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


int fp_cp_width(uint32_t cp) {
    if (cp == 0) return 0;
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) return 0;
    if (cp < 0x300) return 1;                  /* fast path: Latin */
    if (fp__is_zero_width(cp)) return 0;
    if (fp__is_wide(cp)) return 2;
    return 1;
}

int fp_text_width(const char *s) {
    int w = 0;
    size_t n = strlen(s), i = 0;
    while (i < n) {
        uint32_t cp;
        i += fp_utf8_decode(s + i, n - i, &cp);
        w += fp_cp_width(cp);
    }
    return w;
}

/* ---- color --------------------------------------------------------------- */

fp_color fp_color_lerp(fp_color a, fp_color b, double t) {
    t = FP_CLAMP(t, 0.0, 1.0);
    if (!a.set) return b;
    if (!b.set) return a;
    fp_color c;
    c.r = (uint8_t)(a.r + (b.r - a.r) * t + 0.5);
    c.g = (uint8_t)(a.g + (b.g - a.g) * t + 0.5);
    c.b = (uint8_t)(a.b + (b.b - a.b) * t + 0.5);
    c.set = 1;
    return c;
}

/* ---- events -------------------------------------------------------------- */

fp_event fp_ev_key(int key, uint32_t cp, int mods) {
    fp_event e;
    memset(&e, 0, sizeof e);
    e.type = FP_EV_KEY;
    e.key = key;
    e.cp = cp;
    e.mods = mods;
    e.button = FP_MOUSE_NONE;
    return e;
}

fp_event fp_ev_char(uint32_t cp) {
    return fp_ev_key(FP_KEY_CHAR, cp, 0);
}

fp_event fp_ev_mouse(int x, int y, int button, int pressed) {
    fp_event e;
    memset(&e, 0, sizeof e);
    e.type = FP_EV_MOUSE;
    e.mx = x;
    e.my = y;
    e.button = button;
    e.pressed = pressed;
    return e;
}

/* ---- themes -------------------------------------------------------------- */

fp_theme fp_theme_dark(void) {
    fp_theme t = {
        .bg       = FP_RGB(0x0f, 0x11, 0x17),
        .surface  = FP_RGB(0x18, 0x1b, 0x26),
        .text     = FP_RGB(0xe6, 0xe9, 0xf2),
        .muted    = FP_RGB(0x7c, 0x84, 0x98),
        .accent   = FP_RGB(0x7a, 0xa2, 0xf7),
        .accent2  = FP_RGB(0xbb, 0x9a, 0xf7),
        .success  = FP_RGB(0x9e, 0xce, 0x6a),
        .warning  = FP_RGB(0xe0, 0xaf, 0x68),
        .danger   = FP_RGB(0xf7, 0x76, 0x8e),
        .border   = FP_RGB(0x2e, 0x34, 0x48),
    };
    return t;
}

fp_theme fp_theme_light(void) {
    fp_theme t = {
        .bg       = FP_RGB(0xf6, 0xf7, 0xfb),
        .surface  = FP_RGB(0xff, 0xff, 0xff),
        .text     = FP_RGB(0x1d, 0x23, 0x33),
        .muted    = FP_RGB(0x6b, 0x72, 0x85),
        .accent   = FP_RGB(0x2e, 0x5f, 0xd8),
        .accent2  = FP_RGB(0x7a, 0x3e, 0xc9),
        .success  = FP_RGB(0x2e, 0x8b, 0x3a),
        .warning  = FP_RGB(0xb5, 0x73, 0x00),
        .danger   = FP_RGB(0xc7, 0x2e, 0x46),
        .border   = FP_RGB(0xc9, 0xcf, 0xdd),
    };
    return t;
}

/* ---- input event constructors -------------------------------------------- */

fp_event fp_ev_paste(uint32_t cp) {
    return fp_ev_key(FP_KEY_CHAR, cp, FP_MOD_PASTE);
}

fp_event fp_ev_mouse_move(int x, int y, int button) {
    fp_event e = fp_ev_mouse(x, y, button < 0 ? FP_MOUSE_NONE : button, 0);
    e.motion = button < 0 ? 1 : 2;
    return e;
}

fp_event fp_ev_focus(bool gained) {
    fp_event e;
    memset(&e, 0, sizeof e);
    e.type = FP_EV_FOCUS;
    e.pressed = gained ? 1 : 0;
    e.button = FP_MOUSE_NONE;
    return e;
}

/* ---- OKLab --------------------------------------------------------------- */

static double srgb_to_linear(double c) {
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double linear_to_srgb(double c) {
    c = FP_CLAMP(c, 0.0, 1.0);
    return c <= 0.0031308 ? 12.92 * c : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

static void rgb_to_oklab(fp_color c, double *L, double *A, double *B) {
    double r = srgb_to_linear(c.r / 255.0), g = srgb_to_linear(c.g / 255.0), b = srgb_to_linear(c.b / 255.0);
    double l = 0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b;
    double m = 0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b;
    double s = 0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b;
    double l_ = cbrt(l), m_ = cbrt(m), s_ = cbrt(s);
    *L = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_;
    *A = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_;
    *B = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_;
}

static uint8_t to_byte(double v) {
    double x = linear_to_srgb(v) * 255.0 + 0.5;
    return (uint8_t)FP_CLAMP(x, 0.0, 255.0);
}

fp_color fp_color_lerp_oklab(fp_color a, fp_color b, double t) {
    t = FP_CLAMP(t, 0.0, 1.0);
    if (!a.set) return b;
    if (!b.set) return a;
    double L1, A1, B1, L2, A2, B2;
    rgb_to_oklab(a, &L1, &A1, &B1);
    rgb_to_oklab(b, &L2, &A2, &B2);
    double L = L1 + (L2 - L1) * t, A = A1 + (A2 - A1) * t, B = B1 + (B2 - B1) * t;
    double l_ = L + 0.3963377774 * A + 0.2158037573 * B;
    double m_ = L - 0.1055613458 * A - 0.0638541728 * B;
    double s_ = L - 0.0894841775 * A - 1.2914855480 * B;
    double l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    double r = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    double g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    double bl = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
    fp_color c = {to_byte(r), to_byte(g), to_byte(bl), 1};
    return c;
}
