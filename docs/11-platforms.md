# Platforms

felpa has three platform backends and a shared core. The POSIX backend covers
Linux, macOS, the BSDs, Android terminals, and iOS terminals such as iSH. The
Windows backend translates Win32 console records into VT input sequences. The
iOS backend lets a host app supply the terminal surface.

All backends implement the same internal interface declared in
`src/internal.h`.

## Platform interface

| Function | Purpose |
|---|---|
| `fp__plat_init` | Enter raw mode / alternate screen; return 0 on success |
| `fp__plat_shutdown` | Restore the terminal |
| `fp__plat_size` | Report columns and rows |
| `fp__plat_write` | Write bytes |
| `fp__plat_read` | Wait up to `timeout_ms` and read bytes |
| `fp__plat_take_resize` | Return 1 once after a resize |
| `fp__plat_now_ms` | Monotonic milliseconds |
| `fp__plat_is_tty` | Whether a terminal is usable |
| `fp__plat_truecolor` | Whether the surface supports 24-bit color |
| `fp__plat_lock` / `unlock` | Protect the post queue |
| `fp__plat_wake` | Wake a blocked read |
| `fp__plat_feature` | Write a terminal feature sequence |

Input bytes must follow the VT sequences understood by
`src/core/input.c` (UTF-8, CSI/SS3, SGR mouse, bracketed paste, focus, kitty
keys).

## POSIX (Linux, macOS, BSDs, Android terminals, iSH)

Source: `src/platform/posix.c`.

### Requirements

- `stdin` and `stdout` must both be terminals (`isatty`).
- A VT100-compatible terminal with cursor addressing, SGR colors, and an
  alternate screen.
- `libm` and pthreads.

`fp_app_run` returns `-1` without modifying the terminal if either descriptor
is not a TTY or if `tcgetattr`/`tcsetattr` fails.

### Terminal setup

- Saves termios.
- Disables `IGNBRK`, `BRKINT`, `PARMRK`, `ISTRIP`, `INLCR`, `IGNCR`, `ICRNL`,
  and `IXON` on input.
- Disables output post-processing (`OPOST`).
- Disables `ECHO`, `ECHONL`, `ICANON`, `ISIG`, and `IEXTEN`.
- Sets 8-bit characters, no parity.
- `VMIN = 0`, `VTIME = 0`; waits are done with `poll`.

Signals:

- `SIGWINCH` sets a resize flag without `SA_RESTART`, so `poll` wakes.
- `SIGTERM`, `SIGHUP`, and `SIGQUIT` restore the terminal and re-raise with
  the default action.

Output:

- Enters the alternate screen, hides the cursor, clears the screen.
- Enables mouse, paste, focus, and kitty keyboard flags.
- Writes framed diffs.

Wake-up:

- A self-pipe lets another thread wake `poll` for posted work.

Size:

- `TIOCGWINSZ` on stdout.
- Falls back to `COLUMNS` and `LINES`.
- Falls back to 80x24.

Time:

- `clock_gettime(CLOCK_MONOTONIC)`.

Truecolor detection:

- `COLORTERM` containing `truecolor` or `24bit` -> truecolor.
- `TERM_PROGRAM=Apple_Terminal` -> 256 colors.
- `TERM` missing, `linux`, or `vt100` -> 256 colors.
- Otherwise truecolor is assumed.

On Linux, `_DEFAULT_SOURCE` is defined internally so `sigaction` and
`clock_gettime` are available under strict C11. BSDs and Apple expose them by
default.

### Android

Use the POSIX backend. Build with the NDK toolchain; no additional source is
needed. Android apps need a VT100-capable terminal view or an HTML/terminal
surface that understands the emitted ANSI. Termux is a straightforward
runtime.

## Windows

Source: `src/platform/win32.c`.

### Requirements

- Windows 10 1703 or newer for console VT processing, or Windows Terminal.
- A console (stdin and stdout handles with console modes).
- UTF-8 code page (felpa sets it).

`fp_app_run` returns `-1` if the handles are invalid or console modes cannot be
read or set.

### Setup

- Reads and saves console input and output modes.
- Input mode: `ENABLE_WINDOW_INPUT | ENABLE_MOUSE_INPUT |
  ENABLE_EXTENDED_FLAGS` (no line editing, no Ctrl+C signal).
- Output mode: adds `ENABLE_VIRTUAL_TERMINAL_PROCESSING` and
  `DISABLE_NEWLINE_AUTO_RETURN`.
- Sets the input and output code pages to UTF-8.
- Enters the alternate screen and hides the cursor using the same ANSI
  sequences as POSIX.

### Input translation

Windows console records become the VT byte sequences the shared parser
expects:

- Arrow keys, Home/End, Page Up/Down, Insert/Delete -> CSI sequences.
- F1..F12 -> SS3 or CSI function-key sequences.
- Enter -> `\r`; Backspace -> `0x7f`; Escape -> `ESC`.
- Tab -> `\t`; Shift+Tab -> `ESC [ Z`.
- Ctrl+letter -> the corresponding control byte, normalized by the parser to
  lowercase + Ctrl.
- Alt+key -> `ESC` followed by the key.
- UTF-16 surrogate pairs -> UTF-8 code points.
- Mouse presses/releases -> SGR mouse sequences.
- Wheel -> SGR wheel sequences.
- Window buffer size events -> resize flag.

Limitations:

- Hover motion is ignored. Click, release, drag events that Windows reports
  as presses are translated; `MOUSE_MOVED` records are dropped.
- Kitty keyboard protocol is not used; Windows provides its own modifier
  records.
- `conhost` needs VT processing support (Windows 10 1703+). Windows Terminal
  is recommended.
- The post queue uses a spin lock and the loop polls; there is no self-pipe
  wake-up.

### Size and time

- Size comes from the console screen buffer window rectangle.
- Time uses `QueryPerformanceCounter` / `QueryPerformanceFrequency`.
- Truecolor is assumed available.

## iOS

Source: `src/platform/ios.c`; public host API in `include/felpa/felpa_ios.h`.

iOS has no pty. The host app supplies a terminal surface:

```c
typedef void (*fp_ios_output_fn)(const char *bytes, size_t n, void *ctx);

void fp_ios_set_output(fp_ios_output_fn fn, void *ctx);
void fp_ios_set_size(int cols, int rows);
int  fp_ios_input(const uint8_t *bytes, size_t n);
void fp_ios_close(void);
```

### Host contract

1. Set an output callback **before** `fp_app_run`. The callback receives raw
   ANSI bytes from the renderer. It should be quick and non-blocking.
2. Set the surface size in cells initially and on every layout change. It is
   thread-safe and wakes the loop.
3. Forward input as raw VT bytes: UTF-8 text, control keys, `ESC` sequences,
   bracketed paste markers, and SGR mouse reports. `fp_ios_input` is
   thread-safe and writes to a non-blocking pipe.
4. Call `fp_ios_close` when the surface goes away. The read side sees EOF and
   `fp_app_run` returns after drawing pending frames.
5. Render the captured bytes. You can feed them to a terminal emulator view,
   a `UILabel` with attributed text after parsing, or your own renderer. If you
   do not want cursor/alternate-screen escapes, filter them.

`fp__plat_init` fails if no output callback is set. `fp_app_run` then returns
`-1`.

### Minimal host skeleton

```objc
#include "felpa/felpa_ios.h"
#include "felpa/felpa.h"

static void output(const char *bytes, size_t n, void *ctx) {
    TerminalView *view = (__bridge TerminalView *)ctx;
    [view feedBytes:bytes length:n];      // must not block
}

- (void)startFelpa {
    fp_ios_set_output(output, (__bridge void *)self.terminalView);
    fp_ios_set_size(self.terminalView.cols, self.terminalView.rows);

    fp_app *app = fp_app_new();
    fp_label_new(fp_app_root(app), "Hello from iOS");
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        int rc = fp_app_run(app);          // blocks this thread
        (void)rc;
        fp_app_free(app);
    });
}

- (void)onTerminalSizeChanged:(int)cols rows:(int)rows {
    fp_ios_set_size(cols, rows);
}

- (void)onTerminalInput:(const uint8_t *)bytes length:(size_t)n {
    fp_ios_input(bytes, n);
}

- (void)onTerminalClosed {
    fp_ios_close();
}
```

The backend still emits the alternate-screen and cursor sequences; a host
surface that does not use an alternate screen can ignore or filter them.

### iOS caveats

- No native UIKit view is provided; you own the surface.
- The input byte stream must follow the VT sequences the parser understands.
  If your surface has a key model rather than raw bytes, translate keys to the
  matching sequences.
- `fp_ios_set_size` ignores non-positive sizes.
- Only one input pipe and one output callback exist, matching the one-app
  assumption.
- The core is single-threaded; run the app loop on a dedicated thread and
  marshal all UI mutations to it. `fp_app_post` is the safe bridge.

## macOS

Use the POSIX backend. Terminal.app reports 256 colors; iTerm2, WezTerm,
Kitty, Alacritty, and Ghostty generally report truecolor via `COLORTERM` or
support it by default. The code compiles with Clang and the default SDK.

## BSDs

Use the POSIX backend. The FreeBSD CI job compiles and runs the unit tests
with `cc -std=c11 -Iinclude -Isrc tests/... src/core/*.c
src/platform/posix.c -lm -lpthread`.

## Terminal capability matrix

| Capability | Needed for | Fallback |
|---|---|---|
| Cursor addressing (`CSI H`) | Everything | Required |
| SGR colors | Colors | 16-color fallback |
| Alternate screen (`?1049`) | Clean entry/exit | Terminal ignores it |
| Mouse SGR (`?1006`) | Mouse | No mouse events |
| Bracketed paste (`?2004`) | Safe paste | Characters arrive normally |
| Focus reports (`?1004`) | Focus events (redraw only) | No focus events |
| Kitty keyboard (`CSI >1u`) | Distinguishable modifiers | Plain VT sequences |
| Synchronized output (`?2026`) | Tear-free frames | Terminal ignores it |
| Unicode 15.1 font coverage | Box drawing, braille, blocks | Missing glyphs |

Terminals that ignore unknown sequences still work; you lose only the
corresponding feature.

## Porting to a new platform

Implement the functions in `src/internal.h` in a new file under
`src/platform/`:

```c
int    fp__plat_init(void);
void   fp__plat_shutdown(void);
int    fp__plat_size(int *w, int *h);
int    fp__plat_write(const char *s, size_t n);
int    fp__plat_read(uint8_t *buf, size_t cap, int timeout_ms);
int    fp__plat_take_resize(void);
double fp__plat_now_ms(void);
int    fp__plat_is_tty(void);
int    fp__plat_truecolor(void);
void   fp__plat_lock(void);
void   fp__plat_unlock(void);
void   fp__plat_wake(void);
void   fp__plat_feature(const char *seq);
```

Guidelines:

- `fp__plat_read` must return `> 0` for bytes, `0` for timeout, and `< 0` for
  EOF or fatal error.
- `fp__plat_size` should report the drawable cell size and return 0 on
  success.
- `fp__plat_write` must write all bytes or return -1.
- `fp__plat_take_resize` must return 1 at most once per resize.
- Convert input to the VT sequences the shared parser knows, or provide
  events through `fp__plat_read` as if they were bytes.
- Add the file to `CMakeLists.txt` (select it for your platform) and to the
  Makefile's `PLAT_SRC` logic if you use Make.
- Keep UI-thread assumptions: only the post queue and input pipe may be
  touched from other threads.

## Platform limitations

- POSIX requires a TTY; redirected stdin does not work.
- Windows conhost may lack true hover motion and some modifier distinctions.
- iOS requires a host surface and raw VT input.
- Android requires a terminal emulator with VT100 support.
- No platform provides font fallback, grapheme clustering, bidi text, or
  image protocols.
- The project is tested at runtime on Linux; other platforms are covered by
  cross-compilation and CI. Run the tests on your target before shipping.
