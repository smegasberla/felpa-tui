# felpa documentation

felpa is a reactive, animated terminal UI framework written in portable C11.
It gives you a retained widget tree, a flex-style layout engine, reactive
signals, a frame-based animation system, Unicode-aware cell rendering, and a
single input pipeline that works on POSIX terminals and the Windows console.
There are no third-party dependencies.

- Version: **1.1.0**
- Language: C11 (the public header is C++ compatible)
- License: MIT
- Unicode width tables: **15.1.0**
- Library type: static (`libfelpa.a`)

## Documentation map

The numeric prefix is the recommended reading order. Each guide is
self-contained, so you can jump straight to the topic you need.

| Document | Read it when you want to... |
|---|---|
| [Getting started](01-getting-started.md) | Install the library and build your first app |
| [Build and install](02-build-and-install.md) | Use Make, CMake, pkg-config, Conan or vcpkg; cross-compile; install/uninstall |
| [Architecture](03-architecture.md) | Understand the module layout, event loop, ownership, and threading model |
| [Reactive state](04-reactive.md) | Use signals, effects, computed values, batching, and scopes |
| [Animation](05-animation.md) | Use easing, tweens, springs, timelines, and fades |
| [Layout](06-layout.md) | Understand sizing, flex rules, alignment, scrolling, and absolute positioning |
| [Widgets](07-widgets.md) | Use every built-in widget and write custom ones |
| [Events and input](08-events.md) | Handle keys, mouse, focus, paste, and routing |
| [Rendering](09-rendering.md) | Draw on a canvas, work with colors, themes, Unicode, and the diff renderer |
| [Application](10-application.md) | Use the app lifecycle, layers, modals, toasts, timers, and the post queue |
| [Platforms](11-platforms.md) | Understand POSIX, Windows, Android, and iOS details |
| [API reference](12-api-reference.md) | Look up a function, type, field, or enum |
| [Examples](13-examples.md) | Walk through the bundled demo, editor, and OpenCode-style UI |
| [Testing](14-testing.md) | Run unit, snapshot, sanitizer, end-to-end, and fuzz tests |
| [Cookbook](15-cookbook.md) | Copy working patterns for common UI tasks |

If you are new to felpa, read **Getting started**, then **Architecture**, then
**Reactive state**, **Layout**, and **Widgets**. The API reference is a lookup
table, not a tutorial.

## Features at a glance

- **Reactive state.** A signal read inside an effect subscribes the effect.
  Effects re-run automatically, dependency sets are rebuilt on every run, and
  writes can be batched. Computed signals are derived values.
- **Animation as data.** A tween writes into a plain `double` or `fp_color`
  field each frame. Springs and timelines share the same clock. The event loop
  runs at roughly 60 fps only while something animates and sleeps otherwise.
- **Widgets.** Box containers (row/column flex), labels with optional word
  wrap, buttons, single-line inputs, lists, checkboxes, sub-cell progress
  bars, spinners, tabs, tables, multi-line text areas, custom widgets, and
  braille data widgets (sparkline, gauge, multi-series chart). The `files`
  example is a complete file manager built on the custom-widget path.
- **Visual skin.** Theme-derived gradient backgrounds, gradient borders, drop
  shadows and a focus glow, per widget; a 2x4-dot braille plotting surface
  underneath the data widgets.
- **Input.** UTF-8 text, modifiers, function keys, SGR mouse reports, wheel,
  bracketed paste, terminal focus reports, Tab focus cycling, hover, drag,
  and a global key hook.
- **Rendering.** Double-buffered cell grid, minimal ANSI diff, synchronized
  output, truecolor with automatic 256-color and 16-color fallback, wide
  characters, one combining mark per cell, and per-widget opacity.
- **Layers.** A full-screen overlay layer, modal focus trapping with
  background dimming, and transient toast notifications.
- **Headless mode.** Drive the UI without a terminal, inspect cells, or dump
  the frame as text. This is how the tests and snapshot suite work.
- **Small dependency surface.** C11 plus `libm` and pthreads on POSIX. Windows
  uses the console API. iOS uses a host-supplied surface.

## Platform support

| Platform | Backend | Status |
|---|---|---|
| Linux (glibc, musl) | `src/platform/posix.c` | Built and tested at runtime: unit tests, ASan/UBSan, pty end-to-end |
| macOS (Intel, Apple Silicon) | `src/platform/posix.c` | Cross-compiled and CI-run on macOS |
| FreeBSD, NetBSD, OpenBSD | `src/platform/posix.c` | Cross-compiled; FreeBSD CI runs the unit tests |
| Windows x64/ARM64 | `src/platform/win32.c` | Cross-compiled and CI-run on Windows |
| Android | `src/platform/posix.c` | Compiled in CI with the NDK; runs in VT100-capable terminal apps |
| iOS | `src/platform/ios.c` + `felpa_ios.h` | Core compiled with the iPhoneOS SDK; host supplies the surface |

The project was developed on Linux. Windows, macOS, BSD, Android, and iOS
builds are verified in CI and by cross-compilation, not by running the
examples on every system. Run the test suite on your target before shipping.

## Quick start

```c
#include "felpa/felpa.h"

int main(void) {
    fp_app *app = fp_app_new();
    fp_label_new(fp_app_root(app), "Hello, terminal!");
    int rc = fp_app_run(app);   /* Ctrl+Q quits */
    fp_app_free(app);
    return rc;
}
```

Build against an installed library:

```sh
cc -std=c11 app.c $(pkg-config --cflags --libs felpa) -o app
./app
```

Or build from a source checkout:

```sh
make
cc -std=c11 -Iinclude app.c build/libfelpa.a -lm -lpthread -o app
```

See [Build and install](02-build-and-install.md) for CMake targets, the install
scripts, static linking, and cross-compilation.

## Documentation conventions

- `fp_` is the public prefix. Symbols starting with `fp__` or declared in
  `src/internal.h` are implementation details and may change between minor
  releases.
- Code examples are C11. If you compile them as C++, wrap user callbacks with
  `extern "C"` where the header requires function pointers; the API itself is
  already inside `extern "C"`.
- Sizes and coordinates are in terminal cells. `x` grows right, `y` grows down.
- `fp_color` has a `set` byte. `set == 0` means "not specified"; it is not the
  same as black.
- Unless stated otherwise, all signals, effects, tweens, timers, and widget
  operations must run on the UI thread.
- Memory ownership is explicit; see the table in
  [Architecture: Ownership](03-architecture.md#ownership-and-lifetimes).

## Repository layout

```
include/felpa/felpa.h       public API
include/felpa/felpa_ios.h   iOS embedding API
src/core/reactive.c         signals, effects, computed values, batching, scopes
src/core/anim.c             easing, tweens, springs, timelines
src/core/input.c            byte stream -> key/mouse/focus/paste events
src/core/render.c           cell buffer, canvas, ANSI diff, color fallback
src/core/widget.c           widget tree, flex layout, drawing, focus, hit testing
src/core/widgets_ext.c      tabs, table, text area
src/core/app.c              event loop, layers, modals, toasts, timers, post queue
src/core/{text,util,ext}.c  text wrapping, colors, themes, setters, keyed sync
src/platform/posix.c        termios, poll, SIGWINCH, TIOCGWINSZ
src/platform/win32.c        console records translated to VT input sequences
src/platform/ios.c          callback output, pipe input, host-provided size
examples/                   hello, demo dashboard, OpenCode-style UI, editor
tests/                      unit, snapshot, iOS, pty end-to-end, fuzz
tools/gen_width.py          regenerates the Unicode width tables
packaging/                  CMake package config, pkg-config, vcpkg port
scripts/                    install/uninstall for POSIX and Windows
```

## Getting help

- Read the guide for the subsystem you are using.
- Search the API reference for the exact symbol.
- Run the headless tests (`make test`) after changing the framework.
- Use the pty driver in `tests/pty_drive.py` to reproduce terminal behavior.
