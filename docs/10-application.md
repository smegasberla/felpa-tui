# Application

The `fp_app` object owns the widget trees, the frame buffers, the theme, the
focus, the timers, the input parser, and the cross-thread work queue. This
chapter covers its lifecycle, layers, timers, headless mode, and related
utilities.

The implementation is in `src/core/app.c`.

## Lifecycle

### Create

```c
fp_app *fp_app_new(void);
fp_app *fp_app_new_headless(int width, int height);
```

`fp_app_new`:

- Queries the terminal size through the platform layer. If that fails, it uses
  80x24.
- Selects the dark theme.
- Allocates `cur` and `prev` cell buffers.
- Creates the root widget (a full-screen column box).
- Creates the overlay layer, including a toast layer.
- Detects a preferred color depth from the environment.

It does not enter raw mode or write to the terminal. Terminal setup happens in
`fp_app_run`.

`fp_app_new_headless(width, height)` does the same but marks the app headless
and uses the requested size. It never touches a terminal. Width and height
must be positive; values below 1 fall back to 80x24 in `app_init`.

### Free

```c
void fp_app_free(fp_app *app);
```

- If the terminal is active, restores it.
- Frees the overlay subtree and the root subtree.
- Frees both cell buffers and the output buffer.
- Does not free user signals, effects, timers, posted contexts, list item
  arrays, or table data you allocated.

Do not free an app while `fp_app_run` is executing on it.

### Quit

```c
void fp_app_quit(fp_app *app);
```

Requests loop exit. The current frame finishes and the terminal is restored.
Ctrl+Q and Ctrl+C do the same unless the global key hook consumes them.

## Root, size, time, frames

```c
fp_widget *fp_app_root(fp_app *app);
void       fp_app_size(fp_app *app, int *w, int *h);
double     fp_app_time(fp_app *app);      // seconds since start
int        fp_app_frames(fp_app *app);    // rendered frames
```

- The root is a column box with the theme border color. It is laid out over
  the full screen each frame.
- `fp_app_size` writes the current cell dimensions. Either pointer may be
  `NULL`.
- In the interactive loop the clock advances by the measured delta, clamped to
  100 ms. In headless mode it advances by the `dt_ms` passed to
  `fp_app_step`.
- `fp_app_frames` counts frames drawn into `cur`, including headless steps.

## Theme

```c
fp_theme *fp_app_theme(fp_app *app);
void      fp_app_set_theme(fp_app *app, fp_theme t);
```

- `fp_app_theme` returns a mutable pointer to the app's theme.
- `fp_app_set_theme` copies the theme, retargets every widget in the root tree
  to the new colors with a 400 ms tween, and requests a redraw.
- Overlay widgets are not retargeted. Create overlays after the final theme
  switch, or update their colors manually.
- Built-in widgets also read the theme at draw time for accents, progress
  colors, text defaults, and similar chrome.

```c
fp_app_set_theme(app, fp_theme_light());
```

For a custom theme, start from a built-in one and override fields:

```c
fp_theme t = fp_theme_dark();
t.accent = FP_RGB(255, 140, 60);
t.bg = FP_RGB(12, 12, 16);
fp_app_set_theme(app, t);
```

## Focus

```c
fp_widget *fp_app_focused(fp_app *app);
void       fp_widget_focus(fp_widget *w);
```

- Focus routing and Tab cycling are described in
  [Events and input](08-events.md#focus).
- The app re-picks focus each frame if the current widget is hidden, destroyed,
  or outside the active modal.
- Focus changes animate colors over 220 ms and call `on_focus`.

## Layers

felpa has three visual layers:

```
overlay   (drawn last, hit-tested first)
  modal   (optional focus trap, dims everything below)
  toasts
root      (the main widget tree, drawn first)
```

### Overlay

```c
fp_widget *fp_app_overlay(fp_app *app);
```

A full-screen column box drawn above the root and hit-tested first. It is
empty except for the toast layer. Add popups, command palettes, dropdowns, and
dialogs here.

Overlay children are usually absolute or centered:

```c
fp_widget *palette = fp_box_new(fp_app_overlay(app));
fp_widget_set_size(palette, 50, 12);
fp_widget_set_centered(palette);
```

If you add a flow child instead, it follows the overlay's column layout and
can consume the full screen. Hide overlay widgets when not in use.

The overlay is drawn after the root, in sibling order. Later children appear
above earlier children. The toast layer is the first child.

### Modal

```c
void       fp_app_set_modal(fp_app *app, fp_widget *w);
fp_widget *fp_app_modal(fp_app *app);
void       fp_app_dismiss_modal(fp_app *app);
```

`fp_app_set_modal`:

- Stores `w` as the modal and remembers the previous focus the first time a
  modal is set.
- Focuses the first focusable widget inside the modal.
- Traps Tab/Shift+Tab within the modal.
- Dims the root and background when drawing.
- Requests a redraw.

`fp_app_dismiss_modal`:

- Clears the modal.
- Destroys the modal widget and its subtree.
- Restores focus to the remembered widget if it still exists and is visible.
- Requests a redraw.

Important details:

- Only one modal is active at a time.
- The modal should be a child of the overlay. A modal in the root tree is drawn
  as part of the root and then dimmed with it.
- Esc dismisses the modal if no widget or ancestor handled it. The key handler
  chain gets a chance first, so a modal can consume Esc itself.
- While a modal is active, pointer events on the background root are blocked
  when there is no interactive overlay target. Other overlay widgets can still
  receive events; hide them if they must not be clickable.
- `fp_app_set_modal(app, NULL)` clears the pointer without destroying or
  restoring focus. Use `fp_app_dismiss_modal` for normal dismissal.

Example:

```c
static fp_widget *make_confirm(fp_app *app, const char *text) {
    fp_widget *dialog = fp_box_new(fp_app_overlay(app));
    fp_widget_set_size(dialog, 44, 7);
    fp_widget_set_centered(dialog);
    fp_widget_set_border(dialog, FP_BORDER_ROUNDED, app->theme.accent);
    fp_widget_set_padding(dialog, 0, 1, 0, 1);

    fp_label_new(dialog, text);
    fp_widget *row = fp_box_new(dialog);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 2;
    fp_button_new(row, " Cancel ")->on_action = on_cancel;
    fp_button_new(row, " OK ")->on_action = on_ok;

    fp_app_set_modal(app, dialog);
    return dialog;
}
```

### Toasts

```c
void fp_app_toast(fp_app *app, const char *text, int ms);
```

Shows a transient message in the bottom-right corner.

- The toast is a 3-row box with a rounded accent border and surface
  background.
- Width is `text width + 4`, clamped to at least 24 and at most
  `max(24, app width - 4)`.
- It fades in over 200 ms, stays for `ms` (default 2500 if `ms <= 0`), then
  fades out over 300 ms and is destroyed.
- Toasts stack bottom-right inside the toast layer.
- The text is copied into a label.
- Multiple toasts coexist; older ones are above newer ones.

Toasts are fire-and-forget. Do not keep a pointer to one unless you need to
remove it manually before its timer expires.

## Color depth

```c
void fp_app_set_color_depth(fp_app *app, int depth);   // 0, 1, or 2
int  fp_app_color_depth(const fp_app *app);
```

See [Rendering: Color depth](09-rendering.md#color-depth) for detection and
output details. The setting updates a global used by the diff renderer and
requests a redraw.

## Global key hook

```c
void fp_app_on_key(fp_app *app,
                   bool (*fn)(fp_app *app, const fp_event *ev, void *ctx),
                   void *ctx);
```

The hook runs after the focused widget and its ancestors decline a key, and
after Tab, scrolling, and modal-Esc fallbacks. It also runs before Ctrl+Q and
Ctrl+C cause a quit; returning `true` consumes those keys.

```c
static bool global_keys(fp_app *app, const fp_event *ev, void *ctx) {
    (void)app;
    state *s = (state *)ctx;
    if (ev->type != FP_EV_KEY) return false;
    if (ev->key == FP_KEY_CHAR && (ev->mods & FP_MOD_CTRL) && ev->cp == 's') {
        save(s);
        return true;
    }
    if (ev->key == FP_KEY_F1) {
        show_help(s);
        return true;
    }
    return false;
}

fp_app_on_key(app, global_keys, &state);
```

## Timers

```c
typedef void (*fp_timer_fn)(void *ctx);

int  fp_timer_every(fp_app *app, int ms, fp_timer_fn fn, void *ctx);
int  fp_timer_after(fp_app *app, int ms, fp_timer_fn fn, void *ctx);
void fp_timer_cancel(fp_app *app, int id);
```

- Timers live in a fixed array of 64 slots.
- `fp_timer_every` repeats; `fp_timer_after` fires once.
- The return value is the timer id (starting at 1) or `0` if no slot is free.
- `ms <= 0` for `every` becomes a 1 ms period; for `after` it is due
  immediately.
- Timer callbacks run on the UI thread when the app clock reaches the due
  time, at most once per frame per timer.
- Periodic timers reschedule from their due time. If the loop falls behind,
  the next due time is reset to `now + period` instead of firing a burst.
- A callback may add or cancel timers.
- Cancel with the id. Cancelling an unknown id is harmless.
- Timers are not owned by widgets. If a timer's `ctx` points to a widget,
  cancel the timer before destroying that widget.
- Timers themselves do not request a frame. Their callback must use a setter,
  write a signal, or start a tween to cause a redraw.

```c
static void tick_clock(void *ctx) {
    state *s = (state *)ctx;
    fp_signal_set(s->uptime, fp_signal_get(s->uptime) + 1);
}

int id = fp_timer_every(app, 1000, tick_clock, &state);
/* ... */
fp_timer_cancel(app, id);
```

## Cross-thread work

```c
bool fp_app_post(fp_app *app, void (*fn)(fp_app *app, void *ctx), void *ctx);
```

- May be called from any thread.
- The callback is queued (capacity 64) and runs on the UI thread during the
  next loop turn, before the frame is drawn. `fp_app_step` drains the queue
  before dispatching its event.
- Returns `false` if the queue is full.
- The `ctx` is not owned; keep it valid until the callback runs.
- The platform wakes a blocked read where supported. On platforms without a
  wake primitive, the loop notices within its polling interval.
- Posting marks the frame dirty after the callbacks run if any executed.

```c
static void *worker(void *arg) {
    app_state *s = (app_state *)arg;
    result *r = compute_result();             // off the UI thread
    if (!fp_app_post(s->app, apply_result, r)) {
        free(r);
    }
    return NULL;
}

static void apply_result(fp_app *app, void *ctx) {
    result *r = (result *)ctx;
    fp_label_set(status, r->text);
    free(r);
}
```

Do not call signals, widgets, tweens, or timers from the worker.

## Running the loop

```c
int fp_app_run(fp_app *app);
```

Returns `0` on a normal exit, `-1` if the app is headless or terminal setup
fails.

`fp_app_run`:

1. Enters raw mode, the alternate screen, hides the cursor, and enables
   features.
2. Applies the real terminal size.
3. Loops: compute a timeout, read input, parse and dispatch events, flush a
   lone Esc, drain posted work, handle resize, advance the clock, draw and
   present if needed.
4. Exits on quit, EOF, or a fatal read error.
5. Restores the terminal and features.

The loop is the only place raw bytes are parsed. It is blocking; do work in
timers, posted callbacks, or event handlers.

## Headless stepping

```c
void fp_app_step(fp_app *app, int dt_ms, const fp_event *ev);
```

- Drains posted work.
- Dispatches `ev` if non-NULL.
- Advances the clock by `dt_ms` (negative becomes 0), runs tweens and timers.
- Lays out and draws one frame into `cur`.
- Does not present to a terminal.

It works on any app, but is intended for headless apps and tests. The
interactive loop calls the same internal functions.

Use fixed steps for deterministic tests:

```c
for (int i = 0; i < 60; i++) fp_app_step(app, 16, NULL);
```

## Frame inspection

```c
uint32_t fp_app_cell(fp_app *app, int x, int y, fp_style *st);
char    *fp_app_dump_text(fp_app *app);
```

- `fp_app_cell` returns the code point of a cell in the last drawn frame, or
  `0` out of bounds. The optional style receives fg, bg, and attributes.
- `fp_app_dump_text` returns a malloc'd plain-text rendering of the last frame.
  Rows are separated by `\n`; trailing spaces are trimmed; combining marks are
  appended; width-0 halves are skipped. The caller frees the string.

These are useful for golden tests, debugging, and embedding into non-terminal
surfaces.

## Event constructors

`fp_ev_key`, `fp_ev_char`, `fp_ev_mouse`, `fp_ev_paste`, `fp_ev_mouse_move`,
and `fp_ev_focus` build events for `fp_app_step`. See
[Events and input](08-events.md#event-constructors).

## Application patterns

### App skeleton with cleanup

```c
typedef struct {
    fp_app *app;
    fp_signal *count;
    fp_effect *render;
} app_state;

int run(void) {
    app_state s = {0};
    s.app = fp_app_new();
    if (!s.app) return 1;

    s.count = fp_signal_new(0);
    fp_widget *label = fp_label_new(fp_app_root(s.app), "0");
    s.render = fp_effect_new(render_count, label);

    int rc = fp_app_run(s.app);

    fp_effect_free(s.render);
    fp_signal_free(s.count);
    fp_app_free(s.app);
    return rc;
}
```

### Modal confirm dialog

```c
static void ask_delete(app_state *s) {
    fp_widget *dialog = fp_box_new(fp_app_overlay(s->app));
    fp_widget_set_size(dialog, 44, 7);
    fp_widget_set_centered(dialog);
    fp_widget_set_border(dialog, FP_BORDER_ROUNDED, fp_app_theme(s->app)->danger);
    fp_label_new(dialog, "Delete this item?");
    fp_widget *row = fp_box_new(dialog);
    row->dir = FP_ROW;
    row->height = 3;
    row->gap = 2;
    fp_button_new(row, " Cancel ")->on_action = cancel_delete;
    fp_button_new(row, " Delete ")->on_action = confirm_delete;
    fp_app_set_modal(s->app, dialog);
}
```

### Background job

```c
typedef struct { fp_app *app; fp_widget *label; } job;

static void job_done(fp_app *app, void *ctx) {
    job *j = (job *)ctx;
    (void)app;
    fp_label_set(j->label, "done");
    free(j);
}

static void *job_thread(void *arg) {
    job *j = (job *)arg;
    heavy_work();
    if (!fp_app_post(j->app, job_done, j)) free(j);
    return NULL;
}
```

## Application API summary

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
