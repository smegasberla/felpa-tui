# Examples

The repository ships four application examples. They are useful as
walkthroughs and as starting points. Build them with `make` or CMake.

| Example | Binary | What it demonstrates |
|---|---|---|
| `examples/hello.c` | not built by default | Minimal signal/effect counter |
| `examples/demo.c` | `build/demo` | Dashboard, pages, timers, computed values, themes |
| `examples/opencode.c` | `build/opencode` | Custom-drawn UI, text areas, overlays, animations |
| `examples/felpa.c` | `build/felpa` | Editor with custom canvas drawing, modal help, undo |

## hello: the smallest reactive app

`examples/hello.c` is about 40 lines:

```c
static fp_signal *count;
static fp_widget *label;

static void show(void *ctx) {
    (void)ctx;
    char buf[64];
    snprintf(buf, sizeof buf, "count: %d", (int)fp_signal_get(count));
    fp_label_set(label, buf);
}

static void inc(fp_widget *w) {
    (void)w;
    fp_signal_set(count, fp_signal_get(count) + 1);
}

int main(void) {
    fp_app *app = fp_app_new();
    fp_widget *root = fp_app_root(app);

    count = fp_signal_new(0);
    label = fp_label_new(root, "");
    label->as.label.align = FP_TEXT_CENTER;
    label->grow = 1;

    fp_widget *row = fp_box_new(root);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 2;
    fp_widget_set_padding(row, 0, 2, 0, 2);
    fp_button_new(row, " - ")->on_action = dec;
    fp_button_new(row, " + ")->on_action = inc;

    fp_effect *e = fp_effect_new(show, NULL);
    int rc = fp_app_run(app);
    fp_effect_free(e);
    fp_signal_free(count);
    fp_app_free(app);
    return rc;
}
```

Key ideas:

- The effect runs once before the loop to render `count: 0`.
- `inc` writes the signal, which re-runs the effect synchronously.
- The label is updated with `fp_label_set`, which copies the string and marks
  the frame dirty.
- The root is a column; the label grows to fill the remaining height and the
  button row has a fixed height of 3.
- Buttons are focusable by default, so Tab + Enter also works.

Run it by compiling directly:

```sh
cc -std=c11 -Iinclude examples/hello.c build/libfelpa.a -lm -lpthread -o hello
./hello
```

## demo: dashboard with pages, timers, and themes

`examples/demo.c` is a compact dashboard. It exercises most of the framework
without custom drawing.

### Structure

```
root (column)
├─ header (row, height 3)
├─ body (row, grow 1)
│   ├─ sidebar (column, width 20)
│   └─ main (column, grow 1, titled)
│       ├─ page 0: Dashboard
│       ├─ page 1: Tasks
│       └─ page 2: Settings
└─ footer (label, height 1)
```

### State

```c
static fp_app *g_app;
static fp_signal *g_page;      // active page
static fp_signal *g_count;     // counter
static fp_signal *g_uptime;    // seconds
static fp_signal *g_double;    // computed: count * 2
```

`g_double` is created with `fp_computed(compute_double, NULL)`. Reading it
inside an effect subscribes that effect to the computed signal, which in turn
depends on `g_count`.

### Reactive updates

```c
static void count_label_effect(void *ctx) {
    (void)ctx;
    char buf[96];
    snprintf(buf, sizeof buf, "Count  %d    (x2 = %d)",
             (int)fp_signal_get(g_count), (int)fp_signal_get(g_double));
    fp_label_set(g_count_label, buf);
}
```

The effect subscribes to both `g_count` and `g_double`. A change to either
re-renders the label.

`page_effect` shows the selected page with an alpha fade:

```c
static void page_effect(void *ctx) {
    (void)ctx;
    int p = (int)fp_signal_get(g_page);
    for (int i = 0; i < NPAGES; i++) {
        fp_widget *w = g_pages[i];
        if (i == p) {
            if (!w->visible) {
                w->visible = 1;
                w->alpha = 0.0;
            }
            fp_tween(&w->alpha, 1.0, 260, FP_EASE_OUT_CUBIC);
        } else {
            fp_widget_set_visible(w, false);
        }
    }
    g_main->title = k_page_names[p];
    g_nav->as.list.selected = p;
    fp_widget_set_border(g_main, FP_BORDER_ROUNDED, FP_NOCOLOR);  // redraw
}
```

Note the last line: `g_main->title` and the list selection are direct field
writes, which do not request a redraw. The border setter with `FP_NOCOLOR`
requests one without changing the border color.

### Cards, gauges and a live chart

The demo dresses its boxes with the visual skin and streams samples into the
data widgets:

```c
static fp_widget *card(fp_widget *parent, const char *title) {
    fp_widget *box = fp_box_new(parent);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_NOCOLOR);
    box->title = title;
    box->dir = FP_COL;
    box->grow = 1;
    box->pad_glow = 1;                 /* border lifts on focus/hover */
    fp_widget_set_shadow(box, 1);
    return box;
}

fp_widget *gauge = fp_gauge_new(card_box);
fp_gauge_set_caption(gauge, "CPU");
fp_gauge_set(gauge, 0.42);            /* eases to the new value */
```

The palette pass derives every gradient from the active theme, so a theme flip
re-skins the whole dashboard:

```c
fp_theme th = *fp_app_theme(g_app);
fp_widget_set_colors(card, th.text, th.surface);
fp_widget_set_bg_gradient(card, fp_color_lerp(th.surface, th.accent, 0.09));
fp_widget_set_border_gradient(card, fp_color_lerp(th.border, th.accent, 0.45));
```

### Timers

```c
g_timer_load = fp_timer_every(g_app, 900, on_load_tick, NULL);
g_timer_clock = fp_timer_every(g_app, 1000, on_clock_tick, NULL);
g_timer_stream = fp_timer_every(g_app, 700, on_stream_tick, NULL);
```

`on_load_tick` animates three progress bars to random values.
`on_stream_tick` pushes a new sample into each rolling history and updates the
sparklines, gauges and chart. `on_clock_tick` increments `g_uptime`, which
re-runs the clock effect.

Timers run on the UI thread. They do not request a frame by themselves; the
tween and signal write do.

### Global keys

```c
static bool global_keys(fp_app *app, const fp_event *ev, void *ctx) {
    (void)app; (void)ctx;
    if (ev->key == FP_KEY_CHAR && !ev->mods && ev->cp >= '1' && ev->cp <= '3') {
        fp_signal_set(g_page, (double)(ev->cp - '1'));
        return true;
    }
    return false;
}
fp_app_on_key(g_app, global_keys, NULL);
```

The hook runs only after the focused widget and fallbacks decline the key.

### Theme toggle

```c
static void on_theme_toggle(fp_widget *w) {
    fp_theme t = w->as.checkbox.checked ? fp_theme_light() : fp_theme_dark();
    fp_app_set_theme(g_app, t);
}
```

The theme change retargets all root widgets over 400 ms. The checkbox itself
is in the root tree, so it transitions too.

### Run

```sh
make
./build/demo
```

Keys: Tab/Shift+Tab focus, 1/2/3 pages, t theme, arrows navigate, Enter activates,
mouse clicks and wheel work, Ctrl+Q quits.

## opencode: a custom-drawn terminal UI

`examples/opencode.c` recreates an OpenCode-style terminal interface. It is a
showcase of the lower-level API rather than a network client.

Techniques used:

- **Custom drawing.** The logo, message column, sidebar, prompt chrome, tab
  bar, status row, command palette, and dialog are custom widgets with
  `on_draw`. They use `fp_canvas_put`, `fp_canvas_text`, `fp_canvas_fill`, and
  `fp_canvas_set_clip`.
- **Custom measurement.** `on_measure` supplies natural sizes where needed.
- **Text area.** The prompt is `fp_textarea_new`; Enter submits because
  `fp_textarea_set_submit(ta, true)`. The prompt height is controlled by the
  parent box.
- **Overlay palette.** The command palette is a custom widget in the overlay,
  positioned above the prompt with `fp_widget_set_absolute` and shown/hidden
  with `fp_widget_set_visible`.
- **Modal dialog.** The model selector is a centered custom widget in the
  overlay. `fp_app_set_modal` traps focus and dims the background;
  `fp_app_dismiss_modal` tears it down.
- **Animation.** Sidebar width and dialog scale use `fp_tween_from`.
- **Toasts.** Model and agent changes show `fp_app_toast`.
- **Post queue.** `fp_app_post(S.app, clear_prompt_cb, self)` clears the prompt
  from a deferred UI callback.
- **Periodic tick.** `fp_timer_every(S.app, 16, tick, NULL)` advances the
  animation and spinner state.

Screens:

- Home: logo, prompt, hint row, footer.
- Palette: `/` or Ctrl+P opens a command list above the prompt.
- Model dialog: a selectable list with sections.
- Session: tab bar, message column, sidebar, prompt, status.

Run:

```sh
make build/opencode
./build/opencode
```

Keys:

| Key | Action |
|---|---|
| Type + Enter | Start a session |
| `/` or Ctrl+P | Command palette |
| Up/Down | Move in lists/palette |
| Tab | Complete a command |
| Shift+Tab | Switch agent |
| Esc | Close overlays |
| Ctrl+Q | Quit |

The example is intentionally self-contained and does not contact a network.

## felpa editor: a real application

`examples/felpa.c` is a small C/C++ editor built with felpa. It demonstrates
how far custom drawing can go.

Features:

- Syntax highlighting for keywords, types, functions, strings, comments, and
  preprocessor lines.
- Line-number gutter.
- Current-line highlight and block cursor.
- Horizontal and vertical scrolling.
- Mouse placement of the cursor.
- Undo/redo.
- Save with Ctrl+S.
- F1 help panel as a modal overlay.
- Toast notifications.
- `--light` for the light theme.
- `--dump file` to render one headless frame as plain text and exit.

Architecture:

```
root (column)
├─ header   (custom, height 1)
├─ editor   (custom, grow 1, rounded border)
└─ footer   (custom, height 1)

overlay
└─ help     (custom, 64x16, centered, modal when visible)
```

The editor stores its own text buffer, cursor, selection, undo stack, and
scroll offsets. All rendering happens in `editor_draw`, which uses canvas
primitives and the theme. Keys are handled in a custom `on_key` callback.
The modal help panel demonstrates `fp_app_set_modal` and
`fp_app_dismiss_modal`.

Run:

```sh
make build/felpa
./build/felpa path/to/file.c
./build/felpa --light path/to/file.c
./build/felpa --dump path/to/file.c
```

Keys:

| Key | Action |
|---|---|
| Arrows, Home/End, Page Up/Down | Move the cursor |
| Ctrl+S | Save |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| F1 | Shortcut panel |
| Ctrl+Q | Quit (asks twice with unsaved changes) |

`--dump` creates a headless app, draws one frame, prints the text, and exits.
It is a practical example of using the framework without a terminal.

## felpa files: a working file manager

`examples/files.c` is the largest example and the one meant to be used daily:
a two-pane file manager with a live preview, filtering, sorting and the usual
file operations. It is also the best reference for a custom-drawn widget that
holds its own state.

```sh
make                      # build/files
./build/files             # or: FELPA_FILES_DIR=/some/dir ./build/files
make static               # bin/felpa-files, stripped and statically linked
```

### Layout

```
header    brand | current path | item counts
body      Places card | Files card (custom widget) | Preview card
status    filter field | status message | hints
```

The three body cards are boxes with the visual skin (`bg_grad`,
`border_gradient`, `shadow`, `pad_glow`). The file list and the preview are
`fp_custom_new` widgets: everything visible (icons, aligned columns, selection
bar, scrollbars) is drawn by hand in `on_draw`, which keeps the tree tiny even
in a directory with thousands of entries. Only visible rows are drawn.

### State

The model is plain C: a fixed array of entries read with `opendir`/`lstat`, a
sorted-and-filtered index array, and cursor/scroll integers. One signal,
`g_sel_sig`, carries the selection; an effect re-derives the path label, the
item counts and the preview whenever it changes.

```c
static fp_signal *g_sel_sig;

static void sync_headers(void *ctx) {
    /* rewrite labels, then rebuild the preview for the new selection */
    refresh_preview();
    fp_widget_invalidate(g_list);
}
```

### Keys

| Key | Action |
|---|---|
| `j k` `↑ ↓` | move |
| `Enter` `l` | open a directory, or open a file in the viewer |
| `h` `Backspace` | parent directory |
| `g` `G` | first / last |
| `/` | filter, typed into the field at the bottom |
| `.` | hidden files |
| `s` `r` | cycle sort / reverse |
| `n` `R` `d` | new folder / rename / move to trash |
| `o` | hand the file to `xdg-open` |
| `t` `?` `q` | theme, help, quit |

### Details worth copying

- **Trash instead of delete.** `d` renames into
  `~/.local/share/felpa-files/trash/<time>-<name>`, behind a confirm modal.
- **Responsive panes.** `responsive()` drops the preview below 100 columns and
  the sidebar below 76, so narrow terminals get the list at full width.
- **Modals are cheap.** `modal_box()` builds a centered, shadowed box on the
  overlay; `fp_app_set_modal` traps focus and `fp_app_dismiss_modal` frees it
  and restores the previous focus.
- **The viewer** is another custom widget: it draws a line-number gutter, a
  scroll rail and handles `j k PgUp PgDn g G` while Esc closes the modal.

## Patterns extracted from the examples

### Keep state in file-scope structs or variables

C callbacks have no user-data parameter on widgets. Use `w->user` or
file-scope state. For multiple instances, store per-instance state in
`w->user` and free it in `on_destroy`.

### Use signals for model state, not for every pixel

Signals and effects are best for model-to-label bindings and derived values.
For editor-like content that changes every key, custom drawing with direct
state reads is simpler and avoids an effect per keystroke.

### Request redraws after direct writes

Direct field writes are cheap but silent. Use a setter, a signal write, or a
tween. The demo uses `fp_widget_set_border(..., FP_NOCOLOR)`.

### Prefer the overlay for anything floating

Palettes, dialogs, dropdowns, and toasts belong in `fp_app_overlay`. Use
`fp_widget_set_absolute` or `fp_widget_set_centered`, and hide widgets instead
of destroying/recreating them when they are reused.

### Destroy modals through the app

`fp_app_dismiss_modal` destroys the modal and restores focus. Do not destroy
the modal widget yourself and leave the app's modal pointer dangling.

### Headless mode is a first-class path

The editor's `--dump`, the snapshot tests, and the benchmark all use
`fp_app_new_headless`. Design rendering so it works without a terminal.

## Building and running examples

Make:

```sh
make
./build/demo
./build/opencode
./build/files
./build/felpa examples/hello.c
```

CMake:

```sh
cmake -S . -B build
cmake --build build
./build/demo
./build/opencode
./build/felpa_editor examples/hello.c   # or ./build/felpa depending on config
```

`hello.c` is not part of the default build; compile it with the library or add
it to your own CMake project.
