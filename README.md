# felpa

A reactive, animated terminal UI framework in portable C11, with no dependencies.

- **Reactive**: signals, effects with automatic dependency tracking, computed values, batching.
- **Animated**: tweens for numbers, colors and signals; 7 easing curves (including overshoot and elastic); fades via widget `alpha`.
- **Widgets**: box (flex row/column), label, button, input, list, checkbox, progress bar (sub-cell precision), spinner, custom.
- **Input**: keyboard (UTF-8, modifiers, F-keys), mouse (click, wheel), Tab focus cycling, global key hook.
- **Rendering**: double-buffered cell grid, minimal ANSI diff, truecolor with automatic 256-color fallback, wide-character aware, synchronized output (no tearing).
- **Themes**: built-in dark and light themes; switching a theme animates every widget to its new colors.
- **Headless mode**: drive the UI without a terminal, read cells or dump text. Useful for tests and for embedding (e.g. iOS views).

## Platforms

| Platform | Backend | Status |
|---|---|---|
| Linux (glibc, musl) | `posix.c` | Built and tested at runtime (unit tests, ASan/UBSan, end-to-end in a pseudo-terminal) |
| macOS (Intel, Apple Silicon) | `posix.c` | Compiled and linked (cross-compiled); CI job runs unit tests |
| FreeBSD, NetBSD, OpenBSD | `posix.c` | Compiled and linked (cross-compiled); FreeBSD CI job runs unit tests |
| Windows (x64, ARM64) | `win32.c` | Compiled and linked (cross-compiled); CI job runs unit tests on Windows |
| Android | `posix.c` (Termux / NDK terminals) | Compiled in CI with the NDK; runs in any terminal app that supports the VT100 subset |
| iOS | `posix.c` (iSH-style terminals) + headless core | Core compiled in CI with the iPhoneOS SDK. No native UIKit surface yet |

Testing caveat: this was developed on Linux. The Windows, macOS, BSD, Android and iOS builds were verified by cross-compilation (zig) and in CI, not by running the program on those systems. Please run `make test` or the CI matrix on your target before shipping.

## Build

```sh
make            # library + demo          (Linux, macOS, BSDs, Termux)
make test       # unit tests (headless)
make asan       # tests under AddressSanitizer + UBSan
./build/demo    # showcase dashboard
```

CMake (any platform, including Windows/MSVC):

```sh
cmake -S . -B build && cmake --build build && ctest --test-dir build
```

Android (NDK): `cmake -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -S . -B build-android`

iOS: `cmake -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos -S . -B build-ios`

## Quick start

```c
#include "felpa/felpa.h"
#include <stdio.h>

static fp_signal *count;
static fp_widget *label;

static void show(void *ctx) {
    (void)ctx;
    char buf[64];
    snprintf(buf, sizeof buf, "count: %d", (int)fp_signal_get(count));
    fp_label_set(label, buf);                 /* re-runs when count changes */
}
static void inc(fp_widget *w) { (void)w; fp_signal_set(count, fp_signal_get(count) + 1); }

int main(void) {
    fp_app *app = fp_app_new();
    fp_widget *root = fp_app_root(app);
    count = fp_signal_new(0);
    label = fp_label_new(root, "");
    fp_button_new(root, " + ")->on_action = inc;
    fp_effect *e = fp_effect_new(show, NULL);
    int rc = fp_app_run(app);                 /* Ctrl+Q quits */
    fp_effect_free(e);
    fp_signal_free(count);
    fp_app_free(app);
    return rc;
}
```

See `examples/hello.c` and `examples/demo.c`.

## Design

```
include/felpa/felpa.h   public API (single header)
src/core/reactive.c       signals, effects, computed, batching
src/core/anim.c           easing, tweens (double / color / signal)
src/core/input.c          byte stream -> key/mouse events (shared by all platforms)
src/core/render.c         cell buffer, canvas, clipping, alpha blending, ANSI diff
src/core/widget.c         widget tree, flex layout, widget kinds, focus, hit testing
src/core/app.c            event loop, frame pacing, timers, themes, headless mode
src/platform/posix.c      termios, poll, SIGWINCH, TIOCGWINSZ
src/platform/win32.c      console API; translates records into the same VT sequences
```

Key ideas:

- **One input parser everywhere.** Windows console records are converted into the same VT byte sequences that POSIX terminals send, so input handling is tested once.
- **Animation is data, not threads.** A tween writes into a plain field each frame. The loop runs at about 60 fps only while something animates, and blocks on input otherwise.
- **Reactive UI.** Widgets are updated by effects you write, for example `fp_label_set` inside an effect that reads signals. A signal write marks the frame dirty; only changed cells are sent to the terminal.

## Tests

- `tests/test_felpa.c`: 39 tests, 112k checks: signal graph semantics, easing and tween completion, UTF-8 and width, input parsing (including split reads and a fuzz run), wide-cell handling, diff output, flex layout, focus, mouse, lists, timers, theme transitions, and a stress run.
- `tests/e2e_demo.py`: drives the real demo in a pseudo-terminal with the `pyte` emulator and checks screen contents, animation, theme switching, terminal restoration and exit code. Requires `pip install pyte pillow`. `tests/screenshot.py` renders the emulated screen to PNG.

## Known limitations

- Single-threaded. Signals, effects and tweens must be used from the UI thread.
- Text layout is single-line per row, with `\n` for line breaks. No automatic word wrap yet.
- Widgets are laid out by flex rules only. There is no absolute positioning or z-order beyond sibling order.
- Combining characters and emoji sequences (ZWJ) are approximated by per-code-point width.
- iOS has no native surface. Use the headless API to render into your own view.
