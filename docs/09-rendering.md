# Rendering

felpa renders into a double-buffered grid of cells, then writes only the cells
that changed. Widgets never write escape sequences directly; they draw on an
`fp_canvas`, which writes into the current frame buffer. The app owns the
buffers and the platform writes the final ANSI diff.

The renderer lives in `src/core/render.c`; the terminal backends live in
`src/platform/`.

## Cell model

Each cell stores:

| Field | Meaning |
|---|---|
| `cp` | Base Unicode code point; `0` means the right half of a wide character |
| `mark` | One combining code point attached to the base, or `0` |
| `width` | `1` normal, `2` wide base, `0` right half of a wide character |
| `attrs` | Bold, dim, italic, underline, reverse, strike |
| `fg`, `bg` | Colors; `set == 0` means unspecified |

The first buffer is `prev` (what the terminal currently shows). The second is
`cur` (the frame being built). After drawing, the diff renderer compares them
and writes the difference.

## Canvas

A canvas is a drawing surface handed to `on_draw` and used internally by
widgets:

```c
void fp_canvas_put(fp_canvas *c, int x, int y, uint32_t cp, fp_style st);
void fp_canvas_fill(fp_canvas *c, fp_rect r, fp_color bg);
int  fp_canvas_text(fp_canvas *c, int x, int y, const char *s, fp_style st, int maxw);
fp_rect fp_canvas_set_clip(fp_canvas *c, fp_rect r);
double fp_canvas_set_alpha(fp_canvas *c, double a);
void fp_canvas_box(fp_canvas *c, fp_rect r, fp_border border, fp_color color,
                   const char *title);
void fp_canvas_put_alpha(fp_canvas *c, int x, int y, uint32_t cp, fp_color fg, double alpha);
void fp_canvas_gradient(fp_canvas *c, fp_rect r, fp_color a, fp_color b, int vertical);
void fp_canvas_box_gradient(fp_canvas *c, fp_rect r, fp_border border, fp_color a,
                            fp_color b, const char *title);
void fp_canvas_shadow(fp_canvas *c, fp_rect r, int dx, int dy, double strength);
void fp_canvas_dim(fp_canvas *c, fp_rect r, fp_color tint, double amount);
fp_color fp_canvas_get_bg(fp_canvas *c, int x, int y);
```

### `fp_canvas_put`

Writes one code point at `(x, y)`.

- Clipped to the current clip rectangle.
- Wide characters occupy two cells; the right half is marked as width 0.
- If a wide character would exceed the right edge, a space is written instead.
- Overwriting half of an existing wide character blanks the other half.
- Zero-width code points are treated as combining marks: they attach to the
  base cell on the left (one mark per cell, overwriting the previous mark).
- Variation selectors U+FE0F and U+FE0E are ignored rather than attached.
- With canvas alpha below 1, foreground and background blend against the
  existing cell.

### `fp_canvas_fill`

Fills a rectangle with the background color by drawing spaces. The rectangle
is intersected with the current clip. The foreground is left unspecified.

### `fp_canvas_text`

Draws a UTF-8 string on one row.

- Returns the number of cells written.
- `maxw > 0` clips to that many cells; `maxw <= 0` means no width limit.
- Does not wrap and does not interpret `\n`.
- Skips zero-width code points. Combining marks in a string are not attached;
  use `fp_canvas_put` for those.
- Uses `fp_cp_width` for each code point, so wide characters advance by two.

### Clipping

```c
fp_rect old = fp_canvas_set_clip(c, (fp_rect){10, 2, 20, 5});
/* draws here are clipped to x 10..29, y 2..6 */
fp_canvas_set_clip(c, old);
```

Clip rectangles are absolute cell coordinates. Widget drawing intersects the
current clip with the widget's inner rectangle before drawing children, so
children never paint over a parent's border.

### Alpha

```c
double old = fp_canvas_set_alpha(c, 0.5);
/* subsequent draws are 50% opaque */
fp_canvas_set_alpha(c, old);
```

- `alpha` is clamped to `[0, 1]`.
- Widget drawing multiplies the incoming alpha by `widget->alpha` for the
  whole subtree.
- If alpha is at most `0.0001`, the widget and its children are skipped.
- Blending is done against the cell buffer, not the terminal's wallpaper. A
  background with `set == 0` blends against itself or the foreground color, so
  transparency is approximate.

### `fp_canvas_gradient`

Interpolates a background across a rectangle, row by row when `vertical` is
non-zero and column by column otherwise. The end points are `a` at the top or
left edge and `b` at the opposite edge. Everything is clipped.

```c
fp_canvas_gradient(c, in, theme.surface, FP_RGB(0x1a, 0x20, 0x38), 1);
```

### `fp_canvas_box_gradient`

Draws a border whose color runs from `a` to `b` along its corner-to-corner
length. Border styles, titles and clipping behave exactly like `fp_canvas_box`.

### `fp_canvas_shadow`

Darkens the one-cell ring around a rectangle to fake a drop shadow. `dx` and
`dy` are accepted for API symmetry but shadows are always drawn on the right
and bottom edges. `strength` is the darkening at the nearest cell; the diagonal
cells receive 45% of it. On light backgrounds the effect is scaled down so it
stays a shadow rather than a stripe.

### `fp_canvas_dim`

Blends a tint over every cell of a rectangle, foreground and background alike.
Use it for spotlighting or for muting the content behind a modal.

### `fp_canvas_put_alpha`

Writes one code point with its own opacity, independent of the canvas alpha.
Handy for sparkles, gradients along a single row, or fading a glyph into its
background.

### `fp_canvas_get_bg`

Returns the background color currently behind a cell, or `FP_NOCOLOR` when the
cell has none. Useful when a gradient needs to start from whatever is already
painted.

## Braille plotting

`fp_braille` is the sub-cell plotting surface behind the data widgets. A cell
is a 2x4 dot glyph, so a 40x10 widget is an 80x40 dot grid.

```c
typedef struct fp_braille fp_braille;

fp_braille *fp_braille_new(int cols, int rows);
void        fp_braille_free(fp_braille *b);
void        fp_braille_resize(fp_braille *b, int cols, int rows);
void        fp_braille_clear(fp_braille *b);
void        fp_braille_dot(fp_braille *b, double x, double y, fp_color c, double alpha);
void        fp_braille_line(fp_braille *b, double x0, double y0, double x1, double y1,
                            fp_color c, double alpha);
void        fp_braille_rect(fp_braille *b, fp_rect r, fp_color c);
void        fp_braille_series(fp_braille *b, const double *data, int n,
                              double min, double max, fp_color a, fp_color b2);
void        fp_braille_render(const fp_braille *b, fp_canvas *c, fp_rect r);
```

- Dot coordinates are fractional: one cell is two dots wide and four dots tall,
  so multiply cell coordinates by 2 and 4.
- `alpha` blends the dot color into the cell color, which lets several series
  share a cell without one erasing another.
- `fp_braille_series` scales `data` into `[min, max]`, fills the area beneath
  the curve with a wash, and draws the curve on top with a gradient from `a` to
  `b2`.
- `fp_braille_render` blits the buffer into the canvas at `r`; dots outside `r`
  are skipped.

A minimal chart:

```c
static fp_braille *bb;

static void on_draw(fp_widget *w, fp_canvas *c, fp_rect in) {
    if (!bb) bb = fp_braille_new(in.w, in.h);
    fp_braille_resize(bb, in.w, in.h);
    fp_braille_clear(bb);
    fp_braille_series(bb, samples, nsamples, 0.0, 1.0, theme.accent, theme.accent2);
    fp_braille_render(bb, c, in);
}
```

### Borders

```c
fp_canvas_box(c, rect, FP_BORDER_ROUNDED, FP_RGB(80, 90, 110), "Title");
```

- Does nothing if the border style is `FP_BORDER_NONE` or the rectangle is
  smaller than 2x2.
- Draws corner and edge glyphs.
- A title is drawn starting at `x + 2` in the top border, with a space on each
  side, only when the width is greater than 6. It is clipped to `width - 4`.
- Border colors are explicit; the caller supplies the color.

## Styles and colors

```c
typedef struct { fp_color fg, bg; uint8_t attrs; } fp_style;
```

Attributes:

| Flag | SGR |
|---|---|
| `FP_BOLD` | 1 |
| `FP_DIM` | 2 |
| `FP_ITALIC` | 3 |
| `FP_UNDERLINE` | 4 |
| `FP_REVERSE` | 7 |
| `FP_STRIKE` | 9 |

`fp_color`:

```c
typedef struct { uint8_t r, g, b, set; } fp_color;

#define FP_RGB(r, g, b) ((fp_color){(uint8_t)(r), (uint8_t)(g), (uint8_t)(b), 1})
#define FP_NOCOLOR      ((fp_color){0, 0, 0, 0})
```

- `set == 0` means "not specified". A cell with an unspecified foreground is
  rendered with the terminal default foreground (`39`); an unspecified
  background with the default background (`49`).
- `FP_NOCOLOR` is not transparent black; it means inherit/unspecified.
- `fp_color_lerp(a, b, t)` returns `b` if `a` is unset, `a` if `b` is unset,
  otherwise an sRGB interpolation with `set = 1`. `t` is clamped.
- `fp_color_lerp_oklab(a, b, t)` interpolates in OKLab for perceptual
  smoothness and returns an sRGB color with `set = 1`.

## Themes

```c
typedef struct {
    fp_color bg, surface, text, muted, accent, accent2,
             success, warning, danger, border;
} fp_theme;

fp_theme fp_theme_dark(void);
fp_theme fp_theme_light(void);
```

Themes are values. `fp_app_theme(app)` returns a pointer to the app's theme;
`fp_app_set_theme(app, t)` copies it and retargets the root widget tree's
colors over 400 ms.

### Dark palette

| Role | RGB |
|---|---|
| `bg` | `#0f1117` |
| `surface` | `#181b26` |
| `text` | `#e6e9f2` |
| `muted` | `#7c8498` |
| `accent` | `#7aa2f7` |
| `accent2` | `#bb9af7` |
| `success` | `#9ece6a` |
| `warning` | `#e0af68` |
| `danger` | `#f7768e` |
| `border` | `#2e3448` |

### Light palette

| Role | RGB |
|---|---|
| `bg` | `#f6f7fb` |
| `surface` | `#ffffff` |
| `text` | `#1d2333` |
| `muted` | `#6b7285` |
| `accent` | `#2e5fd8` |
| `accent2` | `#7a3ec9` |
| `success` | `#2e8b3a` |
| `warning` | `#b57300` |
| `danger` | `#c72e46` |
| `border` | `#c9cfdd` |

Built-in widgets read the theme for accents and chrome, and animate their own
focus colors. Overlay widgets are not part of the theme retarget; create them
after switching themes or update them yourself.

## Color depth

The renderer supports three depths:

| Depth | Value | Output |
|---|---|---|
| 16 colors | `0` | Standard ANSI 30-37 / 90-97 and 40-47 / 100-107 |
| 256 colors | `1` | `38;5;n` / `48;5;n` |
| Truecolor | `2` | `38;2;r;g;b` / `48;2;r;g;b` |

API:

```c
void fp_app_set_color_depth(fp_app *app, int depth);   // clamped 0..2
int  fp_app_color_depth(const fp_app *app);
```

Default detection in `fp_app_new`:

- `COLORTERM` containing `truecolor` or `24bit` -> `2`.
- `TERM` equal to `linux`, `vt100`, `xterm`, `ansi`, or containing `16color`
  -> `0`.
- Otherwise -> `1`.

The platform also reports whether truecolor is available
(`fp__plat_truecolor`). The effective depth is the smaller of the app depth and
the platform maximum, so a truecolor app on a 256-color terminal emits
256-color sequences.

Quantization:

- 256-color uses the 6x6x6 color cube (`16 + 36r + 6g + b`). It does not use
  the grayscale ramp.
- 16-color picks the nearest of the standard xterm 16 colors by squared RGB
  distance.

Set depth explicitly for reproducible output in tests:

```c
fp_app_set_color_depth(app, 1);
```

The color depth is stored in a global (`fp__color_depth`) because the diff
renderer is a free function; it is not safe to run apps with different depths
concurrently.

## Unicode

Width tables are generated from Unicode 15.1:

- Zero width: general categories `Mn`, `Me`, `Cf`, except U+00AD soft hyphen.
- Wide: East Asian Width `W` or `F`.
- Control characters are zero width in `fp_cp_width`.
- `fp_cp_width` returns 0, 1, or 2.
- `fp_text_width` sums code-point widths.
- `fp_utf8_decode` returns the bytes consumed; invalid or truncated sequences
  produce U+FFFD and consume one byte.
- `fp_utf8_encode` writes up to 4 bytes.

Limitations:

- One combining mark per cell. A second mark replaces the first.
- No grapheme clustering. ZWJ sequences, emoji modifiers, flags, and Indic
  clusters are approximated by code-point widths.
- No bidirectional algorithm, shaping, or font fallback.
- Variation selectors are ignored when attaching marks.
- Emoji are typically width 2; whether the terminal font renders them as one
  or two cells may differ.

`tools/gen_width.py` regenerates `src/core/width_table.c` from Python's
Unicode database. The generated file must not be edited by hand.

## Diff rendering

The app calls the diff renderer with `prev` and `cur`:

```
fp__render_diff(prev, cur, truecolor, force_full, &out, &cap)
```

Algorithm:

1. If `force_full` is set or the buffer size changed, compare against nothing.
2. For each cell, skip width-0 halves.
3. Skip a cell if its code point, mark, width, attributes, foreground, and
   background are all equal to the previous frame.
4. On the first dirty cell, emit `CSI 0m`.
5. Move the cursor with `CSI row;colH` only when the next cell is not at the
   expected position.
6. Emit a new SGR sequence only when the style differs from the previous
   emitted cell.
7. Write the UTF-8 code point, then the combining mark if present.
8. Reset attributes at the end.
9. Return the byte length and a reused heap buffer.

The app wraps the diff in synchronized-output sequences:

```
CSI ?2026h   begin synchronized update
<diff bytes>
CSI ?2026l   end synchronized update
```

This prevents tearing in terminals that support it. The first frame and every
resize force a full redraw.

Because only changed cells are emitted, a static screen produces zero bytes
and the loop can sleep.

## Terminal lifecycle

On `fp_app_run` entry (POSIX/Windows):

1. Check that stdin and stdout are terminals.
2. Save termios/console modes.
3. Enter raw mode: no echo, no line buffering, no signal generation, no
   output post-processing, 8-bit characters.
4. Install resize and fatal-signal handlers.
5. Enter the alternate screen, hide the cursor, clear the screen.
6. Enable mouse reporting, bracketed paste, focus reports, and kitty keyboard
   flags.
7. Run frames.

On exit:

1. Disable the enabled features.
2. Leave the alternate screen, show the cursor, reset attributes.
3. Restore termios/console modes.
4. Restore signal handlers.

If SIGTERM, SIGHUP, or SIGQUIT arrives while the terminal is active, the
backend restores the terminal and re-raises the signal with its default action.

## Headless rendering

A headless app draws into its buffers but never writes to a terminal:

```c
fp_app *app = fp_app_new_headless(40, 10);
fp_app_step(app, 16, NULL);

fp_style style;
uint32_t ch = fp_app_cell(app, 3, 2, &style);
printf("cell: U+%04X attrs=%u fg=%u,%u,%u set=%u\n",
       ch, style.attrs, style.fg.r, style.fg.g, style.fg.b, style.fg.set);

char *text = fp_app_dump_text(app);
puts(text);
free(text);
fp_app_free(app);
```

`fp_app_cell` details:

- Returns 0 for out-of-bounds coordinates.
- Returns the code point of the last rendered frame.
- Right halves of wide characters have `cp == 0`; the left cell has the base.
- Optional `fp_style *` receives the cell style.

`fp_app_dump_text` details:

- Allocates a string with one `\n` per row.
- Skips width-0 cells.
- Writes a space for `cp == 0`.
- Appends the combining mark if present.
- Trims trailing spaces on each row.
- The caller frees the string.

## Performance notes

- Drawing is O(cells) for layout/draw and O(cells) for diffing.
- Only changed cells produce output.
- The event loop runs at roughly 60 fps only while a tween, spinner, or redraw
  is active; otherwise it blocks up to 250 ms.
- Layout is recomputed every frame, so very deep or very wide trees cost more.
- Wrapped labels allocate and wrap their text on each draw. For large logs,
  draw text manually with `fp_canvas_text` in a custom widget.
- `fp_canvas_text` is linear in the string length.
- Wide characters and combining marks add a little per-cell work.
- The diff buffer grows as needed and is reused across frames.
- `bench/bench.c` (via `make bench`) measures layout, scrolling, and diff
  rendering headlessly.

## Custom drawing example

```c
typedef struct {
    double value;
    fp_color color;
} gauge;

static void gauge_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    gauge *g = (gauge *)w->user;
    fp_theme *t = fp_app_theme(w->app);
    if (r.w <= 0 || r.h <= 0) return;

    int filled = (int)(g->value * r.w + 0.5);
    for (int x = 0; x < r.w; x++) {
        fp_color col = x < filled ? g->color : t->border;
        fp_canvas_put(c, r.x + x, r.y, 0x2588, (fp_style){col, {0}, 0});
    }

    char pct[16];
    snprintf(pct, sizeof pct, "%3.0f%%", g->value * 100);
    fp_canvas_text(c, r.x + r.w - 4, r.y, pct,
                   (fp_style){t->text, {0}, FP_BOLD}, 4);
}

static void gauge_measure(fp_widget *w, int *cw, int *ch) {
    (void)w;
    *cw = 24;
    *ch = 1;
}

fp_widget *w = fp_custom_new(parent, gauge_draw, gauge_measure);
w->user = &my_gauge;      // keep the struct alive
```

## Rendering limits

- No image protocols (sixel, kitty graphics, iTerm2 images).
- No hyperlinks (OSC 8) API.
- No palette customization; the 16-color fallback uses xterm defaults.
- No per-cell transparency beyond buffer blending.
- No font fallback; missing glyphs are the terminal's responsibility.
- No bidirectional text or shaping.
- One combining mark per cell.
- No grapheme cluster segmentation.
- Output assumes a VT100-compatible terminal with cursor addressing and SGR.
