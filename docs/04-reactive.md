# Reactive state

felpa borrowed the smallest useful part of reactive UI systems: **signals**
hold values, **effects** re-run when the signals they read change, and
**computed signals** derive values from other signals. Everything is
single-threaded and synchronous.

The public API lives in `include/felpa/felpa.h` and is implemented in
`src/core/reactive.c`.

## Signals

A signal is a heap-allocated `double`.

```c
fp_signal *width = fp_signal_new(80);

double w = fp_signal_get(width);   // read
fp_signal_set(width, 100);         // write
fp_signal_notify(width);           // mark changed even if equal
fp_signal_free(width);
```

### Semantics

| Operation | Behavior |
|---|---|
| `fp_signal_new(initial)` | Allocates a signal. If a scope is entered, the scope owns it. |
| `fp_signal_get(s)` | Returns the value. If called while an effect is running, it subscribes that effect to the signal. |
| `fp_signal_set(s, v)` | If `v == s->value`, does nothing. Otherwise stores `v` and notifies subscribers. |
| `fp_signal_notify(s)` | Marks the frame dirty and schedules subscribers even if the value is unchanged. Use it for mutable state hidden behind a signal (for example, a signal that represents an object version). |
| `fp_signal_free(s)` | Removes the signal from every subscriber's dependency list and frees it. It does not re-run subscribers. |

Signal values are `double`, so integers, flags, indexes, and progress values
all fit. Cast on read and write.

A signal write marks the frame dirty even if no effect subscribes. This is
useful for redraw requests:

```c
fp_signal_notify(any_signal);   // request a redraw
```

Do not free a signal while an effect still reads it. Freeing detaches the
signal from effects, but the effect's function may still contain the pointer
and will read freed memory the next time it runs.

## Effects

An effect is a function plus a context pointer. It runs immediately when
created, and again whenever any signal it read during its last run changes.

```c
static fp_signal *count;
static fp_widget *label;

static void render_count(void *ctx) {
    (void)ctx;
    char buf[64];
    snprintf(buf, sizeof buf, "count: %d", (int)fp_signal_get(count));
    fp_label_set(label, buf);
}

fp_effect *e = fp_effect_new(render_count, NULL);
```

### Dependency tracking

- Only `fp_signal_get` calls made **while the effect function is running**
  create dependencies.
- At the start of every run, the effect detaches from all previous signals.
  Dependencies are therefore dynamic: an effect that reads `a` only when
  `show_a` is true subscribes to `a` only in that branch.

```c
static void detail(void *ctx) {
    (void)ctx;
    if (fp_signal_get(show_details)) {          // always a dependency
        fp_label_set(detail, format(fp_signal_get(detail_text)));
    } else {
        fp_label_set(detail, "");
    }
}
```

- Duplicate reads in one run are recorded once.
- Reading a signal outside an effect (for example in a button handler) does
  not subscribe anything.
- An effect that is already running is not re-entered; `running` guards it.
- Recursion deeper than 200 nested effect runs is stopped.
- `fp_effect_free` marks the effect disposed, removes it from the pending
  batch queue, detaches all dependencies, and frees it. The `ctx` is not
  freed.

### Running order

Outside a batch, each write runs subscribers synchronously in subscription
order. During a batch, subscribers are queued and run once when the outermost
batch ends. If an effect is queued twice before the batch ends, it runs once
(the queue stores effects, not writes).

Effects scheduled from inside another effect run depth-first before the
outer effect returns. Keep effect functions short and side-effect conscious.

### Effects that update widgets

The normal felpa pattern is:

```c
static void sync_title(void *ctx) {
    (void)ctx;
    char buf[128];
    snprintf(buf, sizeof buf, "%s - %d items", fp_signal_get(name),
             (int)fp_signal_get(item_count));
    fp_label_set(title, buf);
}
```

`fp_label_set` copies the text and marks the frame dirty. The label is updated
in place; the widget tree is stable.

## Computed signals

A computed signal is a derived value with its own signal identity. It
recomputes when its inputs change and only notifies its subscribers if the
result changed.

```c
static double compute_total(void *ctx) {
    (void)ctx;
    return fp_signal_get(price) * fp_signal_get(quantity);
}

fp_signal *total = fp_computed(compute_total, NULL);
```

Semantics:

- `fp_computed(fn, ctx)` creates an output signal initialized to `0` and a
  hidden owning effect. The effect runs immediately, so the value is correct
  after the call.
- When an input changes, `fn` recomputes. If the new value differs from the
  old one, the computed signal notifies its subscribers. If it is equal, no
  notification.
- Freeing the computed signal frees the hidden effect and its bookkeeping box.
  The user `ctx` is not freed.
- A computed signal can be read like any other signal, including inside
  another effect. This chains derived values.

Computed values are pull-on-change, not lazy. The function runs whenever an
input changes, even if no one reads the output.

## Batching

Batch several writes so effects run once at the end:

```c
fp_batch_begin();
fp_signal_set(x, 10);
fp_signal_set(y, 20);
fp_signal_set(z, 30);
fp_batch_end();              // queued effects run here
```

- Batches nest. Effects flush when the outermost `fp_batch_end` brings the
  depth to zero.
- The queue is FIFO. Effects may enqueue other effects or dispose effects
  while the queue is being flushed; disposed effects are removed.
- A signal write inside a batch is still applied immediately to the signal
  value; only effect execution is deferred.
- `fp_signal_notify` itself batches its subscribers internally, so a single
  write never runs an effect twice even if the effect subscribed through
  multiple paths.

Batching is useful when an action touches several related signals and each
effect would otherwise observe an inconsistent intermediate state.

## Scopes

Manual `free` calls become noisy in dialogs and list rows. Scopes collect
signals and effects so they can be freed together.

```c
typedef struct {
    fp_scope *scope;
    int clicks;
} row_state;

fp_scope *s = fp_scope_new();
fp_scope_enter(s);
fp_signal *clicks = fp_signal_new(0);
fp_effect *label_effect = fp_effect_new(sync_row_label, row);
fp_scope_leave(s);

/* later */
fp_scope_free(s);   // frees clicks and label_effect
```

Semantics:

- Signals and effects created while a scope is entered are added to that
  scope. `fp_computed` creates its output signal in the current scope, but its
  hidden owning effect is deliberately not scoped (it is freed with the
  signal).
- `fp_scope_enter` nests; the most recently entered non-NULL scope owns new
  objects. The maximum nesting depth is 32; deeper enters are ignored.
- `fp_scope_leave` pops the most recent scope. Pair every enter with a leave
  on the same path.
- `fp_scope_free` removes the scope from the enter stack if it is still there,
  frees all tracked signals/effects, and frees the scope.
- Freeing a tracked object manually removes it from the scope, preventing a
  double free.
- A scope can be bound to a widget with `fp_widget_bind_scope`. The widget
  frees the scope when it is destroyed, after its children. This is the
  recommended pattern for per-row state in dynamic lists.

```c
fp_widget *make_row(fp_widget *parent, int index, void *ctx) {
    fp_widget *row = fp_box_new(parent);
    fp_scope *s = fp_scope_new();
    fp_widget_bind_scope(row, s);
    fp_scope_enter(s);
    fp_signal *value = fp_signal_new((double)index);
    fp_effect *e = fp_effect_new(render_value, value);
    (void)e;
    fp_scope_leave();
    return row;
}
```

Do not free a widget-bound scope yourself unless you also clear the binding;
the widget will free it on destruction.

## Patterns

### Derived label

```c
static void render_status(void *ctx) {
    (void)ctx;
    char buf[96];
    snprintf(buf, sizeof buf, "%s (%d/%d)",
             fp_signal_get(busy) ? "Working" : "Idle",
             (int)fp_signal_get(done),
             (int)fp_signal_get(total));
    fp_label_set(status, buf);
}
```

### Conditional dependencies

```c
static void list_effect(void *ctx) {
    (void)ctx;
    if (!fp_signal_get(show_list)) {
        fp_widget_set_visible(list, false);
        return;                      // no subscription to items
    }
    fp_widget_set_visible(list, true);
    int n = (int)fp_signal_get(item_count);
    fp_list_set_items(list, items, n);
}
```

### Counter with clamping

```c
static void step(int delta) {
    double next = fp_signal_get(count) + delta;
    if (next < 0) next = 0;
    if (next > 100) next = 100;
    fp_signal_set(count, next);
}
```

### Avoiding feedback loops

Do not write a signal from an effect that also reads it:

```c
/* Bad: writes count inside an effect that reads count. */
static void bad(void *ctx) {
    (void)ctx;
    fp_signal_set(count, fp_signal_get(count));   // set() is a no-op for equal
}
```

If the write can change the value, the effect can re-trigger itself until the
200-depth guard stops it. Model derived values with `fp_computed` and keep
writes in event handlers, timers, or posted callbacks.

### Redraw after direct field writes

Direct writes to `fp_widget` fields are supported but do not set the redraw
flag. Use a setter or notify a signal:

```c
w->title = "New title";
fp_widget_set_border(w, w->border, FP_NOCOLOR);   // request a redraw
```

## Memory and lifecycle summary

| Situation | Action |
|---|---|
| Create a signal and an effect in a function | Free the effect first, then the signal |
| Create objects for a dialog/row | Use a scope, optionally bound to the widget |
| Computed value | Free the computed signal |
| Effect context | Free it yourself after freeing the effect |
| Signal read by a freed effect | Safe; the effect was detached |
| Signal freed while an effect still reads it | Unsafe; free the effect first |
| Write from another thread | Use `fp_app_post` to run it on the UI thread |

## API summary

```c
fp_signal *fp_signal_new(double initial);
void       fp_signal_free(fp_signal *s);
double     fp_signal_get(fp_signal *s);
void       fp_signal_set(fp_signal *s, double v);
void       fp_signal_notify(fp_signal *s);

typedef void (*fp_effect_fn)(void *ctx);
fp_effect *fp_effect_new(fp_effect_fn fn, void *ctx);
void       fp_effect_free(fp_effect *e);

fp_signal *fp_computed(double (*fn)(void *ctx), void *ctx);

void fp_batch_begin(void);
void fp_batch_end(void);

fp_scope *fp_scope_new(void);
void      fp_scope_enter(fp_scope *s);
void      fp_scope_leave(void);
void      fp_scope_free(fp_scope *s);
```

See also [Animation](05-animation.md) for `fp_tween_signal`, which drives a
signal from a tween.
