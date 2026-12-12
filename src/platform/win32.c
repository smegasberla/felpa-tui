/* Windows backend: Windows Terminal, conhost (Windows 10 1703+).
 *
 * Console input records are translated into the same VT byte sequences that
 * POSIX terminals send, so the shared input parser handles both. Output uses
 * virtual terminal processing (ANSI escapes) with UTF-8 code page. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../internal.h"
#include <windows.h>

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#ifndef DISABLE_NEWLINE_AUTO_RETURN
#define DISABLE_NEWLINE_AUTO_RETURN 0x0008
#endif

static HANDLE g_in = INVALID_HANDLE_VALUE;
static HANDLE g_out = INVALID_HANDLE_VALUE;
static DWORD g_in_mode, g_out_mode;
static int g_have_modes = 0;
static int g_active = 0;
static int g_resized = 0;
static DWORD g_buttons = 0;
static WCHAR g_high_surrogate = 0;

static uint8_t g_pend[8192];
static size_t g_npend = 0;

static const char k_enter[] = "\x1b[?1049h\x1b[?25l\x1b[2J";
static const char k_leave[] = "\x1b[0m\x1b[?25h\x1b[?1049l";

static void pend_add(const char *s, size_t n) {
    if (g_npend + n > sizeof g_pend) return;      /* drop on overflow (cannot happen in practice) */
    memcpy(g_pend + g_npend, s, n);
    g_npend += n;
}

static void pend_add_cp(uint32_t cp) {
    char u[4];
    size_t n = fp_utf8_encode(cp, u);
    pend_add(u, n);
}

int fp__plat_is_tty(void) {
    DWORD m;
    HANDLE i = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE);
    return GetConsoleMode(i, &m) && GetConsoleMode(o, &m);
}

int fp__plat_init(void) {
    if (g_active) return 0;
    g_in = GetStdHandle(STD_INPUT_HANDLE);
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (g_in == INVALID_HANDLE_VALUE || g_out == INVALID_HANDLE_VALUE) return -1;
    if (!GetConsoleMode(g_in, &g_in_mode) || !GetConsoleMode(g_out, &g_out_mode)) return -1;
    g_have_modes = 1;

    /* Input: raw records, mouse, window events; no line editing, no Ctrl+C signal. */
    DWORD in_mode = ENABLE_WINDOW_INPUT | ENABLE_MOUSE_INPUT | ENABLE_EXTENDED_FLAGS;
    if (!SetConsoleMode(g_in, in_mode)) return -1;
    DWORD out_mode = g_out_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN;
    if (!SetConsoleMode(g_out, out_mode)) return -1;
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    g_active = 1;
    g_npend = 0;
    fp__plat_write(k_enter, sizeof k_enter - 1);
    return 0;
}

void fp__plat_shutdown(void) {
    if (!g_active) return;
    g_active = 0;
    fp__plat_write(k_leave, sizeof k_leave - 1);
    if (g_have_modes) {
        SetConsoleMode(g_in, g_in_mode);
        SetConsoleMode(g_out, g_out_mode);
    }
}

int fp__plat_size(int *w, int *h) {
    CONSOLE_SCREEN_BUFFER_INFO info;
    HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetConsoleScreenBufferInfo(o, &info)) {
        *w = info.srWindow.Right - info.srWindow.Left + 1;
        *h = info.srWindow.Bottom - info.srWindow.Top + 1;
        if (*w > 0 && *h > 0) return 0;
    }
    *w = 80;
    *h = 24;
    return -1;
}

int fp__plat_write(const char *s, size_t n) {
    size_t off = 0;
    while (off < n) {
        DWORD written = 0;
        if (!WriteFile(g_out, s + off, (DWORD)(n - off), &written, NULL) || written == 0)
            return -1;
        off += written;
    }
    return 0;
}

static const char *vk_sequence(WORD vk, int ctrl_or_shift) {
    (void)ctrl_or_shift;
    switch (vk) {
    case VK_UP:     return "\x1b[A";
    case VK_DOWN:   return "\x1b[B";
    case VK_RIGHT:  return "\x1b[C";
    case VK_LEFT:   return "\x1b[D";
    case VK_HOME:   return "\x1b[H";
    case VK_END:    return "\x1b[F";
    case VK_PRIOR:  return "\x1b[5~";
    case VK_NEXT:   return "\x1b[6~";
    case VK_INSERT: return "\x1b[2~";
    case VK_DELETE: return "\x1b[3~";
    case VK_F1:     return "\x1bOP";
    case VK_F2:     return "\x1bOQ";
    case VK_F3:     return "\x1bOR";
    case VK_F4:     return "\x1bOS";
    case VK_F5:     return "\x1b[15~";
    case VK_F6:     return "\x1b[17~";
    case VK_F7:     return "\x1b[18~";
    case VK_F8:     return "\x1b[19~";
    case VK_F9:     return "\x1b[20~";
    case VK_F10:    return "\x1b[21~";
    case VK_F11:    return "\x1b[23~";
    case VK_F12:    return "\x1b[24~";
    default:        return NULL;
    }
}

static void translate_key(const KEY_EVENT_RECORD *k) {
    if (!k->bKeyDown) return;
    DWORD cs = k->dwControlKeyState;
    int shift = (cs & SHIFT_PRESSED) != 0;
    int alt = (cs & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) != 0;
    WORD vk = k->wVirtualKeyCode;

    if (vk == VK_TAB) {
        if (shift) pend_add("\x1b[Z", 3);
        else pend_add("\t", 1);
        return;
    }
    if (vk == VK_RETURN) { if (alt) pend_add("\x1b", 1); pend_add("\r", 1); return; }
    if (vk == VK_BACK)   { if (alt) pend_add("\x1b", 1); pend_add("\x7f", 1); return; }
    if (vk == VK_ESCAPE) { pend_add("\x1b", 1); return; }

    const char *seq = vk_sequence(vk, shift);
    if (seq && k->uChar.UnicodeChar == 0) {
        pend_add(seq, strlen(seq));
        return;
    }

    WCHAR ch = k->uChar.UnicodeChar;
    if (ch == 0) return;
    if (alt) pend_add("\x1b", 1);
    if (ch >= 0xD800 && ch <= 0xDBFF) { g_high_surrogate = ch; return; }
    if (ch >= 0xDC00 && ch <= 0xDFFF) {
        if (g_high_surrogate) {
            uint32_t cp = 0x10000 + (((uint32_t)g_high_surrogate - 0xD800) << 10) + ((uint32_t)ch - 0xDC00);
            g_high_surrogate = 0;
            pend_add_cp(cp);
        }
        return;
    }
    g_high_surrogate = 0;
    pend_add_cp((uint32_t)ch);
}

static void translate_mouse(const MOUSE_EVENT_RECORD *m, int ox, int oy) {
    int x = m->dwMousePosition.X - ox + 1;
    int y = m->dwMousePosition.Y - oy + 1;
    if (x < 1) x = 1;
    if (y < 1) y = 1;
    char seq[64];
    if (m->dwEventFlags & MOUSE_WHEELED) {
        int delta = (int)HIWORD(m->dwButtonState);
        int b = delta > 0 ? 64 : 65;
        snprintf(seq, sizeof seq, "\x1b[<%d;%d;%dM", b, x, y);
        pend_add(seq, strlen(seq));
        return;
    }
    if (m->dwEventFlags & MOUSE_MOVED) return;           /* hover: ignored */
    DWORD now = m->dwButtonState & 0xFFFF;
    DWORD changed = now ^ g_buttons;
    g_buttons = now;
    static const DWORD masks[3] = {FROM_LEFT_1ST_BUTTON_PRESSED, RIGHTMOST_BUTTON_PRESSED, FROM_LEFT_2ND_BUTTON_PRESSED};
    static const int codes[3] = {0, 2, 1};   /* left, right, middle (xterm numbering) */
    for (int i = 0; i < 3; i++) {
        if (!(changed & masks[i])) continue;
        int pressed = (now & masks[i]) != 0;
        snprintf(seq, sizeof seq, "\x1b[<%d;%d;%d%c", codes[i], x, y, pressed ? 'M' : 'm');
        pend_add(seq, strlen(seq));
    }
}

int fp__plat_read(uint8_t *buf, size_t cap, int timeout_ms) {
    if (g_npend == 0) {
        DWORD wait = WaitForSingleObject(g_in, (DWORD)(timeout_ms < 0 ? 0 : timeout_ms));
        if (wait == WAIT_TIMEOUT) return 0;
        if (wait != WAIT_OBJECT_0) return -1;
        DWORD count = 0;
        if (!GetNumberOfConsoleInputEvents(g_in, &count) || count == 0) return 0;
        INPUT_RECORD recs[64];
        DWORD got = 0;
        if (!ReadConsoleInputW(g_in, recs, 64, &got)) return -1;
        CONSOLE_SCREEN_BUFFER_INFO info;
        int ox = 0, oy = 0;
        if (GetConsoleScreenBufferInfo(g_out, &info)) {
            ox = info.srWindow.Left;
            oy = info.srWindow.Top;
        }
        for (DWORD i = 0; i < got; i++) {
            switch (recs[i].EventType) {
            case KEY_EVENT:         translate_key(&recs[i].Event.KeyEvent); break;
            case MOUSE_EVENT:       translate_mouse(&recs[i].Event.MouseEvent, ox, oy); break;
            case WINDOW_BUFFER_SIZE_EVENT: g_resized = 1; break;
            default: break;
            }
        }
        if (g_npend == 0) return 0;
    }
    size_t n = g_npend < cap ? g_npend : cap;
    memcpy(buf, g_pend, n);
    memmove(g_pend, g_pend + n, g_npend - n);
    g_npend -= n;
    return (int)n;
}

int fp__plat_take_resize(void) {
    if (g_resized) {
        g_resized = 0;
        return 1;
    }
    return 0;
}

double fp__plat_now_ms(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
}

int fp__plat_truecolor(void) {
    return 1;   /* Windows Terminal and conhost (1703+) support 24-bit color */
}

/* ---- post queue support: a spin lock (posted work is also polled every frame) */
static volatile LONG g_post_lock = 0;

void fp__plat_lock(void) {
    while (InterlockedExchange(&g_post_lock, 1) != 0) Sleep(0);
}

void fp__plat_unlock(void) {
    InterlockedExchange(&g_post_lock, 0);
}

/* The Windows loop waits at most 16 ms while work is queued, so no wake-up is needed. */
void fp__plat_wake(void) {}

void fp__plat_feature(const char *seq) { fp__plat_write(seq, strlen(seq)); }
