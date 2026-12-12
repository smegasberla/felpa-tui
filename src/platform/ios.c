#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#  define _DEFAULT_SOURCE
#endif

/* iOS backend. The host app supplies the terminal surface (see felpa_ios.h):
 * output goes to a callback, input arrives through a POSIX pipe, and the size
 * is set by the host. The event loop, wake-up path and resize handling are the
 * same as on the desktop backends, so the core needs no iOS-specific code. */
#include "../internal.h"
#include "felpa/felpa_ios.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static fp_ios_output_fn g_out = NULL;
static void *g_out_ctx = NULL;
static int g_in[2] = {-1, -1};     /* host -> felpa input bytes */
static int g_wake[2] = {-1, -1};   /* wakes poll() from other threads */
static int g_w = 80, g_h = 24;
static volatile int g_resized = 0;
static int g_active = 0;

static const char k_enter[] = "\x1b[?1049h\x1b[?25l\x1b[2J";   /* alt screen, hide cursor */
static const char k_leave[] = "\x1b[0m\x1b[?25h\x1b[?1049l";    /* restore */

static void nonblock(int fd) {
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
}

static void ensure_pipes(void) {
    if (g_in[0] < 0 && pipe(g_in) == 0) nonblock(g_in[0]);
    if (g_wake[0] < 0 && pipe(g_wake) == 0) {
        nonblock(g_wake[0]);
        nonblock(g_wake[1]);
    }
}

void fp_ios_set_output(fp_ios_output_fn fn, void *ctx) {
    pthread_mutex_lock(&g_mu);
    g_out = fn;
    g_out_ctx = ctx;
    pthread_mutex_unlock(&g_mu);
}

void fp_ios_set_size(int cols, int rows) {
    if (cols < 1 || rows < 1) return;
    g_w = cols;
    g_h = rows;
    g_resized = 1;
    fp__plat_wake();
}

int fp_ios_input(const uint8_t *bytes, size_t n) {
    ensure_pipes();
    if (g_in[1] < 0) return -1;
    size_t off = 0;
    int retries = 0;
    while (off < n) {
        ssize_t r = write(g_in[1], bytes + off, n - off);
        if (r > 0) {
            off += (size_t)r;
            retries = 0;
            continue;
        }
        if (r < 0 && (errno == EAGAIN || errno == EINTR) && retries++ < 1000) {
            struct pollfd p = {g_in[1], POLLOUT, 0};
            poll(&p, 1, 5);
            continue;
        }
        return -1;
    }
    return 0;
}

void fp_ios_close(void) {
    if (g_in[1] >= 0) {
        close(g_in[1]);
        g_in[1] = -1;   /* read end sees EOF once drained */
    }
}

/* ---- felpa platform hooks ------------------------------------------------- */

int fp__plat_is_tty(void) {
    return g_out != NULL;
}

int fp__plat_init(void) {
    if (g_active) return 0;
    if (!g_out) return -1;
    ensure_pipes();
    g_active = 1;
    fp__plat_write(k_enter, sizeof k_enter - 1);
    return 0;
}

void fp__plat_shutdown(void) {
    if (!g_active) return;
    g_active = 0;
    fp__plat_write(k_leave, sizeof k_leave - 1);
}

int fp__plat_size(int *w, int *h) {
    *w = g_w;
    *h = g_h;
    return 0;
}

int fp__plat_write(const char *s, size_t n) {
    fp_ios_output_fn fn = g_out;
    if (!fn) return -1;
    fn(s, n, g_out_ctx);
    return 0;
}

void fp__plat_lock(void) { pthread_mutex_lock(&g_mu); }
void fp__plat_unlock(void) { pthread_mutex_unlock(&g_mu); }

void fp__plat_wake(void) {
    if (g_wake[1] >= 0) {
        char b = 'w';
        ssize_t n = write(g_wake[1], &b, 1);
        (void)n;   /* a full pipe already means a wake-up is pending */
    }
}

void fp__plat_feature(const char *seq) {
    fp__plat_write(seq, strlen(seq));
}

int fp__plat_read(uint8_t *buf, size_t cap, int timeout_ms) {
    struct pollfd p[2] = {{g_in[0], POLLIN, 0}, {g_wake[0], POLLIN, 0}};
    int r = poll(p, 2, timeout_ms);
    if (r < 0) return errno == EINTR ? 0 : -1;
    if (r == 0) return 0;
    if (p[1].revents & POLLIN) {
        char drain[64];
        while (read(g_wake[0], drain, sizeof drain) > 0) {}
    }
    if (g_in[0] < 0) return -1;
    if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
        ssize_t n = read(g_in[0], buf, cap);
        if (n > 0) return (int)n;
        if (n == 0) return -1;               /* host closed the input */
        return (errno == EAGAIN || errno == EINTR) ? 0 : -1;
    }
    return 0;
}

int fp__plat_take_resize(void) {
    if (g_resized) {
        g_resized = 0;
        return 1;
    }
    return 0;
}

double fp__plat_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int fp__plat_truecolor(void) {
    return 1;   /* host surfaces on iOS render 24-bit color */
}
