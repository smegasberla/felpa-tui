# Architecture

felpa is small enough to read in one sitting, but the pieces have precise
roles. This chapter explains how a frame is produced, where state lives, how
the input pipeline works, and which objects own which resources.

## High-level view

```
                    ┌─────────────────────────────────────────┐
  terminal bytes ──▶│ input.c: incremental parser             │
  (or Win32        │ UTF-8, CSI/SS3, SGR mouse, paste, focus  │
   records)        └──────────────────┬──────────────────────┘
                                      │ fp_event
                                      ▼
  ┌──────────────┐   writes    ┌──────────────────┐   reads    ┌──────────────┐
  │ app.c        │◀────────────│ reactive.c       │───────────▶│ user effects │
  │ event loop   │  signals    │ signals/effects  │            │ + widgets    │
  │ timers/layers│             │ computed/batch   │            └──────┬───────┘
  └──────┬───────┘             └──────────────────┘                   │
         │ layout                                                      │
         ▼                                                             │
  ┌──────────────┐   draws      ┌──────────────────┐   diff      ┌────────────┐
  │ widget.c     │─────────────▶│ render.c         │────────────▶│ platform   │
  │ flex + tree  │  fp_canvas   │ cell grid + SGR  │  ANSI bytes │ write()    │
  └──────────────┘              └──────────────────┘             └────────────┘
         ▲
         │ frame clock
  ┌──────────────┐
  │ anim.c       │  tweens, springs, timelines
  └──────────────┘
```

Two rules drive the design:

1. **One input parser everywhere.** The Windows backend translates console
   records into the same VT byte sequences a POSIX terminal sends, so input
   handling is written and tested once.
2. **Animation is data, not threads.** A tween writes into a plain field each
   frame. The loop only runs at frame rate while something animates; otherwise
   it blocks on input or the next timer.

## Module map

| File | Responsibility |
|---|---|
| `src/core/reactive.c` | Signals, effects, automatic dependency tracking, computed signals, batching, scopes |
| `src/core/anim.c` | Easing functions, tweens for doubles/colors/signals, springs, timelines |
| `src/core/input.c` | Incremental byte-to-event parser shared by every platform |
| `src/core/render.c` | Cell buffer, canvas drawing, clipping, alpha blending, ANSI diff and color fallback |
| `src/core/widget.c` | Widget tree, natural sizing, flex layout, drawing, focus, hit testing, built-in widget behavior |
| `src/core/widgets_ext.c` | Tabs, table, and multi-line text area built on the public callbacks |
| `src/core/app.c` | Event loop, frame pacing, focus routing, overlay/modal/toast layers, timers, post queue, headless mode |
| `src/core/text.c` | Word wrapping and fitting UTF-8 text to a cell width |
| `src/core/util.c` | UTF-8, width queries, color interpolation, themes, event constructors, OKLab blend |
| `src/core/ext.c` | Setter helpers, scrolling, absolute positioning, widget scopes, keyed reconciliation |
| `src/core/width_table.c` | Generated Unicode 15.1 zero-width and wide ranges |
| `src/platform/posix.c` | termios raw mode, poll, SIGWINCH, TIOCGWINSZ, self-pipe wake-up |
| `src/platform/win32.c` | Console modes, VT output, record translation, resize, spin lock |
| `src/platform/ios.c` | Host output callback, pipe input, host-provided size, close signal |

`src/internal.h` declares the shared implementation details. Nothing in it is
part of the public API.

## Object model

```
fp_app
 ├─ root      : fp_widget (full-screen column box)
 │   └─ ...   : user widget tree
 ├─ overlay   : fp_widget (full-screen column box, drawn above root)
 │   ├─ toast_layer
 │   └─ ...   : modals, popups, absolute widgets
 ├─ focus     : fp_widget* or NULL
 ├─ theme     : fp_theme by value
 ├─ cur, prev : fp_buffer cell grids
 ├─ timers[64]
 ├─ input     : fp_input parser state
 └─ posted[64]: cross-thread callbacks
```

Every widget knows its parent, first/last child, previous/next sibling, and
owning app. Creating a widget with a parent appends it to that parent. The
tree is drawn in sibling order, later siblings on top; hit testing walks in
reverse order.

Reactive state is independent of the tree:

```
fp_signal ──subs──▶ fp_effect
   ▲                  │
   │                  │ reads fp_signal_get inside fn
   └──────────────────┘

fp_computed(fn) = fp_signal + hidden owning fp_effect
```

Tweens are global, keyed by target address and kind. Timers live in the app.
Scopes are a third ownership mechanism: enter a scope, create signals/effects,
leave, and free the scope to free them all.

## The frame pipeline

`fp_app_step` (headless) and the interactive loop both end in the same
pipeline:

```
drain_posted(app)            run queued thread callbacks on the UI thread
dispatch(app, event)         route key or mouse event
advance(app, dt)             app clock += dt; anim tick; run due timers
draw_frame(app)              layout and draw into app->cur
present(app)                 diff app->prev -> app->cur, write ANSI, copy
```

### 1. Drain posted work

Callbacks queued with `fp_app_post` run on the UI thread. At most 64 items
are pending; `fp_app_post` returns `false` when the queue is full.

### 2. Dispatch the event

Keys are routed to the focused widget, then its ancestors, then the fallback
chain (Tab, scrolling, Esc for modals, global hook). Mouse events hit test the
overlay first, then the root unless a modal is active. Details are in
[Events and input](08-events.md).

### 3. Advance time

`app->clock_ms` increases by the frame delta. In the interactive loop the
delta is measured with a monotonic clock and clamped to 100 ms so a suspend
does not jump animations. Timers whose due time has passed run once. Tweens
are advanced and applied.

### 4. Draw into the back buffer

`draw_frame`:

1. Resize `cur` if the terminal changed size.
2. Clear every cell to the theme background and set the foreground to the
   theme text color.
3. `ensure_focus`: if the focused widget is hidden or outside the active
   modal, focus the first focusable widget.
4. Lay out the root over the full screen and draw it.
5. If a modal is active, dim every cell in the buffer.
6. Lay out and draw the overlay layer.
7. Increment the frame counter and clear the redraw flags.

A widget draws its background, border, kind-specific content, custom
`on_draw`, and then its children. Children are clipped to the parent's inner
rectangle.

### 5. Present the frame

The diff renderer compares `prev` and `cur` cell by cell and emits only the
changes: cursor moves, SGR style changes, UTF-8 text. The output is wrapped in
synchronized-output sequences (`CSI ?2026h` / `CSI ?2026l`) to avoid tearing.
`prev` is then replaced by `cur`.

The first frame and every resize force a full redraw. After that, unchanged
cells produce no bytes.

## Interactive loop

`fp_app_run` performs terminal setup and then loops:

1. Compute a wait timeout:
   - 16 ms if a tween is active, a spinner wants frames, or a redraw is
     pending;
   - otherwise up to 250 ms;
   - shorten to the next timer deadline;
   - shorten to 50 ms if a lone ESC is buffered.
2. Block in the platform read for that timeout.
3. Feed bytes to the parser and dispatch decoded events. If input is idle and
   a partial ESC remains, resolve it as the Escape key.
4. Drain posted work.
5. Handle a terminal resize and resize the buffers.
6. Advance time.
7. Draw and present if a redraw is pending, an animation is active, a
   spinner is visible, or this is the first frame.
8. Exit on `fp_app_quit`, Ctrl+Q/C, EOF, or a fatal input error.

On exit, felpa disables bracketed paste, focus reports, kitty keyboard flags,
and mouse reporting, leaves the alternate screen, restores the cursor, and
restores termios. Fatal signals (SIGTERM, SIGHUP, SIGQUIT) restore the
terminal before re-raising with the default action.

### When is a frame drawn?

A frame is drawn when at least one of these is true:

- a public setter, signal write, tween, or theme change set the redraw flag;
- a tween is active;
- a visible spinner requested continuous frames;
- it is the first frame or the terminal was resized.

Writing a public widget field directly does **not** request a redraw. Call a
setter, write a signal, start a tween, or otherwise trigger a redraw after a
direct field change. The demo uses `fp_widget_set_border(w, ..., FP_NOCOLOR)`
as a cheap redraw request.

Timers themselves do not request a frame. A timer callback that changes the UI
must use a setter, write a signal, or start a tween.

## Threading model

felpa is single-threaded by design. The UI thread owns the app, widgets,
signals, effects, tweens, timers, and the terminal.

Thread-safe entry points:

- `fp_app_post(app, fn, ctx)` may be called from any thread. It copies the
  callback into a fixed queue, locks a small platform mutex or spin lock, and
  wakes the loop where the platform supports it. `fn` runs on the UI thread.
- `fp_ios_input(bytes, n)` may be called from any thread. It writes into a
  non-blocking pipe that the iOS backend polls.

Everything else must stay on the UI thread. In particular, do not call
`fp_signal_set`, `fp_signal_get`, `fp_label_set`, or widget setters from a
worker thread. Do the work, then post a callback.

## Ownership and lifetimes

| Object | Owned by | Free with | Notes |
|---|---|---|---|
| `fp_app` | Caller | `fp_app_free` | Shuts down the terminal if active; frees both widget trees, buffers, and the output buffer. Does not free user signals, effects, timers, or posted contexts. |
| Widgets | Parent | `fp_widget_destroy` or `fp_app_free` | Destroying a widget frees its whole subtree. `fp_widget_destroy(root)` empties the app root pointer. |
| Widget labels/text | Widget | Automatically | `fp_label_set`, button labels, checkbox labels, input text/placeholder, textarea text/placeholder, tab labels, table headers and rows are copied. |
| List items | Caller | Caller | `fp_list_new` and `fp_list_set_items` store the `const char **` pointer, not copies. Keep the array and strings alive while the list uses them. |
| Signals | Caller or scope | `fp_signal_free` or `fp_scope_free` | Freeing detaches subscribers. Do not free a signal an effect still reads. |
| Effects | Caller or scope | `fp_effect_free` or `fp_scope_free` | Freeing detaches dependencies and removes the effect from the batch queue. The `ctx` is not freed. |
| Computed signal | Caller or scope | `fp_signal_free` | Frees the hidden owning effect and its box. The user `ctx` is not freed. |
| Scopes | Caller or bound widget | `fp_scope_free` | Frees every signal/effect created while entered. A widget-bound scope is freed with the widget. |
| Tweens | Global engine | Automatic on completion, `fp_tween_cancel` | A tween stores a raw target pointer. Cancel it before the target is freed. Widget destruction cancels tweens on the widget's own color, alpha, and progress fields only. |
| Timers | `fp_app` | `fp_timer_cancel`, `fp_app_free` | The callback and `ctx` are not owned. Cancel timers that reference destroyed widgets. |
| Posted work | Caller | Caller | `ctx` must stay valid until the callback runs. |
| `fp_app_dump_text` | Caller | `free` | Returns a malloc'd string. |
| `fp_app_theme` | App | Do not free | Returns a pointer to the app's theme struct. |
| Canvas | App, during draw | Do not keep | A canvas is only valid inside `on_draw` and drawing helpers. |

### Recommended teardown order

1. Cancel timers that reference widgets you are about to destroy (optional:
   destroying the app stops the loop, so timers simply never run again).
2. Free effects before the widgets they update, so no effect can run against a
   freed widget.
3. Free signals and computed signals.
4. Free scopes not bound to widgets.
5. `fp_app_free(app)`.
6. Free any list item arrays, table data that you allocated, and posted
   contexts.

The examples free effects and signals before the app. `fp_app_free` can be
called first without crashing, but freeing observers first is clearer and
safer if any teardown code triggers a signal.

### Widget callbacks and destruction order

`fp_widget_destroy`:

1. Cancels tweens on the widget's `bg`, `fg`, `border_color`, `alpha`, and
   progress value.
2. Calls `on_destroy(w)` for the widget.
3. Recursively frees children (each child runs the same sequence).
4. Frees the widget-bound scope, if any.
5. Frees kind-specific allocated strings and the widget.

The parent's `on_destroy` runs before its children's. If a child's `on_destroy`
needs data owned by the parent, store it elsewhere or free children explicitly
first.

## Fixed capacities

| Resource | Capacity | Behavior at capacity |
|---|---|---|
| Nested scopes | 32 | Further `fp_scope_enter` calls are ignored |
| Effect recursion depth | 200 | The effect run is skipped |
| Timers | 64 | `fp_timer_every/after` returns 0 |
| Posted callbacks | 64 | `fp_app_post` returns false |
| Focusable widgets collected | 1024 | Extra focusables are ignored for Tab cycling |
| Input parser buffer | 512 bytes | Undecodable garbage is dropped; valid partial sequences are retained |
| Events per read | 64 | Unparsed bytes stay buffered for the next read |
| Timeline entries | dynamic | `abort` on allocation failure |
| Tweens | dynamic | `abort` on allocation failure |

## Design invariants

- The app clock only moves in `fp_app_run` and `fp_app_step`.
- Layout is recomputed every frame; there is no retained layout cache.
- Widgets are never laid out or drawn while invisible.
- A signal read outside a running effect does not subscribe anything.
- Effects rebuild their dependency set on every run; stale dependencies are
  removed first.
- A signal write with an equal `double` value does nothing; use
  `fp_signal_notify` to force subscribers.
- The renderer only writes changed cells; the cell grid is always the source
  of truth.
- All coordinates are terminal cells, and wide characters occupy two cells.

## Limits of the architecture

- No word wrap except labels with `wrap = true` and the text area.
- No absolute z-order beyond sibling order, except the root/overlay/modal
  layering.
- No automatic layout for absolute children beyond natural size, clamped to
  the parent's inner rectangle.
- No grapheme clustering: ZWJ sequences and emoji modifiers are approximated
  by per-code-point widths.
- No bidirectional text, shaping, or font fallback.
- No built-in selection, clipboard, undo, or scrolling for arbitrary widgets.
- Single window, single app loop, single UI thread.
- No dynamic library build target.

## Extending felpa

Prefer composition over modifying the core:

- Build new widgets with `fp_custom_new` and `on_draw`/`on_measure`.
- Build compound widgets (a labeled field, a toolbar) from boxes and existing
  widgets.
- Use `on_key` and `on_mouse` on a container to implement local routing.
- Use scopes bound to a widget for per-row state.
- Use `fp_keyed_sync` for dynamic lists.
- Use the overlay for popups, dialogs, command palettes, and toasts.
- Add a platform backend by implementing the `fp__plat_*` functions declared
  in `src/internal.h`.

See [Widgets](07-widgets.md), [Application](10-application.md), and
[Platforms](11-platforms.md).
