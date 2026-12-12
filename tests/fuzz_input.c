/* Fuzz target for the input parser.
 *   - With clang and -fsanitize=fuzzer (libFuzzer), LLVMFuzzerTestOneInput is the entry point.
 *   - Otherwise this file builds a standalone driver: it replays the files named on the
 *     command line, then runs a bounded random-mutation loop (default 200000 iterations).
 *     Build: cc -g -fsanitize=address,undefined -Iinclude -Isrc tests/fuzz_input.c src/core/input.c \
 *            src/core/util.c src/core/width_table.c -o build/fuzz_input -lm
 */
#include "../src/internal.h"

static void feed(const uint8_t *data, size_t size) {
    fp_input in;
    memset(&in, 0, sizeof in);
    fp_event ev[32];
    /* Feed in chunks so partial-sequence states are exercised too. */
    size_t off = 0;
    while (off < size) {
        size_t chunk = 1 + (data[off] % 7);
        if (off + chunk > size) chunk = size - off;
        fp__input_feed(&in, data + off, chunk, ev, 32);
        off += chunk;
    }
    fp__input_feed(&in, NULL, 0, ev, 32);
}

#ifdef FELPA_LIBFUZZER
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    feed(data, size);
    return 0;
}
#else
static uint32_t rng = 12345;
static uint32_t next(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }

static const char *seeds[] = {
    "\x1b[A", "\x1b[1;5C", "\x1b[200~paste\x1b[201~", "\x1b[I", "\x1b[O",
    "\x1b[<0;10;5M", "\x1b[<64;3;3m", "\x1b[13;2u", "\x1bOP", "\xe4\xb8\xad\xe6\x96\x87",
    "\x1b[15~", "\x7f\x08\r\n\t", "\x1b[1;3D", "\x1b\x1b[", "\xf0\x9f\x98\x80",
};

int main(int argc, char **argv) {
    long iters = 200000;
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) continue;
        uint8_t buf[4096];
        size_t n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        feed(buf, n);
    }
    uint8_t buf[256];
    size_t nseeds = sizeof seeds / sizeof seeds[0];
    for (long it = 0; it < iters; it++) {
        const char *s = seeds[next() % nseeds];
        size_t n = strlen(s);
        if (n > sizeof buf - 1) n = sizeof buf - 1;
        memcpy(buf, s, n);
        int muts = (int)(next() % 4);
        for (int m = 0; m < muts; m++) {
            size_t at = n ? next() % n : 0;
            if (n) buf[at] = (uint8_t)next();
        }
        if (next() % 3 == 0 && n < sizeof buf) buf[n++] = (uint8_t)next();   /* random extra byte */
        feed(buf, n);
    }
    printf("fuzz_input: %zu seeds, %ld iterations, no crashes\n", nseeds, iters);
    return 0;
}
#endif
