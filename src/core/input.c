/* Incremental terminal input parser: bytes -> fp_event.
 * Understands UTF-8, control keys, CSI / SS3 sequences (arrows, F-keys,
 * modifiers), SGR mouse reports, and Alt+key. Partial sequences are kept
 * until more bytes arrive; fp__input_flush() resolves a lone ESC. */
#include "internal.h"

typedef struct {
    fp_event ev;
    int has_ev;
    size_t used;
    int need_more;
    int paste_mode;     /* 0 none, 1 start of bracketed paste, 2 end */
} parse_result;

static int parse_int(const char *p, size_t n, size_t *pos, int *out) {
    int v = 0, any = 0;
    while (*pos < n && p[*pos] >= '0' && p[*pos] <= '9') {
        if (v < 100000) v = v * 10 + (p[*pos] - '0');
        (*pos)++;
        any = 1;
    }
    *out = v;
    return any;
}

static int mods_from_param(int m) {
    /* xterm encodes modifiers as 1 + bitmask(shift=1, alt=2, ctrl=4). */
    if (m <= 1) return 0;
    return (m - 1) & 7;
}

static fp_event key_ev(int key, int mods) {
    return fp_ev_key(key, 0, mods);
}

static void parse_sgr_mouse(const char *p, size_t n, parse_result *r, char final) {
    /* p points after "ESC [ <" ; format: b;x;y then M or m */
    size_t pos = 0;
    int b = 0, x = 0, y = 0;
    parse_int(p, n, &pos, &b);
    if (pos < n && p[pos] == ';') pos++;
    parse_int(p, n, &pos, &x);
    if (pos < n && p[pos] == ';') pos++;
    parse_int(p, n, &pos, &y);
    fp_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = FP_EV_MOUSE;
    ev.mx = x > 0 ? x - 1 : 0;
    ev.my = y > 0 ? y - 1 : 0;
    ev.button = FP_MOUSE_NONE;
    if (b & 32) {                           /* pointer motion: hover or drag */
        ev.motion = ((b & 3) == 3) ? 1 : 2;
        if (ev.motion == 2) ev.button = b & 3;
        if (b & 4) ev.mods |= FP_MOD_SHIFT;
        if (b & 8) ev.mods |= FP_MOD_ALT;
        if (b & 16) ev.mods |= FP_MOD_CTRL;
        r->ev = ev;
        r->has_ev = 1;
        return;
    }
    if (b & 64) {
        ev.button = (b & 1) ? FP_MOUSE_WHEEL_DOWN : FP_MOUSE_WHEEL_UP;
        ev.pressed = 1;
    } else {
        ev.button = b & 3;
        ev.pressed = (final == 'M') ? 1 : 0;
    }
    if (b & 4) ev.mods |= FP_MOD_SHIFT;
    if (b & 8) ev.mods |= FP_MOD_ALT;
    if (b & 16) ev.mods |= FP_MOD_CTRL;
    r->ev = ev;
    r->has_ev = 1;
}

static void parse_csi(const char *p, size_t n, parse_result *r) {
    /* p points after "ESC [". Find the final byte (0x40..0x7E). */
    size_t i = 0;
    while (i < n && p[i] >= 0x20 && p[i] <= 0x3F) i++;
    if (i >= n) {
        if (n > 32) {                       /* garbage: drop it */
            r->used = n;
            return;
        }
        r->need_more = 1;
        return;
    }
    char final = p[i];
    r->used = i + 1 + 2;                    /* +2 for "ESC [" */
    const char *params = p;
    size_t plen = i;

    if (plen > 0 && params[0] == '<' && (final == 'M' || final == 'm')) {
        parse_sgr_mouse(params + 1, plen - 1, r, final);
        return;
    }

    /* split params: "n" or "n;m" */
    int first = 0, second = 0;
    size_t pos = 0;
    parse_int(params, plen, &pos, &first);
    if (pos < plen && params[pos] == ';') {
        pos++;
        parse_int(params, plen, &pos, &second);
    }
    int mods = mods_from_param(second);

    /* Focus reports (ESC [ I / ESC [ O) and kitty keyboard (CSI code ; mods u). */
    if (plen == 0 && final == 'I') { r->ev = fp_ev_focus(true); r->has_ev = 1; return; }
    if (plen == 0 && final == 'O') { r->ev = fp_ev_focus(false); r->has_ev = 1; return; }
    if (final == 'u' && first > 0) {
        int key_mods = mods;
        switch (first) {
        case 13:  r->ev = key_ev(FP_KEY_ENTER, key_mods); break;
        case 9:   r->ev = key_ev(FP_KEY_TAB, key_mods); break;
        case 27:  r->ev = key_ev(FP_KEY_ESC, key_mods); break;
        case 127: r->ev = key_ev(FP_KEY_BACKSPACE, key_mods); break;
        default:  r->ev = fp_ev_key(FP_KEY_CHAR, (uint32_t)first, key_mods); break;
        }
        r->has_ev = 1;
        return;
    }

    switch (final) {
    case 'A': r->ev = key_ev(FP_KEY_UP, mods); break;
    case 'B': r->ev = key_ev(FP_KEY_DOWN, mods); break;
    case 'C': r->ev = key_ev(FP_KEY_RIGHT, mods); break;
    case 'D': r->ev = key_ev(FP_KEY_LEFT, mods); break;
    case 'H': r->ev = key_ev(FP_KEY_HOME, mods); break;
    case 'F': r->ev = key_ev(FP_KEY_END, mods); break;
    case 'Z': r->ev = key_ev(FP_KEY_BACKTAB, FP_MOD_SHIFT); break;
    case '~':
        switch (first) {
        case 1: case 7: r->ev = key_ev(FP_KEY_HOME, mods); break;
        case 4: case 8: r->ev = key_ev(FP_KEY_END, mods); break;
        case 200: r->paste_mode = 1; return;          /* bracketed paste start */
        case 201: r->paste_mode = 2; return;          /* bracketed paste end */
        case 2: r->ev = key_ev(FP_KEY_INSERT, mods); break;
        case 3: r->ev = key_ev(FP_KEY_DELETE, mods); break;
        case 5: r->ev = key_ev(FP_KEY_PGUP, mods); break;
        case 6: r->ev = key_ev(FP_KEY_PGDN, mods); break;
        case 11: case 12: case 13: case 14: case 15:
            r->ev = key_ev(FP_KEY_F1 + (first - 11), mods); break;
        case 17: case 18: case 19: case 20: case 21:
            r->ev = key_ev(FP_KEY_F1 + (first - 12), mods); break;
        case 23: case 24:
            r->ev = key_ev(FP_KEY_F1 + (first - 13), mods); break;
        default: return;
        }
        break;
    default:
        return;                             /* unknown sequence: consumed */
    }
    r->has_ev = 1;
}

static void parse_one(const uint8_t *p, size_t n, parse_result *r) {
    memset(r, 0, sizeof *r);
    if (n == 0) { r->need_more = 1; return; }
    uint8_t c = p[0];
    const char *s = (const char *)p;

    if (c == 0x1b) {
        if (n == 1) { r->need_more = 1; return; }
        if (p[1] == '[') {
            parse_csi(s + 2, n - 2, r);
            return;
        }
        if (p[1] == 'O') {                  /* SS3 */
            if (n < 3) { r->need_more = 1; return; }
            r->used = 3;
            switch (p[2]) {
            case 'A': r->ev = key_ev(FP_KEY_UP, 0); break;
            case 'B': r->ev = key_ev(FP_KEY_DOWN, 0); break;
            case 'C': r->ev = key_ev(FP_KEY_RIGHT, 0); break;
            case 'D': r->ev = key_ev(FP_KEY_LEFT, 0); break;
            case 'H': r->ev = key_ev(FP_KEY_HOME, 0); break;
            case 'F': r->ev = key_ev(FP_KEY_END, 0); break;
            case 'P': r->ev = key_ev(FP_KEY_F1, 0); break;
            case 'Q': r->ev = key_ev(FP_KEY_F1 + 1, 0); break;
            case 'R': r->ev = key_ev(FP_KEY_F1 + 2, 0); break;
            case 'S': r->ev = key_ev(FP_KEY_F1 + 3, 0); break;
            default: return;
            }
            r->has_ev = 1;
            return;
        }
        if (p[1] == 0x1b) {                 /* ESC ESC: report the first as Esc */
            r->used = 1;
            r->ev = key_ev(FP_KEY_ESC, 0);
            r->has_ev = 1;
            return;
        }
        /* Alt + following key */
        parse_result inner;
        parse_one(p + 1, n - 1, &inner);
        if (inner.need_more) { r->need_more = 1; return; }
        if (inner.has_ev) {
            r->ev = inner.ev;
            r->ev.mods |= FP_MOD_ALT;
            r->has_ev = 1;
        }
        r->used = 1 + inner.used;
        return;
    }

    r->used = 1;
    if (c == '\r' || c == '\n') { r->ev = key_ev(FP_KEY_ENTER, 0); }
    else if (c == '\t') { r->ev = key_ev(FP_KEY_TAB, 0); }
    else if (c == 0x7f || c == 0x08) { r->ev = key_ev(FP_KEY_BACKSPACE, 0); }
    else if (c == 0x00) { r->ev = fp_ev_key(FP_KEY_CHAR, ' ', FP_MOD_CTRL); }
    else if (c < 0x20) { r->ev = fp_ev_key(FP_KEY_CHAR, (uint32_t)(c + 0x40 - (c <= 0x1a ? 0x20 : 0)), FP_MOD_CTRL); }
    else if (c < 0x80) { r->ev = fp_ev_char(c); }
    else {
        size_t need = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
        if (need > 1 && n < need) { r->need_more = 1; r->used = 0; return; }
        uint32_t cp;
        r->used = fp_utf8_decode(s, n, &cp);
        r->ev = fp_ev_char(cp);
    }
    /* Ctrl+letter: 0x01..0x1a -> 'a'..'z' with CTRL. */
    if (c >= 0x01 && c <= 0x1a && c != '\t' && c != '\r' && c != '\n' && c != 0x08)
        r->ev = fp_ev_key(FP_KEY_CHAR, (uint32_t)('a' + c - 1), FP_MOD_CTRL);
    r->has_ev = 1;
}

static void push(fp_event *out, int max, int *count, const fp_event *ev) {
    if (*count < max) out[(*count)++] = *ev;
}

static void consume(fp_input *in, size_t n) {
    if (n >= in->len) { in->len = 0; return; }
    memmove(in->buf, in->buf + n, in->len - n);
    in->len -= n;
}

/* Parses buffered bytes into out[*count..max). Stops when out is full so that
 * no event is ever dropped: unparsed bytes stay in the buffer. */
static const char k_paste_end[] = "\x1b[201~";

static void drain(fp_input *in, fp_event *out, int max, int *count) {
    while (in->len > 0 && *count < max) {
        if (in->paste) {
            /* Inside a bracketed paste every byte is text, except the end marker. */
            size_t el = sizeof k_paste_end - 1;
            if (in->len >= el && memcmp(in->buf, k_paste_end, el) == 0) {
                consume(in, el);
                in->paste = 0;
                continue;
            }
            if (in->len < el && memcmp(in->buf, k_paste_end, in->len) == 0) break;   /* maybe partial */
            uint8_t c = in->buf[0];
            if (c == 0x1b) { consume(in, 1); continue; }        /* stray escape: drop */
            if (c == '\r') {
                consume(in, 1);
                if (in->len > 0 && in->buf[0] == '\n') consume(in, 1);
                fp_event e = fp_ev_paste('\n');
                push(out, max, count, &e);
                continue;
            }
            uint32_t cp = c;
            size_t used = 1;
            if (c >= 0x80) {
                size_t need = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
                if (need > 1 && in->len < need) break;
                used = fp_utf8_decode((const char *)in->buf, in->len, &cp);
            }
            if (c < 0x20 && c != '\t' && c != '\n') { consume(in, used); continue; }   /* other controls */
            fp_event e = fp_ev_paste(cp);
            push(out, max, count, &e);
            consume(in, used);
            continue;
        }
        parse_result r;
        parse_one(in->buf, in->len, &r);
        if (r.need_more) break;
        if (r.used == 0) r.used = 1;     /* safety: always make progress */
        if (r.paste_mode == 1) in->paste = 1;
        if (r.paste_mode == 2) in->paste = 0;
        if (r.has_ev) push(out, max, count, &r.ev);
        consume(in, r.used);
    }
}

int fp__input_feed(fp_input *in, const uint8_t *data, size_t n, fp_event *out, int max) {
    int count = 0;
    while (n > 0) {
        drain(in, out, max, &count);
        if (count >= max) break;
        size_t space = sizeof in->buf - in->len;
        if (space == 0) {                /* only undecodable garbage: reset */
            in->len = 0;
            space = sizeof in->buf;
        }
        size_t take = n < space ? n : space;
        memcpy(in->buf + in->len, data, take);
        in->len += take;
        data += take;
        n -= take;
    }
    drain(in, out, max, &count);
    return count;
}

int fp__input_flush(fp_input *in, fp_event *out, int max) {
    /* Called when no more bytes are coming: a pending ESC is the Escape key. */
    int count = 0;
    if (in->len == 1 && in->buf[0] == 0x1b) {
        in->len = 0;
        push(out, max, &count, &(fp_event){ .type = FP_EV_KEY, .key = FP_KEY_ESC, .button = FP_MOUSE_NONE });
        return count;
    }
    if (in->len >= 2 && in->buf[0] == 0x1b) {
        /* An incomplete sequence was abandoned: emit Esc, parse the rest. */
        consume(in, 1);
        push(out, max, &count, &(fp_event){ .type = FP_EV_KEY, .key = FP_KEY_ESC, .button = FP_MOUSE_NONE });
        drain(in, out, max, &count);
    }
    return count;
}
