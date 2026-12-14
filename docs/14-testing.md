# Testing

felpa has unit tests, extension tests, golden snapshots, an iOS backend test,
a sanitizer run, a fuzz driver, and end-to-end tests that drive a real
binary in a pseudo-terminal.

## Quick commands

```sh
make test        # unit + extension + snapshot + iOS backend
make asan        # rebuild the two main suites with ASan/UBSan and run them
make bench       # headless benchmark
make fuzz        # input-parser fuzz driver (200k iterations)
```

CMake:

```sh
cmake -S . -B build -DFELPA_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

CTest names:

| Name | Executable | Purpose |
|---|---|---|
| `unit` | `test_felpa` | Core semantics |
| `ext` | `test_ext` | Layout extensions, layers, advanced widgets, threads |
| `snapshot` | `test_snapshot` | Golden text frames |
| `ios` | `test_ios` | iOS backend on a POSIX host |

## Unit tests (`tests/test_felpa.c`)

39 tests, about 112k checks. Coverage includes:

- Signal graph semantics, batching, deduplication, dynamic dependencies.
- Computed values and freeing subscribed signals.
- Easing endpoints, double/color/signal tweens, replacement and cancellation.
- Color interpolation.
- UTF-8 decoding/encoding and display width.
- Input parsing: control keys, sequences, mouse, split reads, lone Escape,
  fuzzing.
- Wide-cell handling.
- Canvas clipping and text.
- Render diff output.
- Box drawing.
- Flex layout: rows, gaps, padding, fixed sizes, borders, alignment, stretch.
- Label binding.
- Box titles.
- Focus and Tab, typing, mouse clicks and focus.
- List navigation, checkbox toggles, progress animation.
- Timers and the app clock.
- Destroy and focus recovery.
- Hidden widgets.
- Global key hook fallback.
- Alpha fades and theme switching.
- A stress tree.

Run one suite directly:

```sh
./build/test_felpa
```

## Extension tests (`tests/test_ext.c`)

24 tests, 105 checks. Coverage includes:

- Flex shrink and minimum sizes.
- Min/max limits.
- Label word wrap.
- Scroll containers and wheel scrolling.
- Overlay absolute positioning.
- Modal focus trapping, dimming, and Esc dismissal.
- Toast display and expiry.
- Tabs.
- Tables.
- Text area editing and submit mode.
- Keyed reconciliation.
- Scopes and widget-bound scopes.
- Spring settling and overshoot.
- Timeline sequencing.
- OKLab blending.
- Bracketed paste.
- Focus and kitty key reports.
- Hover events.
- Unicode widths.
- Combining marks.
- 16-color output.
- Posting from another thread.

## Snapshot tests (`tests/test_snapshot.c`)

Snapshots render fixed headless screens and compare the text with files in
`tests/golden/`:

- `form.txt`: a bordered sign-in form.
- `tabs_table.txt`: tabs with a table.

Run:

```sh
./build/test_snapshot
```

After an intentional rendering change, regenerate the golden files:

```sh
FELPA_UPDATE_GOLDEN=1 ./build/test_snapshot
```

Review the diff before committing updated goldens. The CMake target receives
`FELPA_SRC_DIR` so it can find the golden files; the Makefile build uses the
current directory by default.

## iOS backend test (`tests/test_ios.c`)

Runs a real app through `src/platform/ios.c` on a POSIX host with a simulated
surface:

- Captures ANSI output in memory.
- Queues Enter and Ctrl+Q as input bytes before the loop starts.
- Checks that the button was pressed.
- Checks that the alternate screen was entered and left.
- Checks that output contains the label text.
- Checks that closing the input pipe ends `fp_app_run` successfully.

This test is built by CMake on non-Windows platforms and by `make test`.

## Sanitizers

`make asan` compiles `test_felpa.c` and `test_ext.c` together with the sources
using AddressSanitizer and UndefinedBehaviorSanitizer:

```sh
make asan
```

The CMake option `-DFELPA_SANITIZE=ON` builds the library with sanitizers and
propagates the link flags to consumers. Use Clang or GCC.

The unit suite exercises allocation, destruction, scopes, tweens, and input
paths, so ASan catches leaks, double frees, and use-after-free in the core.

## Fuzz testing

`tests/fuzz_input.c` has two modes:

### Standalone driver

```sh
make fuzz
# or
./build/fuzz_input corpus-file-1 corpus-file-2
```

It replays any files named on the command line, then runs 200,000 seeded
mutations of terminal input sequences. It is built with ASan/UBSan by the
Makefile.

### libFuzzer

Build with Clang and define `FELPA_LIBFUZZER`:

```sh
clang -g -O1 -fsanitize=fuzzer,address,undefined \
  -DFELPA_LIBFUZZER -Iinclude -Isrc \
  tests/fuzz_input.c src/core/input.c src/core/util.c \
  src/core/width_table.c -o fuzz_input
./fuzz_input -max_total_time=60
```

The fuzzer feeds arbitrary byte chunks, including partial sequences, to the
input parser. It should not crash, hang, or read out of bounds.

## End-to-end pseudo-terminal tests

`tests/pty_drive.py` launches a binary in a real pty, feeds its output to a VT
emulator (`pyte`), and exposes the screen, cells, key/mouse input, and resize.

Requirements:

```sh
python3 -m pip install pyte pillow
```

Run the demo test:

```sh
make
python3 tests/e2e_demo.py ./build/demo
```

It checks:

- The dashboard renders and the uptime clock ticks.
- Tab/Tab/Enter increments the counter and the computed value.
- `2` switches to the Tasks page and the sidebar follows.
- Typing a task and pressing Enter adds it to the list.
- `3` switches to Settings; Space toggles the light theme.
- Ctrl+Q exits with code 0.
- The alternate screen is entered and left.
- The cursor is restored and mouse reporting is disabled.

Run the OpenCode test:

```sh
python3 tests/e2e_opencode.py ./build/opencode
```

`tests/pty_drive.py` can be imported for custom checks:

```python
from pty_drive import Session

s = Session(["./build/demo"], cols=100, rows=30)
s.wait(0.5)
s.send("\t")
s.wait(0.3)
print(s.text())
print(s.cell(5, 10).bg)
status = s.close()
```

`tests/screenshot.py` renders the emulated screen to a PNG using Pillow.

## Writing your own tests

Use a headless app and fixed time steps. Inject events with the constructors.

```c
#include "felpa/felpa.h"
#include <assert.h>
#include <string.h>

static int clicks = 0;
static void on_click(fp_widget *w) {
    (void)w;
    clicks++;
}

int main(void) {
    fp_app *app = fp_app_new_headless(40, 8);
    fp_widget *button = fp_button_new(fp_app_root(app), "OK");
    button->on_action = on_click;

    fp_app_step(app, 16, NULL);
    assert(clicks == 0);

    fp_event enter = fp_ev_key(FP_KEY_ENTER, 0, 0);
    fp_app_step(app, 16, &enter);
    assert(clicks == 1);

    char *text = fp_app_dump_text(app);
    assert(strstr(text, "OK") != NULL);
    free(text);

    fp_app_free(app);
    return 0;
}
```

Assertions that are useful:

- `fp_app_focused(app)` for focus routing.
- `widget->rect` / `widget->inner` for layout.
- `fp_app_cell(app, x, y, &style)` for colors, glyphs, and cursor placement.
- `fp_app_dump_text(app)` for whole-frame text.
- `fp_app_frames(app)` and `fp_app_time(app)` for animation progress.

For animation, advance enough frames to finish:

```c
for (int i = 0; i < 60; i++) fp_app_step(app, 16, NULL);
assert(!fp_tween_active());
```

For timers, advance past the due time:

```c
fp_timer_after(app, 100, on_timeout, &flag);
for (int i = 0; i < 10; i++) fp_app_step(app, 16, NULL);
assert(flag == 1);
```

## Continuous integration

`.github/workflows/ci.yml` runs:

- Ubuntu and macOS with GCC and Clang: `make test`.
- Clang on the same matrix: `make asan`.
- Windows: CMake build and `test_felpa.exe` + `test_ext.exe`.
- FreeBSD 14.1: compiles and runs unit, extension, and iOS tests manually with
  `cc`.
- Android NDK r26d: compiles the core and POSIX backend for
  `aarch64-linux-android24`.
- iOS SDK: compiles the core and iOS backend with `xcrun -sdk iphoneos clang`.

## Troubleshooting tests

| Problem | Fix |
|---|---|
| `fp_app_run` returns -1 in a test | Use `fp_app_new_headless` and `fp_app_step` |
| Snapshot mismatch | Inspect the diff; update with `FELPA_UPDATE_GOLDEN=1` if intended |
| ASan reports a leak | Check signals/effects/scopes; `fp_app_free` does not free user objects |
| pty test cannot import pyte | `python3 -m pip install pyte pillow` |
| Fuzz build fails on `-fsanitize=fuzzer` | Use Clang, not GCC |
| FreeBSD test binary missing `-lm` | Add `-lm -lpthread` |
| Windows test paths differ | Multi-config generators put binaries in `build/Release/` |

## What is not covered

- Runtime behavior on Windows/macOS/BSD/Android/iOS beyond CI compilation
  (except macOS CI running the unit tests).
- Visual diffing against screenshots for every widget.
- Performance regression thresholds; the benchmark reports numbers but does
  not fail on a regression.
- ThreadSanitizer. The design is single-threaded except for the post queue and
  iOS input pipe.
- Long-running stress beyond the stress-tree test.
