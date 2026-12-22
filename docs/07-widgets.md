# Widgets

A widget is a node in the retained tree. It has layout properties, appearance
properties, interaction callbacks, computed rectangles, and kind-specific
state. Most fields are public and may be read or written directly; setters are
convenience functions that also request a redraw.

All widgets are created with a parent and appended to it. Passing `NULL` as
the parent creates an orphan (only useful for the app's internal root).

## Common widget anatomy

```c
struct fp_widget {
    fp_kind kind;
    fp_widget *parent, *first, *last, *next, *prev;
    int nchildren;
    fp_app *app;

    /* layout */
    fp_dir dir;
    int width, height;          /* fixed size; 0 = automatic */
    int grow;                   /* flex weight on the main axis */
    int pad_t, pad_r, pad_b, pad_l;
    int gap;
    fp_align align;
    int visible;

    /* appearance */
    fp_border border;
    fp_color border_color;
    fp_color fg, bg;            /* set == 0 means inherit/transparent */
    uint8_t attrs;
    const char *title;
    double alpha;

    /* interaction */
    int focusable, focused;
    bool (*on_key)(fp_widget *self, const fp_event *ev);
    void (*on_action)(fp_widget *self);
    void (*on_change)(fp_widget *self);
    void (*on_focus)(fp_widget *self, bool focused);
    void (*on_draw)(fp_widget *self, fp_canvas *c, fp_rect inner);
    void (*on_measure)(fp_widget *self, int *w, int *h);
    void *user;
    bool hovered;
    bool (*on_mouse)(fp_widget *self, const fp_event *ev);
    void (*on_destroy)(fp_widget *self);
    uint64_t key;
    bool keyed;
    fp_scope *scope;

    /* layout extensions and computed geometry */
    ...
};
```

### Callbacks

| Callback | Called when | Return value |
|---|---|---|
| `on_key` | A key event reaches this widget | `true` if handled |
| `on_action` | Button press, checkbox toggle, input submit, list/table Enter or double click, textarea submit | none |
| `on_change` | Input text changes, list/table selection changes, checkbox toggles, textarea edits | none |
| `on_focus` | Focus enters or leaves the widget | none |
| `on_draw` | Custom drawing, after chrome and before children | none |
| `on_measure` | Natural size is requested | write `*w`, `*h` |
| `on_mouse` | Any pointer event over the widget or its subtree | `true` if consumed |
| `on_destroy` | Before the widget is freed | none |

`on_key` is called before the widget's built-in key handling. Return `true`
to intercept a key (for example, to implement Ctrl+Enter in an input).

`on_mouse` is called for every pointer event, deepest widget first up the
chain, before built-in click handling. Return `true` to consume. Motion
events stop after the `on_mouse` pass. Wheel events are otherwise handled by
the nearest scrollable ancestor. Left presses focus a focusable target and
then run the widget's click behavior.

### Direct fields vs setters

Direct writes are supported and common in examples:

```c
label->grow = 1;
row->gap = 2;
list->border = FP_BORDER_NONE;
input->width = 30;
```

They do not set the redraw flag. Before the first frame this does not matter.
After the app is running, use a setter or trigger a redraw:

```c
fp_widget_set_grow(w, 1);
fp_widget_set_gap(w, 2);
fp_widget_set_border(w, FP_BORDER_NONE, FP_NOCOLOR);
```

`fp_widget_set_border(w, style, FP_NOCOLOR)` is the idiomatic no-op-redraw
trick when you only need the frame refreshed.

### Geometry after layout

| Field | Meaning |
|---|---|
| `rect` | Outer rectangle in screen cells |
| `inner` | Content rectangle inside border and padding |
| `content_h` | For scrollable columns, total natural content height |
| `scroll_y` | Current vertical scroll offset |
| `hovered` | Pointer is currently over this widget |
| `focused` | This widget currently has focus |

These are computed; do not write them unless you know what you are doing.

## Box

```c
fp_widget *fp_box_new(fp_widget *parent);
```

A container. Defaults: column direction, stretch cross-axis, no border, no
padding, no gap. Natural size is the extent of its children. Use boxes for
layout, grouping, scrolling, and compound widgets.

```c
fp_widget *row = fp_box_new(root);
row->dir = FP_ROW;
row->height = 3;
row->gap = 1;
```

See [Layout](06-layout.md) for the full flex rules.

## Label

```c
fp_widget *fp_label_new(fp_widget *parent, const char *text);
void        fp_label_set(fp_widget *w, const char *text);
```

The text is copied. `fp_label_set` replaces it, copies the new string, and
requests a redraw. This is the normal way for effects to update read-only
text.

Kind state:

```c
w->as.label.text;               // char *
w->as.label.align;              // FP_TEXT_LEFT / CENTER / RIGHT
```

Appearance:

```c
label->attrs = FP_BOLD | FP_UNDERLINE;
fp_widget_set_colors(label, FP_RGB(200, 220, 255), FP_NOCOLOR);
fp_widget_set_wrap(label, true);
```

- Without `wrap`, explicit `\n` starts a new line and long lines are clipped.
- With `wrap`, text wraps at spaces (hard break for long words) to the inner
  width; natural height grows accordingly.
- Alignment is per visual line.
- Zero-width combining marks in the string are skipped by `fp_canvas_text`;
  draw such marks with `fp_canvas_put` in a custom widget if you need them.

## Button

```c
fp_widget *fp_button_new(fp_widget *parent, const char *label);
```

Defaults:

- Focusable.
- Rounded border with the theme border color.
- Surface background.
- One cell of horizontal padding.
- Label centered.
- Height natural is 3 (1 content + 2 border); width is label + 4.

Interaction:

- Enter or Space runs `on_action`.
- Left click runs `on_action`.
- Focus and hover make the label bold and bright.
- Focus changes animate the border and background over 220 ms.

```c
fp_button_new(row, " Save ")->on_action = on_save;
```

Buttons are not toggles. Use a checkbox for toggles, or change the label
yourself from `on_action`.

## Input

```c
fp_widget *fp_input_new(fp_widget *parent, const char *placeholder);
const char *fp_input_get(fp_widget *w);
void        fp_input_set(fp_widget *w, const char *text);
```

A single-line text field.

Defaults: focusable, rounded border, surface background, one cell of
horizontal padding, natural width `max(20, placeholder width)`, height 3
outer.

Behavior:

- Shows the placeholder in italic muted text when empty and unfocused.
- When focused, draws a block cursor by reversing the cell under the caret.
- Scrolls horizontally so the caret stays visible.
- Printable characters are inserted unless Ctrl or Alt is held.
- `FP_MOD_PASTE` characters are inserted (bracketed paste works).
- Backspace and Delete edit by UTF-8 code point.
- Left/Right move by code point; Home/End jump to the ends.
- Ctrl+A / Ctrl+E move to start/end; Ctrl+U deletes to the start.
- Enter calls `on_action`.
- Every text change calls `on_change`.
- `fp_input_set` copies the text and places the cursor at the end.
- `fp_input_get` returns the internal pointer; do not free it. It is valid
  until the next edit or until the widget is destroyed.

Kind state:

```c
w->as.input.text;
w->as.input.len;
w->as.input.cap;
w->as.input.cursor;       // byte offset, always on a code-point boundary
w->as.input.placeholder;
```

Example:

```c
static fp_widget *name_field;
static fp_widget *greeting;

static void on_name_change(fp_widget *w) {
    (void)w;
    char buf[128];
    snprintf(buf, sizeof buf, "Hello, %s", fp_input_get(name_field));
    fp_label_set(greeting, buf);
}

static void on_submit(fp_widget *w) {
    (void)w;
    /* read fp_input_get(w), then clear it */
    fp_input_set(w, "");
}

name_field = fp_input_new(root, "Your name");
name_field->on_change = on_name_change;
name_field->on_action = on_submit;
```

## List

```c
fp_widget *fp_list_new(fp_widget *parent, const char **items, int count);
void        fp_list_set_items(fp_widget *w, const char **items, int count);
```

A selectable list with an internal scroll offset.

Important: **list items are not copied.** The list stores the `const char **`
pointer and the count. Keep the array and the strings alive for as long as the
list can draw. A common approach is a `const char *items[64]` plus heap
strings owned by the application, or a static table.

Defaults: focusable, rounded border, surface background, natural width widest
item + 4 outer, natural height count + 2 outer.

Behavior:

- The selected row is highlighted; when focused, the highlight blends the
  accent color.
- Up/Down move one row; Page Up/Down move one page; Home/End jump; `j`/`k`
  move without modifiers; Enter calls `on_action`.
- Moving the selection calls `on_change` when the index actually changes.
- Left click selects a row. Clicking a different row calls `on_change`;
  clicking the already-selected row calls `on_action` (double-click-like
  activation).
- The wheel scrolls one row at a time and keeps the selection within the
  visible window.
- Internal `as.list.scroll` keeps the selection visible.
- `fp_list_set_items` clamps the selection if the new count is smaller.
- The list does not own the items and does not copy them.

Kind state:

```c
w->as.list.items;      // const char **
w->as.list.count;
w->as.list.selected;
w->as.list.scroll;
```

Example:

```c
static const char *choices[] = {"Red", "Green", "Blue"};
static fp_widget *choice_list;

static void on_choice(fp_widget *w) {
    printf("selected: %s\n", choice_list->as.list.items[choice_list->as.list.selected]);
}

choice_list = fp_list_new(root, choices, 3);
choice_list->grow = 1;
choice_list->on_action = on_choice;
choice_list->on_change = on_choice;   // react to arrow navigation too
```

`fp_list_set_items(w, items, count)` is cheap; call it when your backing array
changes. It clamps the selection and requests a redraw.

## Progress bar

```c
fp_widget *fp_progress_new(fp_widget *parent);
void        fp_progress_set(fp_widget *w, double value);          // instant, 0..1
void        fp_progress_animate(fp_widget *w, double value, int ms);
```

The constructor sets `height = 1`. Natural width is 24.

Drawing:

- A gradient bar from `theme.accent` to `theme.accent2`.
- Sub-cell precision using eighth-block glyphs (`▏▎▍▌▋▊▉█`).
- The empty portion is a dotted rail mixed from the border and muted colors.
- The right five cells show a right-aligned percentage such as `  42%`.
- While the bar has focus or the pointer, a highlight sweeps along the filled
  part. That is the only case where a progress bar asks for continuous frames,
  so idle dashboards still block on input.
- The bar eases towards its value, so programmatic jumps glide instead of
  snapping.
- If the inner width is 6 or less, nothing is drawn.

`fp_progress_set` clamps to `[0, 1]` and requests a redraw. `fp_progress_animate`
uses `fp_tween` with `FP_EASE_OUT_CUBIC`.

Kind state:

```c
w->as.progress.value;     // target, 0..1
w->as.progress.shown;     // eased value actually drawn
w->as.progress.label;     // currently unused
```

## Sparkline

```c
fp_widget *fp_sparkline_new(fp_widget *parent);
void       fp_sparkline_set(fp_widget *w, const double *data, int n);
void       fp_sparkline_set_range(fp_widget *w, double lo, double hi);
```

A braille area chart of a numeric series, drawn with `fp_braille_series`, so a
three-row sparkline still resolves twelve vertical steps.

- Natural size is 12x3; the widget shrinks in flex rows by default.
- `data` is borrowed, not copied: keep the array alive, which is usually a
  rolling ring buffer in your own state.
- `lo`/`hi` default to `0`/`0`, which means "scale to the data" with 12%
  headroom. Set them explicitly for series that should be comparable over time.
- The newest sample gets a head marker in `theme.text`.
- The first `fp_sparkline_set` starts a short draw-in animation; later updates
  redraw immediately, so streaming data stays stable.

## Gauge

```c
fp_widget *fp_gauge_new(fp_widget *parent);
void       fp_gauge_set(fp_widget *w, double value);      // 0..1, eased
void       fp_gauge_set_caption(fp_widget *w, const char *caption);
```

A braille semicircle with a needle, a percentage, and an optional caption.

- Natural size is 15x5; set `height` for a bigger arc. The arc radius follows
  the smaller of width and twice the available height, so it stays circular in
  terminal cells.
- The filled part runs from `theme.accent2` to `theme.accent`; the remainder is
  a muted rail.
- The value eases towards its target over a few frames, so setting a new value
  animates the needle.
- With less than four rows or eleven columns the gauge degrades to a single
  capped rail with the percentage, so it never looks broken in a tight layout.

## Chart

```c
#define FP_CHART_MAX 4
fp_widget *fp_chart_new(fp_widget *parent);
void       fp_chart_set(fp_widget *w, const double *const *series,
                        const int *lengths, int nseries);
void       fp_chart_set_range(fp_widget *w, double lo, double hi);
```

Up to four braille line series on a shared grid.

- Natural size is 32x8; the widget grows in columns by default.
- When the widget is at least 20 cells wide, five cells are reserved for Y
  axis labels.
- The grid is drawn at quarter heights in a border/muted mix.
- Series colors cycle through accent, accent2, warning and success.
- Each series is borrowed (`series[s][0 .. lengths[s]-1]`); lengths may differ.
- Without an explicit range the chart auto-scales across all series.

## Skin: gradients, shadows and glow

Any widget can carry the same visual treatment:

```c
void fp_widget_set_bg_gradient(fp_widget *w, fp_color end);
void fp_widget_set_border_gradient(fp_widget *w, fp_color end);
void fp_widget_set_shadow(fp_widget *w, int on);
```

- `bg_grad` fades the widget's background into `end`. It starts from `w->bg`
  when that is set, otherwise from whatever is already painted underneath, so
  cards can sit on a gradient page.
- `border_grad` runs the border color from `border_color` (or the theme border)
  to `end` along the border.
- `shadow` paints a soft drop shadow on the right and bottom edges before the
  background.
- `pad_glow` (0..1) makes a bordered widget lift its border towards
  `theme.accent` and tint the inside edge while focused or hovered.
- The skin is applied before the kind-specific drawing and before children, so
  it composes with every widget kind.

## Spinner

```c
fp_widget *fp_spinner_new(fp_widget *parent, int style);
```

The spinner draws one cell and requests continuous frames while visible.

| Style | Frames | Rate |
|---|---|---|
| `0` | 10 braille patterns | 12 fps |
| `1` | `| / - \` | 10 fps |
| `2` | bouncing braille | 8 fps |

Natural size is 1x1. Set `width = 1` when placing it in a flexible row so it
does not stretch.

## Checkbox

```c
fp_widget *fp_checkbox_new(fp_widget *parent, const char *label);
```

Defaults: focusable, no border, natural size `3 + label width` by 1.

Behavior:

- Draws `☑` (success color) when checked, `☐` (muted) when unchecked.
- Label is accent colored and bold when focused.
- Space or Enter toggles.
- Left click toggles.
- Toggling calls `on_change` and then `on_action`.

Widgets that keep their own state and draw themselves in `on_draw` request
frames with `fp_widget_invalidate(w)` (or `fp_app_request_frame(app)`), which
is safe to call from inside `on_draw`: the request survives into the next
frame.
- `w->as.checkbox.checked` holds the state; `w->as.checkbox.label` is copied.

```c
static void on_theme_toggle(fp_widget *w) {
    bool light = w->as.checkbox.checked;
    fp_app_set_theme(w->app, light ? fp_theme_light() : fp_theme_dark());
}
```

## Custom widgets

```c
typedef void (*on_draw_fn)(fp_widget *self, fp_canvas *c, fp_rect inner);

fp_widget *fp_custom_new(fp_widget *parent,
                         void (*on_draw)(fp_widget *, fp_canvas *, fp_rect),
                         void (*on_measure)(fp_widget *, int *, int *));
```

A custom widget gives you full drawing control. It has no kind-specific
behavior, but you can set any callback fields (`on_key`, `on_mouse`,
`on_action`, `on_change`, `on_destroy`), make it focusable, and store state
in `user`.

Drawing order:

1. Background fill (if `bg.set`).
2. Border (if any).
3. Kind-specific content (none for custom).
4. `on_draw(w, c, inner)`.
5. Children, clipped to `inner`.

Measure:

- Called when natural size is computed.
- Write content size, not including border or padding.
- If the custom widget has children, the children's extent overrides the
  measured size (see [Layout](06-layout.md#natural-size)).

Example: a horizontal meter

```c
typedef struct { double value; fp_color color; } meter_state;

static void meter_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    meter_state *m = (meter_state *)w->user;
    int filled = (int)(m->value * r.w + 0.5);
    for (int i = 0; i < r.w; i++) {
        fp_color col = i < filled ? m->color : w->app->theme.border;
        fp_canvas_put(c, r.x + i, r.y, 0x2588, (fp_style){col, {0}, 0});
    }
}

static void meter_measure(fp_widget *w, int *cw, int *ch) {
    (void)w;
    *cw = 20;
    *ch = 1;
}

fp_widget *meter = fp_custom_new(root, meter_draw, meter_measure);
meter->user = &my_meter;
```

Free state in `on_destroy` if you allocate it:

```c
static void meter_destroy(fp_widget *w) {
    free(w->user);
    w->user = NULL;
}

fp_widget_on_destroy(meter, meter_destroy);
```

## Tabs

```c
fp_widget *fp_tabs_new(fp_widget *parent, const char **labels, int count);
fp_widget *fp_tabs_page(fp_widget *tabs, int index);
void        fp_tabs_select(fp_widget *tabs, int index);
int         fp_tabs_selected(const fp_widget *tabs);
```

Tabs are a column box whose first child is a one-row tab bar. Pages are child
boxes created lazily and shown one at a time.

Behavior:

- Labels are copied.
- The tab bar is clickable.
- Left/Right change the selection when the tabs widget has focus.
- Selecting clamps the index and calls `on_change` if you set it.
- `fp_tabs_page` creates a page box with `grow = 1` and visibility matching the
  current selection; subsequent pages are created on demand.
- Only the selected page is visible. Hidden pages are not laid out.
- Page 0 exists after `fp_tabs_page(tabs, 0)`.
- The tab bar consumes one row; pages fill the rest.

Example:

```c
static const char *tabs_labels[] = {"Files", "Search", "Settings"};
fp_widget *tabs = fp_tabs_new(root, tabs_labels, 3);
tabs->grow = 1;

fp_widget *files = fp_tabs_page(tabs, 0);
fp_widget *search = fp_tabs_page(tabs, 1);
fp_widget *settings = fp_tabs_page(tabs, 2);

fp_widget *list = fp_list_new(files, file_items, file_count);
list->grow = 1;

tabs->on_change = on_tab_changed;
```

`on_change` is called by `fp_tabs_select` after the selection changes,
including keyboard and mouse selection.

## Table

```c
fp_widget *fp_table_new(fp_widget *parent, const char **headers, int ncols);
void        fp_table_add_row(fp_widget *t, const char **cells);
void        fp_table_clear(fp_widget *t);
int         fp_table_rows(const fp_widget *t);
int         fp_table_selected(const fp_widget *t);
void        fp_table_select(fp_widget *t, int row);
```

A selectable table with a header row and a horizontal rule.

Details:

- Headers and cells are copied.
- The number of columns is clamped to `[1, 32]`.
- Column widths size to the widest header or cell. If the total exceeds the
  inner width, the last column shrinks (to at least 1).
- The header is muted and bold; a `─` rule follows it.
- Body rows are selectable and highlighted; the selection stays visible.
- Natural width is the sum of column widths plus two spaces between columns.
  Natural height is `rows + 2`, minimum 3.
- Default height is the natural height; give it `grow`/`height` for scrolling.

Keyboard: Up/Down, Page Up/Down, Home/End, Enter (`on_action`).

Mouse: wheel scrolls, left click selects a row, clicking the selected row
calls `on_action`.

`on_change` is called when the selected row actually changes.

```c
const char *headers[] = {"Name", "Size", "Status"};
fp_widget *table = fp_table_new(root, headers, 3);
table->grow = 1;

const char *row1[] = {"notes.md", "2 KB", "ok"};
fp_table_add_row(table, row1);

table->on_change = on_row_selected;
table->on_action = on_row_activated;
```

`fp_table_clear` removes all rows but keeps headers and column count. It resets
selection and scroll to 0. The table does not own your source data; the copied
cells are freed with the table or on clear.

## Text area

```c
fp_widget *fp_textarea_new(fp_widget *parent, const char *placeholder);
const char *fp_textarea_get(const fp_widget *w);
void        fp_textarea_set(fp_widget *w, const char *text);
void        fp_textarea_set_submit(fp_widget *w, bool on);
```

A multi-line editor with soft wrapping.

Behavior:

- Placeholder appears when empty; focused text area draws a cursor block on the
  first cell.
- Text is stored as UTF-8 bytes; edits move by code point.
- Soft-wraps visual rows to the inner width, breaking at any code point that
  fits (no word wrap).
- Vertical cursor movement tries to preserve the visual column.
- Page Up/Down move five visual rows.
- Home/End go to the start/end of the current visual line.
- Ctrl+A / Ctrl+E go to the start/end of the current visual line; Ctrl+U
  clears the whole buffer.
- Enter inserts a newline unless submit mode is on.
- With `fp_textarea_set_submit(w, true)`, Enter calls `on_action` and
  Shift+Enter still inserts a newline.
- Every edit calls `on_change`.
- Natural size is 24 columns wide and between 3 and 8 rows based on line
  count; override with `width`/`height` or `grow`.
- No selection, clipboard, undo, or syntax highlighting. Implement these in a
  custom widget if needed.
- `fp_textarea_get` returns the internal pointer; it is valid until the next
  edit or destruction.
- `fp_textarea_set` copies text and places the cursor at the end.
- `fp_textarea_set_submit` only toggles the Enter behavior.
- The text area does not automatically grow with content unless you sizes it
  with `grow` and the parent gives it space.

Example:

```c
static fp_widget *prompt;

static void send_message(fp_widget *w) {
    (void)w;
    const char *text = fp_textarea_get(prompt);
    if (!text[0]) return;
    add_message(text);
    fp_textarea_set(prompt, "");
}

prompt = fp_textarea_new(root, "Type a message...");
prompt->grow = 1;
prompt->on_action = send_message;
fp_textarea_set_submit(prompt, true);
fp_widget_focus(prompt);
```

## Keyed list reconciliation

```c
typedef fp_widget *(*fp_keyed_make_fn)(fp_widget *parent, int index, void *ctx);

void fp_keyed_sync(fp_widget *parent, const uint64_t *keys, int n,
                   fp_keyed_make_fn make, void *ctx);
```

`fp_keyed_sync` updates the keyed children of a container so they match a key
array, reusing widgets whose key still exists.

Algorithm:

1. Collect direct children with `keyed == true`.
2. Match each requested key to the first unmatched existing child with the
   same key.
3. Destroy existing keyed children whose keys are not requested.
4. For each unmatched requested key, call `make(parent, index, ctx)`, then set
   its `key` and `keyed` flag.
5. Detach all result widgets and append them in key order.

Notes:

- Non-keyed children are not collected or destroyed. Reordering appends the
  keyed results after any non-keyed children.
- Matching is O(n²); fine for hundreds of rows.
- Duplicate keys match the first unmatched child.
- If `make` returns `NULL`, that slot is skipped.
- The function requests a redraw.
- It does not call `on_change` or any other callback.

Example:

```c
static fp_widget *make_row(fp_widget *parent, int index, void *ctx) {
    (void)index;
    row_data *data = (row_data *)ctx;
    fp_widget *row = fp_box_new(parent);
    fp_scope *scope = fp_scope_new();
    fp_widget_bind_scope(row, scope);
    fp_scope_enter(scope);
    fp_label_new(row, data->title);
    fp_effect_new(render_row, data);
    fp_scope_leave();
    return row;
}

uint64_t keys[] = {1001, 1002, 1003};
fp_keyed_sync(container, keys, 3, make_row, my_data);
```

Use `fp_widget_set_key(w, key)` when constructing a keyed widget manually
instead of passing it through `fp_keyed_sync`.

## Widget lifecycle

### Destroy

```c
void fp_widget_destroy(fp_widget *w);
```

- Unlinks the widget from its parent.
- Clears app focus if it points into the subtree.
- Clears app root/modal/hover pointers if they point at the widget.
- Cancels tweens on its own color, alpha, and progress fields.
- Calls `on_destroy` on the widget and each descendant.
- Frees the widget-bound scope and kind-specific strings.
- Frees the node.

Destroying the app root is allowed; the app root pointer becomes `NULL` and
the next frame draws only the overlay.

### Visibility and focus

```c
fp_widget_set_visible(w, false);
fp_widget_focus(w);          // only if focusable and visible
```

Focus is not cleared explicitly when a widget is hidden; the next frame's
`ensure_focus` moves focus to another focusable widget in the active scope.

### Scopes

```c
fp_scope *s = fp_scope_new();
fp_widget_bind_scope(w, s);
fp_scope_enter(s);
/* create signals/effects owned by w */
fp_scope_leave();
```

The widget frees the scope when destroyed. Do not free it yourself without
clearing `w->scope`.

## Built-in appearance and theming

Built-in widgets read the theme at draw time for accents and chrome, and
animate their own border/background/focus colors. `fp_app_set_theme` retargets
widgets in the root tree over 400 ms. Overlay widgets are not retargeted;
create them after switching, or update their colors yourself.

Per-widget colors:

```c
fp_widget_set_colors(w, fg, bg);     // FP_NOCOLOR = inherit/transparent
w->attrs = FP_BOLD | FP_ITALIC | FP_UNDERLINE | FP_DIM | FP_REVERSE | FP_STRIKE;
```

Text attributes apply to the widget's own drawing, not to children.

## Widget API summary

```c
fp_widget *fp_box_new(fp_widget *parent);
fp_widget *fp_label_new(fp_widget *parent, const char *text);
void        fp_label_set(fp_widget *w, const char *text);
fp_widget *fp_button_new(fp_widget *parent, const char *label);
fp_widget *fp_input_new(fp_widget *parent, const char *placeholder);
const char *fp_input_get(fp_widget *w);
void        fp_input_set(fp_widget *w, const char *text);
fp_widget *fp_list_new(fp_widget *parent, const char **items, int count);
void        fp_list_set_items(fp_widget *w, const char **items, int count);
fp_widget *fp_progress_new(fp_widget *parent);
void        fp_progress_set(fp_widget *w, double value);
void        fp_progress_animate(fp_widget *w, double value, int ms);
fp_widget *fp_spinner_new(fp_widget *parent, int style);
fp_widget *fp_checkbox_new(fp_widget *parent, const char *label);
fp_widget *fp_sparkline_new(fp_widget *parent);
void        fp_sparkline_set(fp_widget *w, const double *data, int n);
void        fp_sparkline_set_range(fp_widget *w, double lo, double hi);
fp_widget *fp_gauge_new(fp_widget *parent);
void        fp_gauge_set(fp_widget *w, double value);
void        fp_gauge_set_caption(fp_widget *w, const char *caption);
fp_widget *fp_chart_new(fp_widget *parent);
void        fp_chart_set(fp_widget *w, const double *const *series, const int *lengths,
                         int nseries);
void        fp_chart_set_range(fp_widget *w, double lo, double hi);
void        fp_widget_set_bg_gradient(fp_widget *w, fp_color end);
void        fp_widget_set_border_gradient(fp_widget *w, fp_color end);
void        fp_widget_set_shadow(fp_widget *w, int on);
fp_widget *fp_custom_new(fp_widget *parent,
                         void (*on_draw)(fp_widget *, fp_canvas *, fp_rect),
                         void (*on_measure)(fp_widget *, int *, int *));

fp_widget *fp_tabs_new(fp_widget *parent, const char **labels, int count);
fp_widget *fp_tabs_page(fp_widget *tabs, int index);
void        fp_tabs_select(fp_widget *tabs, int index);
int         fp_tabs_selected(const fp_widget *tabs);

fp_widget *fp_table_new(fp_widget *parent, const char **headers, int ncols);
void        fp_table_add_row(fp_widget *t, const char **cells);
void        fp_table_clear(fp_widget *t);
int         fp_table_rows(const fp_widget *t);
int         fp_table_selected(const fp_widget *t);
void        fp_table_select(fp_widget *t, int row);

fp_widget *fp_textarea_new(fp_widget *parent, const char *placeholder);
const char *fp_textarea_get(const fp_widget *w);
void        fp_textarea_set(fp_widget *w, const char *text);
void        fp_textarea_set_submit(fp_widget *w, bool on);

void fp_keyed_sync(fp_widget *parent, const uint64_t *keys, int n,
                   fp_keyed_make_fn make, void *ctx);

void fp_widget_set_size(fp_widget *w, int width, int height);
void fp_widget_set_grow(fp_widget *w, int grow);
void fp_widget_set_padding(fp_widget *w, int t, int r, int b, int l);
void fp_widget_set_gap(fp_widget *w, int gap);
void fp_widget_set_border(fp_widget *w, fp_border border, fp_color color);
void fp_widget_set_colors(fp_widget *w, fp_color fg, fp_color bg);
void fp_widget_set_visible(fp_widget *w, bool visible);
void fp_widget_set_align(fp_widget *w, fp_align align);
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
void fp_widget_focus(fp_widget *w);
void fp_widget_destroy(fp_widget *w);
```
