# API reference

This is a lookup reference for the public header `include/felpa/felpa.h` and
the iOS header `include/felpa/felpa_ios.h`. For explanations and patterns, use
the subsystem guides linked from [the documentation index](00-README.md).

- All declarations are inside `extern "C"` and usable from C++.
- The library is C11 and has no public dependencies beyond the C standard
  headers `<stddef.h>`, `<stdint.h>`, and `<stdbool.h>`.
- Symbols starting with `fp__` are internal.
- Arithmetic and colors use plain values; there are no hidden allocations in
  query functions unless stated.

## Version and constants

```c
#define FP_VERSION_MAJOR 1
#define FP_VERSION_MINOR 1
#define FP_VERSION_PATCH 0
```

Width tables are generated from Unicode 15.1.0.

## Geometry

```c
typedef struct { int x, y, w, h; } fp_rect;
```

- `x`, `y`: top-left cell.
- `w`, `h`: size in cells.
- No negative-size normalization is performed by the type itself; layout
  clamps inner rectangles.

## Colors

```c
typedef struct { uint8_t r, g, b, set; } fp_color;

#define FP_RGB(R, G, B) ((fp_color){(uint8_t)(R), (uint8_t)(G), (uint8_t)(B), 1})
#define FP_NOCOLOR      ((fp_color){0, 0, 0, 0})
```

| Field | Meaning |
|---|---|
| `r`, `g`, `b` | 0..255 channels |
| `set` | 0 = unspecified/inherit, 1 = concrete color |

`FP_NOCOLOR` is not black. An unspecified foreground renders as the terminal
default (`39`); an unspecified background renders as the terminal default
(`49`).

```c
fp_color fp_color_lerp(fp_color a, fp_color b, double t);
fp_color fp_color_lerp_oklab(fp_color a, fp_color b, double t);
```

- `fp_color_lerp`: sRGB interpolation. Returns `b` if `a` is unset, `a` if
  `b` is unset. `t` is clamped to `[0, 1]`. Result has `set = 1` unless both
  inputs are unset.
- `fp_color_lerp_oklab`: perceptual interpolation via OKLab; otherwise the
  same unset rules.

## Styles and attributes

```c
enum {
    FP_BOLD      = 1 << 0,
    FP_DIM       = 1 << 1,
    FP_ITALIC    = 1 << 2,
    FP_UNDERLINE = 1 << 3,
    FP_REVERSE   = 1 << 4,
    FP_STRIKE    = 1 << 5
};

typedef struct { fp_color fg, bg; uint8_t attrs; } fp_style;
```

Attributes apply per drawn cell. They can be combined with `|`.

## Themes

```c
typedef struct {
    fp_color bg, surface, text, muted, accent, accent2,
             success, warning, danger, border;
} fp_theme;

fp_theme fp_theme_dark(void);
fp_theme fp_theme_light(void);
```

Both functions return a theme by value. See
[Rendering: Themes](09-rendering.md#themes) for palettes.

## Text and Unicode

```c
size_t fp_utf8_decode(const char *s, size_t n, uint32_t *cp);
int    fp_cp_width(uint32_t cp);
int    fp_text_width(const char *s);
size_t fp_utf8_encode(uint32_t cp, char *out);
```

| Function | Behavior |
|---|---|
| `fp_utf8_decode` | Decodes one code point from up to `n` bytes. Returns bytes consumed (at least 1). Invalid/truncated input yields U+FFFD and consumes 1 byte. |
| `fp_cp_width` | Terminal cell width: 0 (control/combining/format), 1, or 2. |
| `fp_text_width` | Sum of code-point widths until the NUL terminator. |
| `fp_utf8_encode` | Encodes a code point into `out` (needs 4 bytes). Returns 1..4. |

## Events

```c
typedef enum {
    FP_EV_NONE = 0,
    FP_EV_KEY,
    FP_EV_MOUSE,
    FP_EV_RESIZE,
    FP_EV_TICK,
    FP_EV_FOCUS
} fp_event_type;

typedef enum {
    FP_KEY_NONE = 0,
    FP_KEY_CHAR,
    FP_KEY_ENTER,
    FP_KEY_TAB,
    FP_KEY_BACKTAB,
    FP_KEY_ESC,
    FP_KEY_BACKSPACE,
    FP_KEY_DELETE,
    FP_KEY_INSERT,
    FP_KEY_UP,
    FP_KEY_DOWN,
    FP_KEY_LEFT,
    FP_KEY_RIGHT,
    FP_KEY_HOME,
    FP_KEY_END,
    FP_KEY_PGUP,
    FP_KEY_PGDN,
    FP_KEY_F1 = 100
} fp_key;

enum { FP_MOD_SHIFT = 1, FP_MOD_ALT = 2, FP_MOD_CTRL = 4, FP_MOD_PASTE = 8 };

enum {
    FP_MOUSE_LEFT = 0, FP_MOUSE_MIDDLE = 1, FP_MOUSE_RIGHT = 2,
    FP_MOUSE_WHEEL_UP = 64, FP_MOUSE_WHEEL_DOWN = 65,
    FP_MOUSE_NONE = -1
};

typedef struct {
    fp_event_type type;
    int key;
    uint32_t cp;
    int mods;
    int mx, my;
    int button;
    int pressed;
    int motion;
    int w, h;
} fp_event;
```

Field usage:

| Field | Valid for | Meaning |
|---|---|---|
| `type` | all | Event kind |
| `key` | key | `fp_key` |
| `cp` | key with `FP_KEY_CHAR` | Unicode code point |
| `mods` | key/mouse | `FP_MOD_*` |
| `mx`, `my` | mouse | Zero-based cell position |
| `button` | mouse | `FP_MOUSE_*` |
| `pressed` | mouse/focus | 1 press/gained, 0 release/lost |
| `motion` | mouse | 0 none, 1 hover, 2 drag |
| `w`, `h` | resize | New size |

`FP_EV_TICK` is reserved and not emitted. `FP_EV_RESIZE` and `FP_EV_FOCUS`
cause a redraw but have no public callback.

### Event constructors

```c
fp_event fp_ev_key(int key, uint32_t cp, int mods);
fp_event fp_ev_char(uint32_t cp);
fp_event fp_ev_mouse(int x, int y, int button, int pressed);
fp_event fp_ev_paste(uint32_t cp);
fp_event fp_ev_mouse_move(int x, int y, int button);
fp_event fp_ev_focus(bool gained);
```

`fp_ev_mouse_move` sets `motion = 1` when `button < 0`, otherwise `motion = 2`
and `pressed = 0`.

## Signals, effects, computed values, batching

```c
typedef struct fp_signal fp_signal;
typedef struct fp_effect fp_effect;

fp_signal *fp_signal_new(double initial);
void       fp_signal_free(fp_signal *s);
double     fp_signal_get(fp_signal *s);
void       fp_signal_set(fp_signal *s, double v);
void       fp_signal_notify(fp_signal *s);

typedef void (*fp_effect_fn)(void *ctx);
fp_effect *fp_effect_new(fp_effect_fn fn, void *ctx);
void       fp_effect_free(fp_effect *e);

fp_signal *fp_computed(double (*fn)(void *ctx), void *ctx);

void fp_batch_begin(void);
void fp_batch_end(void);
```

| Function | Semantics |
|---|---|
| `fp_signal_new` | Allocates a signal; tracked by the current scope if any |
| `fp_signal_get` | Returns value; subscribes the running effect if any |
| `fp_signal_set` | Stores if different; notifies subscribers |
| `fp_signal_notify` | Notifies subscribers even if the value is equal; marks redraw |
| `fp_signal_free` | Detaches subscribers and frees; does not run them |
| `fp_effect_new` | Allocates, runs immediately, tracks reads, tracked by scope |
| `fp_effect_free` | Disposes, removes from queue, detaches dependencies, frees |
| `fp_computed` | Returns a derived signal; frees its hidden effect when freed |
| `fp_batch_begin/end` | Defer effect runs until the outermost end; nestable |

Effects run synchronously outside batches and at the end of the outermost
batch. Maximum effect recursion depth is 200. See
[Reactive state](04-reactive.md).

## Scopes

```c
typedef struct fp_scope fp_scope;

fp_scope *fp_scope_new(void);
void      fp_scope_enter(fp_scope *s);
void      fp_scope_leave(void);
void      fp_scope_free(fp_scope *s);
```

Signals and effects created while a scope is entered are owned by it. Maximum
nesting depth is 32; deeper enters are ignored. Freeing a scope frees all
owned objects. Bind a scope to a widget with `fp_widget_bind_scope`.

## Animation

```c
typedef enum {
    FP_EASE_LINEAR,
    FP_EASE_IN_QUAD,
    FP_EASE_IN_OUT_CUBIC,
    FP_EASE_OUT_CUBIC,
    FP_EASE_OUT_BACK,
    FP_EASE_OUT_ELASTIC,
    FP_EASE_OUT_EXPO
} fp_ease;

double fp_ease_apply(fp_ease e, double t);

void fp_tween(double *target, double to, int ms, fp_ease e);
void fp_tween_from(double *target, double from, double to, int ms, fp_ease e,
                   void (*done)(void *ctx), void *ctx);
void fp_tween_color(fp_color *target, fp_color to, int ms, fp_ease e);
void fp_tween_signal(fp_signal *s, double to, int ms, fp_ease e);
void fp_tween_cancel(const void *target);
int  fp_tween_active(void);

void fp_spring(double *target, double to, double stiffness, double damping);
```

| Function | Semantics |
|---|---|
| `fp_ease_apply` | Clamps `t` to `[0,1]`; back/elastic may overshoot |
| `fp_tween` | Tweens from current target value to `to`; replaces same target+kind |
| `fp_tween_from` | Explicit start and completion callback |
| `fp_tween_color` | sRGB color tween; replaces same target+kind |
| `fp_tween_signal` | Sets the signal each frame; keyed by signal pointer |
| `fp_tween_cancel` | Cancels all kinds on a target address |
| `fp_tween_active` | Nonzero if any tween is running |
| `fp_spring` | Damped harmonic oscillator; snaps when settled |

Completion callbacks run after all tweens in a frame have advanced. Widget
destruction cancels tweens on the widget's own color, alpha, and progress
fields. See [Animation](05-animation.md).

### Timelines

```c
typedef struct fp_timeline fp_timeline;

fp_timeline *fp_timeline_new(void);
void fp_timeline_then(fp_timeline *tl, double *target, double from, double to,
                      int ms, fp_ease e);
void fp_timeline_with(fp_timeline *tl, double *target, double from, double to,
                      int ms, fp_ease e);
void fp_timeline_wait(fp_timeline *tl, int ms);
void fp_timeline_play(fp_timeline *tl);
double fp_timeline_duration(const fp_timeline *tl);
void fp_timeline_free(fp_timeline *tl);
```

`then` appends sequentially, `with` starts with the previous `then`, `wait`
inserts a gap. `play` schedules delayed tweens. `free` does not cancel or stop
the scheduled tweens; targets must outlive them.

## Canvas

```c
typedef struct fp_canvas fp_canvas;

void   fp_canvas_put(fp_canvas *c, int x, int y, uint32_t cp, fp_style st);
void   fp_canvas_fill(fp_canvas *c, fp_rect r, fp_color bg);
int    fp_canvas_text(fp_canvas *c, int x, int y, const char *s, fp_style st,
                      int maxw);
fp_rect fp_canvas_set_clip(fp_canvas *c, fp_rect r);
double fp_canvas_set_alpha(fp_canvas *c, double a);
void   fp_canvas_box(fp_canvas *c, fp_rect r, fp_border border, fp_color color,
                     const char *title);
void   fp_canvas_put_alpha(fp_canvas *c, int x, int y, uint32_t cp, fp_color fg,
                           double alpha);
void   fp_canvas_gradient(fp_canvas *c, fp_rect r, fp_color a, fp_color b, int vertical);
void   fp_canvas_box_gradient(fp_canvas *c, fp_rect r, fp_border border, fp_color a,
                              fp_color b, const char *title);
void   fp_canvas_shadow(fp_canvas *c, fp_rect r, int dx, int dy, double strength);
void   fp_canvas_dim(fp_canvas *c, fp_rect r, fp_color tint, double amount);
fp_color fp_canvas_get_bg(fp_canvas *c, int x, int y);
```

| Function | Semantics |
|---|---|
| `fp_canvas_put` | Draws one code point; handles clipping, wide chars, combining marks, alpha |
| `fp_canvas_fill` | Fills a clipped rectangle with spaces of the given background |
| `fp_canvas_text` | Draws one line; returns cells written; `maxw > 0` clips; skips zero-width marks; no newlines |
| `fp_canvas_set_clip` | Sets absolute clip rectangle; returns the previous one |
| `fp_canvas_set_alpha` | Sets `[0,1]` opacity; returns previous |
| `fp_canvas_box` | Draws a border and optional title; needs at least 2x2; title needs width > 6 |
| `fp_canvas_put_alpha` | One code point with its own opacity, multiplied into the canvas alpha |
| `fp_canvas_gradient` | Fades a background across a rectangle, vertically or horizontally |
| `fp_canvas_box_gradient` | Border whose color runs from `a` to `b` around its length |
| `fp_canvas_shadow` | Darkens the ring to the right and below `r`; softened on light backgrounds |
| `fp_canvas_dim` | Blends a tint over a rectangle's foregrounds and backgrounds |
| `fp_canvas_get_bg` | Background color behind a cell, or `FP_NOCOLOR` |

The canvas is only valid inside drawing callbacks.

## Braille plotting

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
void        fp_braille_series(fp_braille *b, const double *data, int n, double min,
                              double max, fp_color a, fp_color b2);
void        fp_braille_render(const fp_braille *b, fp_canvas *c, fp_rect r);
```

A cell holds 2x4 dots, so coordinates are `cell_x * 2` and `cell_y * 4`. Dots
outside the buffer are dropped. Each cell keeps one color; `alpha` blends a new
dot into it so overlapping series stay readable.

## Widget types and enums

```c
typedef struct fp_widget fp_widget;
typedef struct fp_app fp_app;
typedef struct fp_scope fp_scope;

typedef enum {
    FP_W_BOX, FP_W_LABEL, FP_W_BUTTON, FP_W_INPUT, FP_W_LIST,
    FP_W_PROGRESS, FP_W_SPINNER, FP_W_CHECKBOX, FP_W_CUSTOM,
    FP_W_SPARKLINE, FP_W_GAUGE, FP_W_CHART
} fp_kind;

typedef enum { FP_ROW, FP_COL } fp_dir;
typedef enum { FP_BORDER_NONE, FP_BORDER_SINGLE, FP_BORDER_ROUNDED,
               FP_BORDER_DOUBLE, FP_BORDER_HEAVY } fp_border;
typedef enum { FP_ALIGN_STRETCH, FP_ALIGN_START, FP_ALIGN_CENTER,
               FP_ALIGN_END } fp_align;
typedef enum { FP_TEXT_LEFT, FP_TEXT_CENTER, FP_TEXT_RIGHT } fp_text_align;
```

## `fp_widget` fields

The struct is public. The most useful fields:

| Field | Type | Meaning |
|---|---|---|
| `kind` | `fp_kind` | Widget type |
| `parent`, `first`, `last`, `next`, `prev` | `fp_widget *` | Tree links |
| `nchildren` | `int` | Child count |
| `app` | `fp_app *` | Owning app |
| `dir` | `fp_dir` | Child flow direction |
| `width`, `height` | `int` | Fixed size; 0 = auto |
| `grow` | `int` | Flex weight on the main axis |
| `shrink` | `int` | Flex-shrink weight |
| `pad_t`, `pad_r`, `pad_b`, `pad_l` | `int` | Padding |
| `gap` | `int` | Space between flow children |
| `align` | `fp_align` | Cross-axis alignment |
| `visible` | `int` | 0 hides the subtree |
| `border` | `fp_border` | Border style |
| `border_color` | `fp_color` | Border color |
| `fg`, `bg` | `fp_color` | Content colors |
| `attrs` | `uint8_t` | Text attributes |
| `title` | `const char *` | Border title; not copied |
| `alpha` | `double` | Subtree opacity 0..1 |
| `focusable`, `focused` | `int` | Focus flags |
| `on_key` | callback | Key interception |
| `on_action` | callback | Activation |
| `on_change` | callback | Value/selection change |
| `on_focus` | callback | Focus change |
| `on_draw` | callback | Custom drawing |
| `on_measure` | callback | Natural size |
| `on_mouse` | callback | Pointer events |
| `on_destroy` | callback | Cleanup |
| `user` | `void *` | User state |
| `hovered` | `bool` | Pointer is over the widget |
| `key`, `keyed` | `uint64_t`, `bool` | Keyed reconciliation identity |
| `scope` | `fp_scope *` | Freed with the widget |
| `min_w`, `min_h`, `max_w`, `max_h` | `int` | Size limits; 0 = unset/unlimited |
| `wrap` | `bool` | Label word wrap |
| `scrollable` | `bool` | Column scroll |
| `scroll_y`, `content_h` | `int` | Scroll state |
| `absolute`, `center`, `ax`, `ay` | `int`/`bool` | Absolute positioning |
| `bg_grad`, `border_grad` | `fp_color` | Skin gradient end colors |
| `shadow`, `pad_glow` | `int` | Drop shadow, focus/hover emphasis |
| `rect`, `inner` | `fp_rect` | Computed geometry |

Kind-specific state is in `as`:

```c
w->as.label.text;        w->as.label.align;
w->as.button.label;
w->as.input.text;        w->as.input.len;     w->as.input.cap;
w->as.input.cursor;      w->as.input.placeholder;
w->as.list.items;        w->as.list.count;    w->as.list.selected;
w->as.list.scroll;
w->as.progress.value;    w->as.progress.shown;   w->as.progress.label;
w->as.spinner.style;
w->as.checkbox.label;    w->as.checkbox.checked;
w->as.spark.data;        w->as.spark.n;          w->as.spark.color;
w->as.spark.lo;          w->as.spark.hi;         w->as.spark.reveal;
w->as.gauge.value;       w->as.gauge.shown;      w->as.gauge.caption;
w->as.chart.series;      w->as.chart.lengths;    w->as.chart.nseries;
w->as.chart.lo;          w->as.chart.hi;         w->as.chart.reveal;
```

## Widget callbacks

```c
bool (*on_key)(fp_widget *self, const fp_event *ev);
void (*on_action)(fp_widget *self);
void (*on_change)(fp_widget *self);
void (*on_focus)(fp_widget *self, bool focused);
void (*on_draw)(fp_widget *self, fp_canvas *c, fp_rect inner);
void (*on_measure)(fp_widget *self, int *w, int *h);
bool (*on_mouse)(fp_widget *self, const fp_event *ev);
void (*on_destroy)(fp_widget *self);
```

`on_key` and `on_mouse` return `true` to consume. `on_draw` runs after chrome
and before children. `on_measure` writes content size. `on_destroy` runs before
children are freed.

## Widget constructors

```c
fp_widget *fp_box_new(fp_widget *parent);
fp_widget *fp_label_new(fp_widget *parent, const char *text);
fp_widget *fp_button_new(fp_widget *parent, const char *label);
fp_widget *fp_input_new(fp_widget *parent, const char *placeholder);
fp_widget *fp_list_new(fp_widget *parent, const char **items, int count);
fp_widget *fp_progress_new(fp_widget *parent);
fp_widget *fp_spinner_new(fp_widget *parent, int style);
fp_widget *fp_checkbox_new(fp_widget *parent, const char *label);
fp_widget *fp_sparkline_new(fp_widget *parent);
fp_widget *fp_gauge_new(fp_widget *parent);
fp_widget *fp_chart_new(fp_widget *parent);
fp_widget *fp_custom_new(fp_widget *parent,
                         void (*on_draw)(fp_widget *, fp_canvas *, fp_rect),
                         void (*on_measure)(fp_widget *, int *, int *));
```

All append to `parent` if non-NULL and inherit `parent->app`.

## Label and input

```c
void        fp_label_set(fp_widget *w, const char *text);
const char *fp_input_get(fp_widget *w);
void        fp_input_set(fp_widget *w, const char *text);
```

- `fp_label_set` copies text and requests a redraw.
- `fp_input_get` returns the internal pointer; do not free.
- `fp_input_set` copies text and places the caret at the end.

## List, progress, spinner, checkbox

```c
void fp_list_set_items(fp_widget *w, const char **items, int count);
void fp_progress_set(fp_widget *w, double value);
void fp_progress_animate(fp_widget *w, double value, int ms);
```

- `fp_list_set_items` stores the pointer, does not copy strings, clamps
  selection, and requests a redraw.
- `fp_progress_set` clamps to `[0,1]`.
- `fp_progress_animate` tweens the value with `FP_EASE_OUT_CUBIC`.
- Spinner styles: `0` braille dots, `1` line, `2` bounce.
- Checkbox state is `w->as.checkbox.checked`.

## Data widgets and skin

```c
void fp_sparkline_set(fp_widget *w, const double *data, int n);
void fp_sparkline_set_range(fp_widget *w, double lo, double hi);
void fp_gauge_set(fp_widget *w, double value);
void fp_gauge_set_caption(fp_widget *w, const char *caption);
void fp_chart_set(fp_widget *w, const double *const *series, const int *lengths,
                  int nseries);
void fp_chart_set_range(fp_widget *w, double lo, double hi);

void fp_widget_set_bg_gradient(fp_widget *w, fp_color end);
void fp_widget_set_border_gradient(fp_widget *w, fp_color end);
void fp_widget_set_shadow(fp_widget *w, int on);
```

Data pointers are borrowed; keep them alive. `lo == hi == 0` means auto-scale
from the data. `fp_gauge_set` eases, the others snap. Skin fields live on the
widget struct as `bg_grad`, `border_grad`, `shadow` and `pad_glow`.


## Widget setters and helpers

```c
void fp_widget_set_limits(fp_widget *w, int min_w, int min_h, int max_w, int max_h);
void fp_widget_set_shrink(fp_widget *w, int shrink);
void fp_widget_set_wrap(fp_widget *w, bool wrap);
void fp_widget_set_scrollable(fp_widget *w, bool on);
void fp_widget_scroll_by(fp_widget *w, int dy);
void fp_widget_scroll_end(fp_widget *w);
void fp_widget_set_absolute(fp_widget *w, int x, int y);
void fp_widget_set_centered(fp_widget *w);
void fp_widget_set_key(fp_widget *w, uint64_t key);
void fp_widget_on_destroy(fp_widget *w, void (*fn)(fp_widget *self));
void fp_widget_bind_scope(fp_widget *w, fp_scope *s);

void fp_widget_set_size(fp_widget *w, int width, int height);
void fp_widget_set_grow(fp_widget *w, int grow);
void fp_widget_set_padding(fp_widget *w, int t, int r, int b, int l);
void fp_widget_set_gap(fp_widget *w, int gap);
void fp_widget_set_border(fp_widget *w, fp_border border, fp_color color);
void fp_widget_set_colors(fp_widget *w, fp_color fg, fp_color bg);
void fp_widget_set_visible(fp_widget *w, bool visible);
void fp_widget_invalidate(fp_widget *w);
void fp_app_request_frame(fp_app *app);
void fp_widget_set_align(fp_widget *w, fp_align align);
void fp_widget_focus(fp_widget *w);
void fp_widget_destroy(fp_widget *w);
```

Notes:

- `fp_widget_set_border` changes the color only when `color.set` is nonzero;
  `FP_NOCOLOR` keeps the existing color and still requests a redraw.
- `fp_widget_set_colors` stores `fg`/`bg` as given; `FP_NOCOLOR` clears them.
- `fp_widget_set_visible` affects layout, drawing, hit testing, and focus.
- `fp_widget_focus` only works for focusable, visible widgets.
- `fp_widget_destroy` frees the subtree, runs `on_destroy`, frees the bound
  scope, and clears app pointers into the subtree.
- All setters request a redraw except `fp_widget_set_key` and
  `fp_widget_on_destroy`.

## Tabs

```c
fp_widget *fp_tabs_new(fp_widget *parent, const char **labels, int count);
fp_widget *fp_tabs_page(fp_widget *tabs, int index);
void        fp_tabs_select(fp_widget *tabs, int index);
int         fp_tabs_selected(const fp_widget *tabs);
```

Labels are copied. Pages are lazily created boxes with `grow = 1`. Only the
selected page is visible. Selecting clamps and calls `on_change`.

## Table

```c
fp_widget *fp_table_new(fp_widget *parent, const char **headers, int ncols);
void        fp_table_add_row(fp_widget *t, const char **cells);
void        fp_table_clear(fp_widget *t);
int         fp_table_rows(const fp_widget *t);
int         fp_table_selected(const fp_widget *t);
void        fp_table_select(fp_widget *t, int row);
```

Headers and cells are copied. Column count is clamped to `[1, 32]`. Selection
changes call `on_change`; Enter or clicking the selected row calls
`on_action`. Clear removes rows but keeps headers.

## Text area

```c
fp_widget  *fp_textarea_new(fp_widget *parent, const char *placeholder);
const char *fp_textarea_get(const fp_widget *w);
void        fp_textarea_set(fp_widget *w, const char *text);
void        fp_textarea_set_submit(fp_widget *w, bool on);
```

Multiline text with soft wrapping. `get` returns internal storage. `set`
copies and places the cursor at the end. Submit mode makes Enter call
`on_action`; Shift+Enter inserts a newline.

## Keyed reconciliation

```c
typedef fp_widget *(*fp_keyed_make_fn)(fp_widget *parent, int index, void *ctx);

void fp_keyed_sync(fp_widget *parent, const uint64_t *keys, int n,
                   fp_keyed_make_fn make, void *ctx);
```

Reuses keyed children, destroys removed ones, creates missing ones, and
reorders them to match `keys`. Non-keyed children are untouched. Matching is
O(n²). See [Widgets: Keyed list reconciliation](07-widgets.md#keyed-list-reconciliation).

## Application

```c
fp_app    *fp_app_new(void);
fp_app    *fp_app_new_headless(int width, int height);
void       fp_app_free(fp_app *app);

fp_widget *fp_app_root(fp_app *app);
fp_widget *fp_app_overlay(fp_app *app);
fp_widget *fp_app_focused(fp_app *app);
fp_theme  *fp_app_theme(fp_app *app);
void       fp_app_set_theme(fp_app *app, fp_theme t);
void       fp_app_size(fp_app *app, int *w, int *h);
void       fp_app_quit(fp_app *app);

void       fp_app_set_modal(fp_app *app, fp_widget *w);
fp_widget *fp_app_modal(fp_app *app);
void       fp_app_dismiss_modal(fp_app *app);
void       fp_app_toast(fp_app *app, const char *text, int ms);
bool       fp_app_post(fp_app *app, void (*fn)(fp_app *app, void *ctx), void *ctx);

void       fp_app_set_color_depth(fp_app *app, int depth);
int        fp_app_color_depth(const fp_app *app);
double     fp_app_time(fp_app *app);
int        fp_app_frames(fp_app *app);

void       fp_app_on_key(fp_app *app,
                         bool (*fn)(fp_app *, const fp_event *, void *),
                         void *ctx);

int        fp_timer_every(fp_app *app, int ms, fp_timer_fn fn, void *ctx);
int        fp_timer_after(fp_app *app, int ms, fp_timer_fn fn, void *ctx);
void       fp_timer_cancel(fp_app *app, int id);

int        fp_app_run(fp_app *app);
void       fp_app_step(fp_app *app, int dt_ms, const fp_event *ev);
uint32_t   fp_app_cell(fp_app *app, int x, int y, fp_style *st);
char      *fp_app_dump_text(fp_app *app);
```

| Function | Semantics |
|---|---|
| `fp_app_new` | Creates a terminal app (80x24 fallback); does not initialize the terminal |
| `fp_app_new_headless` | Creates an offline app of the given size |
| `fp_app_free` | Restores the terminal if active; frees widget trees and buffers |
| `fp_app_root` | Full-screen column box |
| `fp_app_overlay` | Full-screen layer above the root; hit-tested first |
| `fp_app_focused` | Current focus or NULL |
| `fp_app_theme` | Mutable pointer to the app theme |
| `fp_app_set_theme` | Copies theme; retargets root colors over 400 ms |
| `fp_app_size` | Writes current cell dimensions |
| `fp_app_request_frame` | Requests a redraw on the next frame |
| `fp_app_quit` | Requests loop exit |
| `fp_app_set_modal` | Installs a modal, focuses it, traps focus |
| `fp_app_modal` | Current modal or NULL |
| `fp_app_dismiss_modal` | Clears, destroys modal, restores focus |
| `fp_app_toast` | Shows a fading bottom-right message |
| `fp_app_post` | Queues a UI-thread callback from any thread; false if full |
| `fp_app_set_color_depth` | 0/1/2; clamped; requests redraw |
| `fp_app_color_depth` | Current preferred depth |
| `fp_app_time` | Seconds since app start |
| `fp_app_frames` | Frames drawn |
| `fp_app_on_key` | Global key hook after focused chain and fallbacks |
| `fp_timer_every` | Repeating timer; id or 0 if full |
| `fp_timer_after` | One-shot timer; id or 0 if full |
| `fp_timer_cancel` | Cancels by id |
| `fp_app_run` | Interactive loop; 0 on success, -1 if headless/not a TTY |
| `fp_app_step` | Headless frame: drain, dispatch, advance, draw |
| `fp_app_cell` | Code point and style of a rendered cell |
| `fp_app_dump_text` | Malloc'd plain-text frame; caller frees |

`fp_timer_fn`:

```c
typedef void (*fp_timer_fn)(void *ctx);
```

## iOS host API

From `include/felpa/felpa_ios.h`:

```c
typedef void (*fp_ios_output_fn)(const char *bytes, size_t n, void *ctx);

void fp_ios_set_output(fp_ios_output_fn fn, void *ctx);
void fp_ios_set_size(int cols, int rows);
int  fp_ios_input(const uint8_t *bytes, size_t n);
void fp_ios_close(void);
```

| Function | Semantics |
|---|---|
| `fp_ios_set_output` | Where ANSI bytes go; must be set before `fp_app_run` |
| `fp_ios_set_size` | Host surface size in cells; thread-safe; wakes the loop |
| `fp_ios_input` | Queues raw VT input bytes; thread-safe |
| `fp_ios_close` | Ends input; `fp_app_run` returns after draining |

## Public enum values

### `fp_dir`

| Value | Layout |
|---|---|
| `FP_ROW` | Children left to right |
| `FP_COL` | Children top to bottom |

### `fp_border`

| Value | Thickness |
|---|---|
| `FP_BORDER_NONE` | 0 |
| `FP_BORDER_SINGLE` | 1 |
| `FP_BORDER_ROUNDED` | 1 |
| `FP_BORDER_DOUBLE` | 1 |
| `FP_BORDER_HEAVY` | 1 |

### `fp_align`

| Value | Cross-axis placement |
|---|---|
| `FP_ALIGN_STRETCH` | Fill (default) |
| `FP_ALIGN_START` | Start |
| `FP_ALIGN_CENTER` | Center |
| `FP_ALIGN_END` | End |

### `fp_text_align`

`FP_TEXT_LEFT`, `FP_TEXT_CENTER`, `FP_TEXT_RIGHT` for labels.

## Ownership quick reference

| Allocate with | Free with |
|---|---|
| `fp_signal_new` | `fp_signal_free` or `fp_scope_free` |
| `fp_effect_new` | `fp_effect_free` or `fp_scope_free` |
| `fp_computed` | `fp_signal_free` (frees the hidden effect) |
| `fp_scope_new` | `fp_scope_free` |
| `fp_timeline_new` | `fp_timeline_free` (does not cancel tweens) |
| widget constructor | `fp_widget_destroy` or parent/app destruction |
| `fp_app_new*` | `fp_app_free` |
| `fp_app_dump_text` | `free` |
| `fp_custom_new` `user` | You; use `on_destroy` |
| list item arrays | You; keep alive while the list is alive |
| posted `ctx` | You; free in the callback |
| timer `ctx` | You; cancel before it dies |

## Error behavior

- Allocation failure calls `abort` in internal growth paths.
- Null guards exist on many public functions (for example `fp_app_free(NULL)`
  is safe, and setters ignore wrong widget kinds where documented).
- `fp_app_run` returns `-1` for headless apps or terminal setup failure.
- Invalid UTF-8 decodes to U+FFFD; it does not abort.
- `fp_signal_get(NULL)` is not guarded; do not pass NULL.
- `fp_widget_set_*` functions generally assume a non-NULL widget.
- `fp_app_post` returns false instead of blocking when the queue is full.
- Unknown terminal sequences are consumed silently.
- Mouse/keyboard input that a terminal does not send simply never arrives.
