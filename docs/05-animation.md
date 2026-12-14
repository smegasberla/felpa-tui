# Animation

felpa animates by writing values once per frame. There are no animation
threads and no per-widget animation state: a tween stores the target
address, the start value, the end value, the duration, and the easing. On
every frame the app calls `fp__anim_tick`, which updates the target.

The public API lives in `include/felpa/felpa.h` and is implemented in
`src/core/anim.c`.

## The clock

- `app->clock_ms` advances in `fp_app_run` by the measured frame delta,
  clamped to 100 ms, and in `fp_app_step` by the `dt_ms` you pass.
- `fp_app_time(app)` returns seconds since the app started.
- `fp_app_frames(app)` returns the number of rendered frames.
- Timers and tweens share the same clock.
- Animation is paused when no frame is requested; the loop sleeps instead.

For deterministic tests, use a headless app and fixed steps:

```c
for (int i = 0; i < 30; i++) fp_app_step(app, 16, NULL);   // about 480 ms
```

## Easing

```c
typedef enum {
    FP_EASE_LINEAR,
    FP_EASE_IN_QUAD,
    FP_EASE_IN_OUT_CUBIC,
    FP_EASE_OUT_CUBIC,
    FP_EASE_OUT_BACK,
    FP_EASE_OUT_ELASTIC,
    FP_EASE_OUT_EXPO
} fp_ease;

double fp_ease_apply(fp_ease e, double t);
```

`t` is clamped to `[0, 1]`. Outputs are in `[0, 1]` except
`FP_EASE_OUT_BACK` and `FP_EASE_OUT_ELASTIC`, which intentionally overshoot
and return values outside that range near the end.

| Easing | Shape | Typical use |
|---|---|---|
| `FP_EASE_LINEAR` | Constant speed | Progress bars, deterministic motion |
| `FP_EASE_IN_QUAD` | Slow start | Fade out, subtle exits |
| `FP_EASE_IN_OUT_CUBIC` | Slow at both ends | Symmetric movement |
| `FP_EASE_OUT_CUBIC` | Fast start, slow end | Most UI transitions (default choice) |
| `FP_EASE_OUT_BACK` | Overshoots then settles | Playful pop-in |
| `FP_EASE_OUT_ELASTIC` | Oscillates then settles | Attention-grabbing effects |
| `FP_EASE_OUT_EXPO` | Very fast start | Snappy reveals |

Color interpolation clamps `t` internally, so overshooting easings do not
produce invalid colors.

## Tweens

### Double targets

```c
double opacity = 1.0;
fp_tween(&opacity, 0.0, 300, FP_EASE_IN_QUAD);
```

`fp_tween(target, to, ms, ease)` starts from the target's current value.
Starting another tween on the same address and kind replaces the old one.

```c
void fp_tween_from(double *target, double from, double to, int ms, fp_ease e,
                   void (*done)(void *ctx), void *ctx);
```

`fp_tween_from` uses an explicit start value and an optional completion
callback. The callback runs after all tweens in the current frame have been
advanced, so it may start new tweens safely.

Completion behavior:

- When a tween reaches its end, the target is set to the exact end value, not
  an eased approximation.
- `ms <= 0` completes on the next tick.
- The callback is invoked with `ctx`.
- A replaced tween does not call its old callback.
- Freeing the target before completion is undefined behavior. Cancel the
  tween first.

### Colors

```c
fp_color *border = &widget->border_color;
fp_tween_color(border, FP_RGB(255, 120, 0), 400, FP_EASE_OUT_CUBIC);
```

`fp_tween_color` interpolates in sRGB with `fp_color_lerp`. If the start color
has `set == 0`, `fp_color_lerp` treats it as unspecified and returns the end
color immediately on the first sample; start from a concrete color when you
need a visible blend. The result has `set == 1`.

For perceptually smoother gradients, precompute intermediate colors with
`fp_color_lerp_oklab` or animate a custom field and use it in `on_draw`.

### Signals

```c
fp_signal *progress = fp_signal_new(0);
fp_tween_signal(progress, 1.0, 800, FP_EASE_OUT_CUBIC);
```

Each frame calls `fp_signal_set(progress, value)`, so subscribed effects run
each frame. Use this to drive reactive labels, custom drawings, or widget
state that has no dedicated tween helper.

Signal tweens are keyed by the signal pointer. Starting another signal tween
on the same signal replaces the old one.

### Cancellation and queries

```c
void fp_tween_cancel(const void *target);   // cancels every kind for target
int  fp_tween_active(void);                 // any tween running?
```

`fp_tween_cancel` matches the target address regardless of kind. Widget
destruction automatically cancels tweens on:

- `widget->bg`
- `widget->fg`
- `widget->border_color`
- `widget->alpha`
- `widget->as.progress.value`

Tweens on your own fields must be cancelled before those fields die.

## Springs

A spring is a damped harmonic oscillator:

```c
void fp_spring(double *target, double to, double stiffness, double damping);
```

```c
double x = 0;
fp_spring(&x, 100, 170, 10);   // underdamped: overshoots, then settles
```

Behavior:

- The spring keeps its velocity across calls on the same target, unless no
  spring was active (a fresh start resets velocity to zero).
- Stiffness controls how strongly it pulls toward the target; damping controls
  how quickly oscillation dies out.
- Underdamped springs overshoot. Overdamped springs approach slowly.
- Integration uses semi-implicit Euler with fixed 1/240 s substeps, up to 64
  substeps per frame, so stiff settings remain stable.
- It snaps exactly to `to` and stops when the distance is below `1e-4` and
  the velocity is below `1e-3`.
- Starting a spring on a target that already has a double tween creates a
  separate spring entry (kind is part of the key), but both write the same
  field. Avoid running both on the same target.

Springs are ideal for cursor followers, panels, and values that should react
to continuous input.

## Timelines

A timeline schedules several tweens on the animation clock. Entries reference
caller-owned `double` fields.

```c
fp_timeline *tl = fp_timeline_new();
fp_timeline_then(tl, &x, 0, 100, 200, FP_EASE_OUT_CUBIC);   // starts at 0 ms
fp_timeline_then(tl, &y, 0, 50, 300, FP_EASE_OUT_CUBIC);    // starts at 200 ms
fp_timeline_with(tl, &w, 10, 80, 300, FP_EASE_OUT_CUBIC);   // starts with y
fp_timeline_wait(tl, 100);                                  // add a gap
fp_timeline_then(tl, &z, 0, 1, 150, FP_EASE_OUT_EXPO);      // starts after the gap

printf("duration: %.0f ms\n", fp_timeline_duration(tl));
fp_timeline_play(tl);
fp_timeline_free(tl);        // schedules; does not cancel the tweens
```

Semantics:

- `then` starts after everything added so far and advances the cursor.
- `with` starts at the same time as the most recent `then`.
- `wait` advances the cursor without scheduling anything.
- `play` schedules every entry as a delayed tween. Delays are expressed in
  milliseconds from the play call.
- `duration` is the end time of the longest entry.
- `free` only frees the timeline description. It does not cancel the tweens
  already scheduled, and it does not free the targets. Targets must outlive
  the tweens.

Timelines are one-shot descriptions. Build a new timeline for a new sequence,
or reuse the same description with another `fp_timeline_play`.

## Widget opacity and fades

Every widget has `alpha` in `[0, 1]`. The drawing code multiplies the current
canvas alpha by the widget alpha and applies it to the whole subtree:

```c
w->alpha = 0;
fp_tween(&w->alpha, 1.0, 250, FP_EASE_OUT_CUBIC);
```

If alpha is at most `0.0001`, the widget and its children are skipped. Alpha
blends each drawn foreground and background against what is already in the
cell buffer, so a translucent panel shows the content behind it.

Widget destruction cancels an alpha tween automatically.

## Built-in animated transitions

- **Focus changes:** border and state colors animate over 220 ms with
  `FP_EASE_OUT_CUBIC`.
- **Theme changes:** every widget in the root tree retargets its colors over
  400 ms. Overlay widgets are not part of this retheme.
- **Progress bars:** `fp_progress_animate(w, value, ms)` uses
  `FP_EASE_OUT_CUBIC`.
- **Toasts:** fade in over 200 ms, wait, then fade out over 300 ms.
- **Tabs:** selection is instantaneous; custom animations can be added in
  `on_change`.
- **Spinners:** driven by the app clock, not tweens; they request continuous
  frames while visible.

## Patterns

### Fade a page in when it becomes visible

```c
static void show_page(int index) {
    for (int i = 0; i < NPAGES; i++) {
        fp_widget *p = pages[i];
        if (i == index) {
            if (!p->visible) {
                p->visible = true;
                p->alpha = 0;
            }
            fp_tween(&p->alpha, 1.0, 260, FP_EASE_OUT_CUBIC);
        } else {
            fp_widget_set_visible(p, false);
        }
    }
}
```

### Stagger a list

```c
for (int i = 0; i < n; i++) {
    rows[i]->alpha = 0;
    fp_tween_from(&rows[i]->alpha, 0, 1, 180, FP_EASE_OUT_CUBIC, NULL, NULL);
    /* Use a timeline or a timer if you need an explicit stagger. */
}
```

For a real stagger, use `fp_timeline_then` with increasing waits, or a timer
that starts each tween at intervals.

### Animate a custom bar

```c
typedef struct { double value; } meter;
static meter m = {0};

static void meter_draw(fp_widget *w, fp_canvas *c, fp_rect r) {
    (void)w;
    int cells = (int)(m.value * r.w + 0.5);
    for (int i = 0; i < cells; i++)
        fp_canvas_put(c, r.x + i, r.y, 0x2588, (fp_style){FP_RGB(90, 200, 140), {0}, 0});
}

/* in an event or timer */
fp_tween(&m.value, 0.75, 500, FP_EASE_OUT_CUBIC);
```

### Animate a signal and render it

```c
static fp_signal *load = NULL;
static fp_widget *bar = NULL;

static void render_load(void *ctx) {
    (void)ctx;
    fp_progress_set(bar, fp_signal_get(load));
}

/* setup */
load = fp_signal_new(0);
fp_effect_new(render_load, NULL);

/* action */
fp_tween_signal(load, 1.0, 900, FP_EASE_OUT_EXPO);
```

## Common mistakes

| Mistake | Consequence | Fix |
|---|---|---|
| Tweening a local variable that goes out of scope | Tween writes freed stack memory | Keep targets alive until the tween ends, or cancel it |
| Destroying a widget with user-field tweens | Tween writes into freed memory | `fp_tween_cancel(&user_field)` before destruction |
| Starting a tween every frame on the same target | It restarts and never completes | Start it once, or only when the goal changes |
| Expecting a frame while idle | Tween ticks only when a frame is drawn | Tweens set the redraw flag, so they keep frames coming |
| Using `fp_tween` with a non-double field | Wrong memory writes | Use the matching type or a custom field |
| Assuming a fixed dt | The loop uses measured time, clamped to 100 ms | Use the app clock for time-dependent effects |
| Freeing a timeline and assuming tweens stop | `fp_timeline_free` does not cancel | Call `fp_tween_cancel` per target or wait for completion |

## API summary

```c
typedef enum {
    FP_EASE_LINEAR, FP_EASE_IN_QUAD, FP_EASE_IN_OUT_CUBIC,
    FP_EASE_OUT_CUBIC, FP_EASE_OUT_BACK, FP_EASE_OUT_ELASTIC,
    FP_EASE_OUT_EXPO
} fp_ease;

double fp_ease_apply(fp_ease e, double t);

void fp_tween(double *target, double to, int ms, fp_ease e);
void fp_tween_from(double *target, double from, double to, int ms, fp_ease e,
                   void (*done)(void *ctx), void *ctx);
void fp_tween_color(fp_color *target, fp_color to, int ms, fp_ease e);
void fp_tween_signal(fp_signal *s, double to, int ms, fp_ease e);
void fp_tween_cancel(const void *target);
int  fp_tween_active(void);

void fp_spring(double *target, double to, double stiffness, double damping);

fp_timeline *fp_timeline_new(void);
void fp_timeline_then(fp_timeline *tl, double *target, double from, double to, int ms, fp_ease e);
void fp_timeline_with(fp_timeline *tl, double *target, double from, double to, int ms, fp_ease e);
void fp_timeline_wait(fp_timeline *tl, int ms);
void fp_timeline_play(fp_timeline *tl);
double fp_timeline_duration(const fp_timeline *tl);
void fp_timeline_free(fp_timeline *tl);

fp_color fp_color_lerp(fp_color a, fp_color b, double t);
fp_color fp_color_lerp_oklab(fp_color a, fp_color b, double t);
```
