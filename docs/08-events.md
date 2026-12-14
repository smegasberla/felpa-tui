# Events and input

felpa has one event type, `fp_event`, used for keys, mouse input, resizes,
terminal focus changes, and an unused tick marker. Events are values; they are
never allocated.

The parser lives in `src/core/input.c`, routing in `src/core/app.c`, and
per-widget handling in `src/core/widget.c`.

## Event structure

```c
typedef enum {
    FP_EV_NONE = 0,
    FP_EV_KEY,
    FP_EV_MOUSE,
    FP_EV_RESIZE,
    FP_EV_TICK,
    FP_EV_FOCUS
} fp_event_type;

typedef struct {
    fp_event_type type;
    int key;          /* fp_key, for FP_EV_KEY */
    uint32_t cp;      /* code point, for FP_KEY_CHAR */
    int mods;         /* FP_MOD_* */
    int mx, my;       /* zero-based mouse position, for FP_EV_MOUSE */
    int button;       /* FP_MOUSE_* */
    int pressed;      /* 1 press, 0 release */
    int motion;       /* 0 none, 1 hover, 2 drag */
    int w, h;         /* new size, for FP_EV_RESIZE */
} fp_event;
```

`FP_EV_TICK` is declared but not emitted by the app. The frame clock is
advanced with `dt_ms`; use timers for periodic work.

`FP_EV_RESIZE` and `FP_EV_FOCUS` currently only cause a redraw. The app
applies terminal resizes from the platform, and there is no public resized or
focus callback. Widgets never see these events through `on_key`.

## Keys

```c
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
    FP_KEY_F1 = 100      /* F1..F12 are FP_KEY_F1 + (n-1) */
} fp_key;
```

For printable input, `key == FP_KEY_CHAR` and `cp` is the Unicode code point.
Ctrl+letter is normalized to a lowercase `cp` plus `FP_MOD_CTRL`:

```c
if (ev->type == FP_EV_KEY && ev->key == FP_KEY_CHAR &&
    ev->cp == 's' && (ev->mods & FP_MOD_CTRL)) {
    save_file();
    return true;
}
```

Modifiers:

```c
enum {
    FP_MOD_SHIFT = 1,
    FP_MOD_ALT   = 2,
    FP_MOD_CTRL  = 4,
    FP_MOD_PASTE = 8
};
```

`FP_MOD_PASTE` marks characters that arrived inside a bracketed paste. It is
not a keyboard modifier.

Notes:

- Ctrl+Space is reported as a space character with `FP_MOD_CTRL`.
- Ctrl+letter normalization does not apply to Tab, Enter, or Backspace.
- Alt+key is reported as the base key with `FP_MOD_ALT`.
- `FP_KEY_BACKTAB` is Shift+Tab (CSI `Z`).
- Function keys map F1..F12 across the common CSI/SS3 encodings.
- Kitty keyboard protocol reports (`CSI code ; mods u`) are parsed, including
  modifier combinations that plain VT cannot distinguish.

## Mouse

```c
enum {
    FP_MOUSE_LEFT = 0,
    FP_MOUSE_MIDDLE = 1,
    FP_MOUSE_RIGHT = 2,
    FP_MOUSE_WHEEL_UP = 64,
    FP_MOUSE_WHEEL_DOWN = 65,
    FP_MOUSE_NONE = -1
};
```

- `mx` and `my` are zero-based cell coordinates.
- SGR mouse reports are parsed; felpa requests SGR extended mode.
- Wheel events have `pressed = 1`.
- Button presses and releases have `pressed = 1` and `0`.
- Motion:
  - `motion == 1`: hover, no button held.
  - `motion == 2`: drag, a button is held; `button` is the held button.
  - `motion == 0`: no motion (a click/release).
- Modifiers are reported in `mods` for mouse events.
- The Windows backend ignores hover motion and reports clicks and wheel.
- Mouse reporting is enabled on entry and disabled on exit. Terminals that do
  not support it simply never send mouse events.

## Event constructors

Use these in headless tests and automation:

```c
fp_event fp_ev_key(int key, uint32_t cp, int mods);
fp_event fp_ev_char(uint32_t cp);
fp_event fp_ev_mouse(int x, int y, int button, int pressed);
fp_event fp_ev_paste(uint32_t cp);
fp_event fp_ev_mouse_move(int x, int y, int button);   // button -1 = hover
fp_event fp_ev_focus(bool gained);
```

Examples:

```c
fp_app_step(app, 16, &(fp_event){0});                  // a no-op step
fp_event tab = fp_ev_key(FP_KEY_TAB, 0, 0);
fp_event ctrl_s = fp_ev_key(FP_KEY_CHAR, 's', FP_MOD_CTRL);
fp_event click = fp_ev_mouse(10, 4, FP_MOUSE_LEFT, 1);
fp_event hover = fp_ev_mouse_move(10, 4, -1);
fp_event wheel = fp_ev_mouse(10, 4, FP_MOUSE_WHEEL_DOWN, 1);
```

`fp_app_step` does not feed raw bytes; give it already-decoded events. The
interactive loop is the only place raw terminal bytes are parsed.

## Routing: keys

When a key event arrives, `dispatch` does the following:

1. **Ctrl+Q / Ctrl+C.** If the event is Ctrl+Q or Ctrl+C, the global key hook
   runs first. If it returns `true`, the event is consumed. Otherwise the app
   requests quit and returns.
2. **Focused widget.** The focused widget's `on_key` runs first. If it
   returns `true`, the event is consumed.
3. **Built-in handling.** The focused widget's kind-specific handler runs
   (input editing, list navigation, button activation, checkbox toggle, table
   navigation, text area editing).
4. **Ancestors.** If not handled, each ancestor's `on_key` runs from the
   parent upward, stopping at the first `true`.
5. **Tab / Shift+Tab.** If unhandled, Tab moves focus forward and BackTab moves
   it backward, wrapping around the active focus scope.
6. **Scroll fallback.** Up/Down/Page Up/Down/Home/End scroll the nearest
   scrollable ancestor of the focused widget, if any.
7. **Escape and modal.** If unhandled and a modal is active, Esc dismisses the
   modal (which destroys it).
8. **Global key hook.** If still unhandled, the app-level hook runs.

The global hook is set with:

```c
void fp_app_on_key(fp_app *app,
                   bool (*fn)(fp_app *app, const fp_event *ev, void *ctx),
                   void *ctx);
```

Return `true` to consume. This is the right place for app-wide shortcuts,
page switching, command palettes, and confirming quit with unsaved changes.

### Built-in key handling by widget

| Widget | Keys |
|---|---|
| Button | Enter, Space -> `on_action` |
| Checkbox | Enter, Space -> toggle, `on_change`, `on_action` |
| Input | Characters, Backspace, Delete, Left/Right, Home/End, Ctrl+A/E/U, Enter -> `on_action` |
| List | Up/Down, Page Up/Down, Home/End, `j`/`k`, Enter -> `on_action` |
| Table | Up/Down, Page Up/Down, Home/End, Enter -> `on_action` |
| Text area | Characters, Backspace, Delete, arrows, Page Up/Down, Home/End, Ctrl+A/E/U, Enter (newline or submit), Shift+Enter |
| Tabs | Left/Right -> select previous/next |
| Others | Nothing built in; use `on_key` |

`on_key` runs before built-in handling, so it can override any of these keys.

## Routing: mouse

Mouse dispatch:

1. Hit test the overlay layer first.
2. If a modal is active and the overlay hit has no interactive target, swallow
   the event. Clicks on the background root are blocked while a modal is up.
3. Otherwise, if no modal is active, hit test the root.
4. Compute the pointer target: the deepest hit widget or its nearest ancestor
   that is focusable, has `on_action`, is a list, has `on_mouse`, or is
   scrollable.
5. Update hover state (`hovered` on the new target, cleared on the old one).
6. Run `on_mouse` callbacks from the deepest hit widget upward. The first one
   that returns `true` consumes the event.
7. If the event is motion, stop here.
8. Wheel: if the target has a scrollable ancestor, scroll it by 3 lines and
   stop. Otherwise the widget's own wheel handling runs (list/table scroll one
   row).
9. Left press on a focusable target: focus it.
10. Run built-in click behavior:
    - Button: left press -> `on_action`.
    - Checkbox: left press -> toggle, `on_change`, `on_action`.
    - List: standalone wheel scrolls one row; left click selects; clicking the
      selected row -> `on_action`.
    - Table: standalone wheel scrolls; left click selects; clicking the
      selected row -> `on_action`.
    - Any other widget with `on_action`: left press -> `on_action`.

`on_mouse` receives every pointer event, including hover, drag, wheel, press,
and release. It can implement custom drag behavior:

```c
static bool on_drag(fp_widget *self, const fp_event *ev) {
    if (ev->type != FP_EV_MOUSE) return false;
    if (ev->motion == 2 && ev->button == FP_MOUSE_LEFT) {
        self->user = (void *)(intptr_t)ev->mx;   // example state
        return true;
    }
    return false;
}
```

Hover is set on the pointer target, not necessarily the deepest widget. A
label inside a button does not become hovered; the button does.

## Focus

- Constructors mark buttons, inputs, lists, checkboxes, tabs, tables, and text
  areas as focusable.
- Boxes, labels, progress bars, spinners, and custom widgets are not
  focusable by default. Set `w->focusable = 1` to include them.
- `fp_widget_focus(w)` focuses only if the widget is focusable and visible.
- `fp_app_focused(app)` returns the current widget or `NULL`.
- Focus collection is depth-first in sibling order.
- Tab moves forward, Shift+Tab backward, with wraparound.
- `on_focus(w, focused)` is called on the old and new widget.
- Focus changes animate border/background colors over 220 ms.
- Focus is trapped inside a modal.
- When the focused widget is hidden or destroyed, the next frame picks the
  first focusable widget in the active scope.

## Bracketed paste

Terminals send pasted text between `CSI 200~` and `CSI 201~`. felpa:

- Emits each pasted code point as `FP_KEY_CHAR` with `FP_MOD_PASTE`.
- Normalizes CR and CRLF to `\n`.
- Drops other control bytes and stray escapes inside the paste.
- Does not interpret escape sequences inside the paste as keys.
- Leaves text after the end marker to be parsed normally.

Inputs insert pasted characters (the input handler accepts `FP_MOD_PASTE`).
Text areas do the same. A custom widget can distinguish pasted characters if
it wants to handle multi-line paste specially.

## The input parser

The parser is incremental and keeps partial sequences between reads.

Supported:

| Input | Decoded as |
|---|---|
| UTF-8 text | `FP_KEY_CHAR` with the code point |
| `\r`, `\n` | `FP_KEY_ENTER` |
| `\t` | `FP_KEY_TAB` |
| `\x7f`, `\x08` | `FP_KEY_BACKSPACE` |
| `\x01`..`\x1a` | Ctrl+letter (lowercase) |
| `\x00` | Ctrl+Space |
| `ESC [ A/B/C/D` | Up/Down/Right/Left |
| `ESC [ H/F` | Home/End |
| `ESC [ Z` | BackTab |
| `ESC [ 1~`, `7~` | Home |
| `ESC [ 4~`, `8~` | End |
| `ESC [ 2~` | Insert |
| `ESC [ 3~` | Delete |
| `ESC [ 5~`, `6~` | Page Up/Down |
| `ESC [ 11~`..`24~` | Function keys |
| `ESC O P/Q/R/S` | F1..F4 |
| `ESC O A/B/C/D/H/F` | Arrows and Home/End |
| `ESC [ <b;x;yM/m` | SGR mouse |
| `ESC [ 200~` / `201~` | Bracketed paste markers |
| `ESC [ I` / `O` | Terminal focus gained/lost |
| `ESC [ code ; mods u` | Kitty keyboard protocol |
| `ESC` + key | Alt+key |
| `ESC` alone | Escape, after an idle flush |

Partial reads are buffered. A lone ESC is held until the platform read times
out (about 50 ms in the interactive loop) and then emitted as Escape. If more
bytes arrive, the sequence is parsed normally. Unknown CSI sequences are
consumed without emitting an event. A garbage sequence longer than 32 bytes is
dropped.

The parser buffer is 512 bytes. If it fills with undecodable bytes, it is
reset. Fuzzing the parser is part of the test suite.

## Terminal feature sequences

On entry the app writes:

```
CSI ?1049h     alternate screen
CSI ?25l       hide cursor
CSI 2J         clear screen
CSI ?1000h     mouse clicks
CSI ?1003h     mouse motion
CSI ?1006h     SGR mouse encoding
CSI ?2004h     bracketed paste
CSI ?1004h     focus reports
CSI >1u        kitty keyboard protocol flags
```

Around every presented frame it wraps the diff in:

```
CSI ?2026h     begin synchronized output
... diff ...
CSI ?2026l     end synchronized output
```

On exit it reverses the feature sequences, leaves the alternate screen, and
restores the cursor. If a terminal does not understand a sequence, it ignores
it.

## Headless events

Headless apps do not parse bytes. Inject decoded events:

```c
fp_app *app = fp_app_new_headless(40, 10);
fp_widget *button = fp_button_new(fp_app_root(app), "Press");
int clicks = 0;
/* ... callback increments clicks ... */

fp_event enter = fp_ev_key(FP_KEY_ENTER, 0, 0);
fp_app_step(app, 16, &enter);         // button is focused automatically
assert(clicks == 1);

fp_event tab = fp_ev_key(FP_KEY_TAB, 0, 0);
fp_app_step(app, 16, &tab);
```

A no-op event (`fp_event){0}`) is useful to advance a frame without input.

## Event handling checklist

- Use `ev->type` before reading fields.
- Check modifiers explicitly; `FP_MOD_PASTE` is not Ctrl.
- Return `true` from `on_key` only when you actually handled the key.
- Do not assume a fixed frame rate; use `dt_ms` and timers.
- Do not mutate the widget tree from `on_draw`; draw only.
- Keep click handlers idempotent; releases are also delivered.
- Remember that `on_mouse` sees motion even when `ev->pressed == 0`.
- For global shortcuts, prefer `fp_app_on_key` over duplicating checks in
  every widget.
- Ctrl+Q and Ctrl+C are special; consume them in the global hook if you need
  custom shutdown behavior.
