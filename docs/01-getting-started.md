# Getting started

This guide takes you from a checkout to a running felpa application in a few
minutes. It covers the toolchain, the three supported build paths, your first
app, linking, and the most common first-run problems.

## Requirements

| Requirement | Notes |
|---|---|
| C11 compiler | GCC, Clang, MSVC, or a cross-compiler |
| POSIX runtime | Linux, macOS, or a BSD; `libm` and pthreads |
| Windows | Windows 10 1703+ with Windows Terminal or VT-capable conhost |
| CMake 3.13+ | Optional but recommended |
| GNU Make | Optional, for the `Makefile` workflow |
| Python 3 + `pyte` + `pillow` | Only for the pty end-to-end and screenshot tests |

The library itself has no third-party dependencies. The public header uses
only `<stddef.h>`, `<stdint.h>`, and `<stdbool.h>`.

## Get the source

```sh
git clone git@github.com:smegasberla/felpa-tui.git
cd felpa-tui
```

## Build the library and examples

With Make (Linux, macOS, BSD, Termux):

```sh
make
```

This produces:

```
build/libfelpa.a    static library
build/demo          showcase dashboard
build/opencode      OpenCode-style UI demo
build/felpa         small C/C++ editor
```

Run the demo:

```sh
./build/demo
```

With CMake (all platforms, including Windows/MSVC):

```sh
cmake -S . -B build
cmake --build build
```

The executables are in `build/` (multi-config generators may put them in
`build/Release/` or `build/Debug/`).

Run the tests:

```sh
make test
# or
ctest --test-dir build --output-on-failure
```

## Install the library

The easiest path uses the install script:

```sh
./scripts/install.sh                  # installs to /usr/local
./scripts/install.sh --prefix "$HOME/.local"
```

To uninstall later:

```sh
./scripts/uninstall.sh --prefix "$HOME/.local"
```

See [Build and install](02-build-and-install.md) for every option and for manual
CMake, Make, pkg-config, Conan, and vcpkg workflows.

## Your first application

Create `hello.c`:

```c
#include "felpa/felpa.h"

int main(void) {
    fp_app *app = fp_app_new();
    if (!app) return 1;

    fp_widget *root = fp_app_root(app);

    /* Root is a full-screen column box. */
    fp_widget *title = fp_label_new(root, "Hello, felpa!");
    title->as.label.align = FP_TEXT_CENTER;
    title->grow = 1;                       /* consume the remaining height */

    int rc = fp_app_run(app);              /* Ctrl+Q also quits */
    fp_app_free(app);
    return rc;
}
```

A complete version with a reactive counter and two buttons is:

```c
#include "felpa/felpa.h"
#include <stdio.h>

static fp_signal *count;
static fp_widget *label;

static void render_count(void *ctx) {
    (void)ctx;
    char buf[64];
    snprintf(buf, sizeof buf, "count: %d", (int)fp_signal_get(count));
    fp_label_set(label, buf);
}

static void increment(fp_widget *w) {
    (void)w;
    fp_signal_set(count, fp_signal_get(count) + 1);
}

static void decrement(fp_widget *w) {
    (void)w;
    fp_signal_set(count, fp_signal_get(count) - 1);
}

int main(void) {
    fp_app *app = fp_app_new();
    if (!app) return 1;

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

    fp_button_new(row, " - ")->on_action = decrement;
    fp_button_new(row, " + ")->on_action = increment;

    fp_effect *effect = fp_effect_new(render_count, NULL);

    int rc = fp_app_run(app);              /* blocks until Ctrl+Q */

    fp_effect_free(effect);
    fp_signal_free(count);
    fp_app_free(app);
    return rc;
}
```

What happens:

1. `fp_app_new()` queries the terminal size, selects the dark theme, and
   creates a root column box plus an overlay layer.
2. Widgets are appended to the root (and to each other) as they are created.
3. `fp_effect_new(render_count, NULL)` runs immediately. It reads `count`, so
   the effect subscribes to that signal. It calls `fp_label_set`, which copies
   the formatted string into the label.
4. Clicking `+` (or focusing it and pressing Enter/Space) calls `increment`.
   `fp_signal_set` marks the frame dirty and re-runs every subscribed effect.
   The label text is replaced and the next frame shows the new value.
5. `fp_app_run` performs terminal setup, runs the loop, and restores the
   terminal on exit.

Ctrl+Q and Ctrl+C quit by default. A global key hook can intercept them, which
is how the editor asks before discarding unsaved changes.

## Compile and link

### Against an installed library

CMake:

```cmake
cmake_minimum_required(VERSION 3.13)
project(hello C)

find_package(felpa 1.1 CONFIG REQUIRED)
add_executable(hello hello.c)
target_link_libraries(hello PRIVATE felpa::felpa)
```

`felpa::felpa` brings the include directory and the platform libraries
(`m` and Threads on POSIX).

pkg-config:

```sh
cc -std=c11 hello.c $(pkg-config --cflags --libs felpa) -o hello
```

Manual flags (POSIX):

```sh
cc -std=c11 hello.c -I"$PREFIX/include" -L"$PREFIX/lib" -lfelpa -lm -lpthread -o hello
```

On Windows with MSVC, link the static library and do not add `m` or pthreads:

```bat
cl /std:c11 /I "%PREFIX%\include" hello.c felpa.lib
```

### Against a source checkout

Build the static library first, then link it:

```sh
make
cc -std=c11 -Iinclude hello.c build/libfelpa.a -lm -lpthread -o hello
```

Or compile the sources directly:

```sh
cc -std=c11 -Iinclude hello.c src/core/*.c src/platform/posix.c -lm -lpthread -o hello
```

On Windows, replace `src/platform/posix.c` with `src/platform/win32.c` and
drop `-lm -lpthread`. On iOS, use `src/platform/ios.c`.

### With CMake `add_subdirectory`

```cmake
add_subdirectory(path/to/felpa-tui)
add_executable(hello hello.c)
target_link_libraries(hello PRIVATE felpa)
```

The in-tree target is `felpa`; the installed target is `felpa::felpa`.

## Run and interact

```sh
./hello
```

| Key | Action |
|---|---|
| Tab / Shift+Tab | Move focus between focusable widgets |
| Enter / Space | Activate a focused button or checkbox |
| Arrow keys | Navigate lists, tables, inputs, and text areas |
| Mouse | Click buttons/lists/tables; wheel scrolls |
| Ctrl+Q, Ctrl+C | Quit (unless a global key hook consumes it) |

If stdout or stdin is not a TTY, `fp_app_run` returns `-1` without changing
the terminal. Use headless mode for tests and embeddings.

## Headless first frame

Headless mode does not touch the terminal. You supply the size and advance the
clock yourself:

```c
#include "felpa/felpa.h"
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    fp_app *app = fp_app_new_headless(40, 6);
    fp_widget *root = fp_app_root(app);
    fp_widget *box = fp_box_new(root);
    fp_widget_set_border(box, FP_BORDER_ROUNDED, FP_NOCOLOR);
    box->grow = 1;
    fp_label_new(box, "headless frame");
    fp_button_new(box, "OK");

    fp_app_step(app, 16, NULL);            /* lay out, draw, no terminal output */
    char *text = fp_app_dump_text(app);
    fputs(text, stdout);
    free(text);

    fp_app_free(app);
    return 0;
}
```

`fp_app_dump_text` trims trailing spaces and returns a malloc'd string with
`\n` between rows. `fp_app_cell(app, x, y, &style)` returns the character and
style of a cell from the last rendered frame, which is how the tests verify
colors and cursor placement.

## Common first-run problems

| Symptom | Cause and fix |
|---|---|
| `fp_app_run` returns `-1` | stdin/stdout is not a TTY, or terminal setup failed. Run in a real terminal; use headless mode in tests. |
| Nothing appears | Stdin was redirected. The POSIX backend requires both stdin and stdout to be terminals. |
| Colors are wrong or dull | The app auto-detects color depth. Force it with `fp_app_set_color_depth(app, 2)` (truecolor), `1` (256), or `0` (16). |
| Mouse does not work | The terminal must support SGR mouse reporting. Most modern terminals do; some minimal consoles do not. |
| Missing box-drawing/braille glyphs | The terminal font lacks Unicode 15.1 coverage. Use a font such as JetBrains Mono, Cascadia Code, or Iosevka. |
| Windows input behaves oddly | Windows Terminal is recommended. `conhost` requires Windows 10 1703+ and VT processing, which felpa enables. |
| Linker errors about `pow`, `sin`, `cbrt` | Add `-lm` (POSIX) or link the math library as your toolchain requires. |
| Linker errors about `pthread_*` | Add `-lpthread` or link `Threads::Threads`. CMake and pkg-config do this for you. |

## Next steps

- [Architecture](03-architecture.md) explains how a frame is produced and where
  each subsystem lives.
- [Reactive state](04-reactive.md) covers effects, computed values, batching, and
  scopes in detail.
- [Layout](06-layout.md) is the reference for `grow`, `shrink`, `align`, padding,
  borders, scrolling, and absolute positioning.
- [Widgets](07-widgets.md) documents every widget and its callbacks.
- [Cookbook](15-cookbook.md) has complete patterns you can copy.
