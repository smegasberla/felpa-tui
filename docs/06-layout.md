# Layout

felpa uses a small flex layout engine. Every widget has an outer rectangle
(`rect`) and an inner content rectangle (`inner`); children are placed inside
the parent's inner rectangle according to the parent's direction, gap,
alignment, and the children's size rules.

Layout is recomputed from scratch on every frame. There is no retained layout
cache, so changing `grow`, `width`, text, visibility, or children is reflected
on the next frame.

## Geometry

```c
typedef struct { int x, y, w, h; } fp_rect;
```

- `x` grows to the right; `y` grows downward.
- Units are terminal cells.
- A wide character occupies two cells; a zero-width mark occupies zero.
- `widget->rect` is the full outer rectangle.
- `widget->inner` is `rect` shrunk by the border (if any) and by padding.

```
outer rect
┌───────────────────────────────┐  ← border (1 cell if enabled)
│ pad_t                         │
│  ┌─────────────────────────┐  │  ← inner
│  │ content                 │  │
│  └─────────────────────────┘  │
│ pad_b                         │
└───────────────────────────────┘
  pad_l                     pad_r
```

Only one-cell borders exist; `FP_BORDER_NONE` has thickness 0 and all other
border styles have thickness 1.

## Widget tree

Creating a widget with a parent appends it:

```c
fp_widget *root = fp_app_root(app);     // full-screen column box
fp_widget *body = fp_box_new(root);     // appended to root
fp_widget *title = fp_label_new(body, "Title");
```

Siblings are stored in a doubly linked list and drawn in order. Later siblings
are drawn on top of earlier ones, and hit testing walks in reverse. Use
sibling order as your z-order.

`parent`, `first`, `last`, `next`, `prev`, and `nchildren` are public fields.
Prefer constructors and `fp_widget_destroy`; manual list surgery is not
supported.

## Direction

A box has `dir`:

```c
box->dir = FP_ROW;   // children left to right
box->dir = FP_COL;   // children top to bottom (default)
```

The direction defines the **main axis** (row width or column height) and the
**cross axis** (row height or column width).

- Root is a column box.
- `fp_box_new` defaults to `FP_COL`.
- Most other widgets ignore `dir` because they do not lay out children.

## Padding and borders

```c
fp_widget_set_padding(w, top, right, bottom, left);
fp_widget_set_border(w, FP_BORDER_ROUNDED, FP_RGB(80, 90, 110));
```

- Padding is applied inside the border.
- Border is drawn on `rect`, padding is inside it.
- Both reduce `inner`.
- Negative inner sizes are clamped to 0, so a tiny widget draws nothing
  instead of overflowing.

Border styles:

| Value | Look |
|---|---|
| `FP_BORDER_NONE` | No border (default) |
| `FP_BORDER_SINGLE` | `┌─┐│└─┘` |
| `FP_BORDER_ROUNDED` | `╭─╮│╰─╯` |
| `FP_BORDER_DOUBLE` | `╔═╗║╚═╝` |
| `FP_BORDER_HEAVY` | `┏━┓┃┗━┛` |

A title can be shown in the top border:

```c
box->title = "Settings";   // stored pointer, not copied
```

`fp_widget_set_border(w, style, color)` only changes the color when
`color.set` is non-zero. Passing `FP_NOCOLOR` keeps the current border color
while still requesting a redraw:

```c
fp_widget_set_border(w, w->border, FP_NOCOLOR);   // redraw request
```

## Sizing

Each flow child independently chooses a main-axis size:

| Condition | Size |
|---|---|
| `width` (row) or `height` (column) is greater than 0 | That fixed size, clamped by min/max |
| Main size is 0 and `grow > 0` | A share of the remaining space |
| Main size is 0 and `grow == 0` | The child's natural size, clamped by min/max |

A fixed size wins over `grow`. To make a widget flexible, leave its main-axis
size at 0 and set `grow`.

### Grow

`grow` is a weight, not a percentage. Remaining space is divided in proportion
to the weights of flexible children:

```c
left->grow = 1;
right->grow = 2;      // right gets twice the leftover space
```

The distribution handles min/max clamping: a child that hits its limit is
frozen at that size and the remaining space is shared again among the others,
up to eight passes.

### Shrink

When fixed and natural children do not fit, `shrink` lets them give space
back:

```c
fp_widget_set_shrink(description, 1);
```

The amount removed from each shrinkable child is proportional to
`shrink * current_size`, never below its `min_w`/`min_h`. Shrinking runs only
when the content overflows, up to eight passes. `shrink` defaults to 0, so
children do not shrink unless you opt in.

### Limits

```c
fp_widget_set_limits(w, min_w, min_h, max_w, max_h);
```

- `0` means unset for min values.
- `0` means unlimited for max values.
- Main-axis limits are applied to width in a row and height in a column.
- Cross-axis limits are applied to the other dimension.

### Cross-axis size and alignment

After the main size is decided, the cross size is:

1. the declared `height` in a row (or `width` in a column), if greater than 0;
2. otherwise the full cross size if `align == FP_ALIGN_STRETCH` (default);
3. otherwise the child's natural cross size.

It is clamped to limits and to the available cross size. Then:

| `align` | Position |
|---|---|
| `FP_ALIGN_STRETCH` | Fill the cross axis (default) |
| `FP_ALIGN_START` | At the start |
| `FP_ALIGN_CENTER` | Centered |
| `FP_ALIGN_END` | At the end |

```c
row->dir = FP_ROW;
row->align = FP_ALIGN_CENTER;   // vertical centering of row children
toolbar->align = FP_ALIGN_END;  // right-align in a column
```

### Gap

`gap` is the number of cells between visible flow children:

```c
fp_widget_set_gap(list, 1);
```

The gap is subtracted from the available main space before grow and shrink
distribution.

### Worked example

```c
fp_widget *root = fp_app_root(app);     // column, full screen

fp_widget *header = fp_box_new(root);
header->height = 3;                     // fixed height
header->dir = FP_ROW;
header->gap = 1;

fp_widget *body = fp_box_new(root);
body->grow = 1;                         // take all remaining height
body->dir = FP_ROW;

fp_widget *sidebar = fp_box_new(body);
sidebar->width = 24;                    // fixed width

fp_widget *main = fp_box_new(body);
main->grow = 1;                         // take the remaining width
```

If the terminal is 80x24, root inner is 80x24. Header takes 3 rows, body gets
21. Inside body, sidebar takes 24 columns, main takes the other 56 (minus any
gap). All children stretch vertically because `align` defaults to stretch.

## Natural size

Natural size is computed from content, then outer size adds border and
padding.

| Widget | Natural width | Natural height |
|---|---|---|
| Label | Widest line | Number of lines |
| Button | Label width | 1 (plus padding and border) |
| Input | `max(20, placeholder width)` | 1 |
| List | Widest item + 2 | Item count |
| Progress | 24 | 1 (height is set in the constructor) |
| Spinner | 1 | 1 |
| Checkbox | `3 + label width` | 1 |
| Box | Extent of visible non-absolute children | Extent of visible non-absolute children |
| Custom | `on_measure` result | `on_measure` result |

When a box or custom widget has children, its natural size is the children's
extent. For other kinds, natural content size and children extent are combined
with the maximum. For custom widgets with children, the children extent wins
over `on_measure`.

Labels with `wrap = true` in a column compute their natural height from the
width they would receive. This is what makes wrapped text grow vertically
without an explicit height.

## Wrapping labels

```c
fp_widget *text = fp_label_new(parent, "A long sentence that should wrap.");
fp_widget_set_wrap(text, true);
```

- Wrapping is word-based at spaces; a word longer than the line is hard-broken.
- Explicit `\n` starts a new line.
- Trailing spaces on each visual line are trimmed.
- The label's natural height is the number of wrapped lines for the width it
  receives.
- Without `wrap`, the label draws each explicit line clipped to its width.

The text area always soft-wraps by code point; labels are the only widget with
the `wrap` option.

## Visibility

```c
fp_widget_set_visible(w, false);
```

Invisible widgets are skipped by layout, drawing, hit testing, and focus
collection. They keep their state and are laid out again when shown.

Hiding a parent hides the whole subtree. `fp_app` re-picks focus if the
focused widget becomes hidden.

## Absolute positioning

Absolute children are removed from the flex flow and positioned relative to
the parent's inner rectangle.

```c
fp_widget *popup = fp_box_new(fp_app_overlay(app));
fp_widget_set_size(popup, 40, 12);
fp_widget_set_absolute(popup, 5, 2);   // 5 right, 2 down from parent inner origin
```

```c
fp_widget *dialog = fp_box_new(fp_app_overlay(app));
fp_widget_set_size(dialog, 50, 16);
fp_widget_set_centered(dialog);        // absolute + centered in the parent
```

- Size is the declared width/height, or the natural size if not declared.
- The size is clamped by min/max and to the parent's inner width/height.
- `ax` and `ay` are relative to the parent's inner origin.
- Centering uses the parent's inner rectangle.
- Absolute children are still drawn in sibling order, so they are not
  automatically on top of later siblings. Place overlays in the overlay layer
  or ensure their sibling order puts them last.

`fp_widget_set_absolute` clears the centered flag; `fp_widget_set_centered`
sets it again.

## Scrolling

A column box can scroll its content vertically:

```c
fp_widget *list = fp_box_new(parent);
fp_widget_set_scrollable(list, true);
list->grow = 1;
for (int i = 0; i < 100; i++) fp_label_new(list, make_line(i));
```

Behavior:

- Only column containers with `scrollable = true` scroll.
- `content_h` is recomputed each layout as the natural height of visible,
  non-absolute children plus gaps.
- The flow rectangle is extended below the inner rectangle by the scroll
  offset, and children are clipped to the inner rectangle.
- The scroll offset is clamped so the last line cannot go past the bottom.
- If content is taller than the inner height, a right-edge scrollbar is drawn
  with a `│` track and a proportional `█` thumb.
- Wheel scrolling in the app moves a scrollable container by 3 lines.
- When a descendant has focus, arrow keys, Page Up/Down, Home, and End are
  translated into scrolling if no widget handled them.
- `fp_widget_scroll_by(w, dy)` clamps and requests a redraw.
- `fp_widget_scroll_end(w)` jumps to the bottom.
- Turning scrolling off resets `scroll_y` to 0.

The list widget has its own internal scrolling (`as.list.scroll`) separate
from the container scroll. Use a scrollable box for mixed content; use a list
for a simple selectable list.

## Drawing and clipping

- A widget draws its background over its full `rect`.
- It draws its border on `rect`.
- It draws kind content inside `inner`.
- It calls `on_draw(w, canvas, inner)` for custom drawing.
- It draws children clipped to `inner`, so children never paint over the
  parent's border.
- Children are drawn after the parent's own content.
- Scrollbars are drawn after children, at the outer right edge.

Clipping uses absolute cell coordinates. `fp_canvas_set_clip` returns the
previous rectangle so you can restore it.

## Hit testing

`fp__widget_hit` walks visible children in reverse order (last sibling first),
then checks the widget itself. A point inside a widget's `rect` but outside
its `inner` still hits the widget, but a scrollable container clips children
to its inner rectangle.

The pointer target is the deepest hit widget or its nearest ancestor that is
interactive (`focusable`, has `on_action`, is a list, has `on_mouse`) or
scrollable. This is why hovering a label inside a button highlights the
button.

## Measurement and layout API

There is no public "measure" call. Layout runs inside the app frame. To
inspect the result, either:

- use a headless app and `fp_app_dump_text`, or
- read `widget->rect` and `widget->inner` after `fp_app_step`.

Custom widgets can implement `on_measure`:

```c
static void my_measure(fp_widget *w, int *cw, int *ch) {
    (void)w;
    *cw = 30;
    *ch = 6;
}

fp_widget *w = fp_custom_new(parent, my_draw, my_measure);
```

The measured size is the content size; border and padding are added by the
layout engine.

## Fixed-size widgets inside flexible parents

If a child has a fixed width but the parent is too narrow, the child is still
given that width unless it has `shrink > 0` and a minimum. Add a minimum so
shrink does not collapse it:

```c
fp_widget_set_limits(panel, 10, 1, 0, 0);
fp_widget_set_shrink(panel, 1);
```

If the total still does not fit and nothing can shrink, children can extend
past the parent's inner rectangle. Drawing is clipped to the parent, so they
are visually cut off rather than overflowing the screen.

## Layout constraints and limitations

- No percentages, aspect ratios, wrapping rows, or grid layout.
- No baseline alignment.
- No intrinsic minimum content size for wrapped labels beyond one cell.
- No automatic scrolling for rows; use a column container or a list.
- Absolute children are constrained to the parent's inner rectangle; there is
  no negative-offset overflow beyond it.
- The root is always laid out to the full terminal size.
- Layout is O(children) per container per frame.
- Wrapped labels measure by allocating and wrapping lines each frame; keep
  wrapping limited to modest text or custom cached drawing for large logs.

## Debugging layout

1. Run headless at a fixed size:

   ```c
   fp_app *app = fp_app_new_headless(60, 20);
   ```

2. Dump the frame:

   ```c
   fp_app_step(app, 16, NULL);
   char *text = fp_app_dump_text(app);
   puts(text);
   free(text);
   ```

3. Inspect rectangles directly:

   ```c
   printf("body: %d,%d %dx%d\n", body->rect.x, body->rect.y,
          body->rect.w, body->rect.h);
   printf("inner: %d,%d %dx%d\n", body->inner.x, body->inner.y,
          body->inner.w, body->inner.h);
   ```

4. Check that parents have a nonzero inner size and that fixed children are
   not consuming more than the available main axis.
