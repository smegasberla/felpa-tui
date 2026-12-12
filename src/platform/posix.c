/* POSIX terminal backend: Linux, macOS, BSDs, Android (Termux/NDK terminals),
 * iOS terminals (e.g. iSH). Uses termios, poll, TIOCGWINSZ and SIGWINCH. */
/* Linux needs the extended POSIX/BSD declarations (sigaction, clock_gettime).
 * BSDs and Apple expose them by default, so no macro is set there. */
#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#  define _DEFAULT_SOURCE
#endif

#include "../internal.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static struct termios g_saved;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_wake[2] = {-1, -1};   /* self-pipe: wakes poll() from other threads */
static int g_have_saved = 0;
static int g_active = 0;
static volatile sig_atomic_t g_resized = 0;

static const char k_enter[] = "\x1b[?1049h\x1b[?25l\x1b[2J";   /* alt screen, hide cursor */
static const char k_leave[] = "\x1b[0m\x1b[?25h\x1b[?1049l";  /* restore */

static void on_winch(int sig) {
    (void)sig;
    g_resized = 1;
}

static void on_fatal(int sig) {
    /* Restore the terminal, then re-raise with the default action. */
    if (g_active) {
        ssize_t r = write(STDOUT_FILENO, k_leave, sizeof k_leave - 1);
        (void)r;
        if (g_have_saved) tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_saved);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

static void install_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_winch;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;               /* no SA_RESTART: poll() wakes up on resize */
    sigaction(SIGWINCH, &sa, NULL);

    sa.sa_handler = on_fatal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);
}

static void restore_handlers(void) {
    signal(SIGWINCH, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
}

int fp__plat_is_tty(void) {
    return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
}

int fp__plat_init(void) {
    if (g_active) return 0;
    if (!fp__plat_is_tty()) return -1;
    if (tcgetattr(STDIN_FILENO, &g_saved) != 0) return -1;
    g_have_saved = 1;

    struct termios raw = g_saved;
    raw.c_iflag &= ~(unsigned)(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    raw.c_oflag &= ~(unsigned)OPOST;
    raw.c_lflag &= ~(unsigned)(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cflag &= ~(unsigned)(CSIZE | PARENB);
    raw.c_cflag |= CS8;
    raw.c_cc[VMIN] = 0;               /* non-blocking reads: poll() decides the wait */
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) return -1;

    install_handlers();
    if (g_wake[0] < 0 && pipe(g_wake) == 0) {
        fcntl(g_wake[0], F_SETFL, fcntl(g_wake[0], F_GETFL) | O_NONBLOCK);
        fcntl(g_wake[1], F_SETFL, fcntl(g_wake[1], F_GETFL) | O_NONBLOCK);
    }
    g_active = 1;
    fp__plat_write(k_enter, sizeof k_enter - 1);
    return 0;
}

void fp__plat_shutdown(void) {
    if (!g_active) return;
    g_active = 0;
    fp__plat_write(k_leave, sizeof k_leave - 1);
    if (g_have_saved) tcsetattr(STDIN_FILENO, TCSAFLUSH, &g_saved);
    restore_handlers();
}

int fp__plat_size(int *w, int *h) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        *w = ws.ws_col;
        *h = ws.ws_row;
        return 0;
    }
    const char *c = getenv("COLUMNS");
    const char *l = getenv("LINES");
    if (c && l && atoi(c) > 0 && atoi(l) > 0) {
        *w = atoi(c);
        *h = atoi(l);
        return 0;
    }
    *w = 80;
    *h = 24;
    return -1;
}

int fp__plat_write(const char *s, size_t n) {
    size_t off = 0;
    int retries = 0;
    while (off < n) {
        ssize_t r = write(STDOUT_FILENO, s + off, n - off);
        if (r > 0) {
            off += (size_t)r;
            retries = 0;
            continue;
        }
        if (r < 0 && (errno == EINTR || errno == EAGAIN) && retries++ < 1000) {
            struct pollfd p = {STDOUT_FILENO, POLLOUT, 0};
            poll(&p, 1, 5);
            continue;
        }
        return -1;
    }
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

void fp__plat_feature(const char *seq) { fp__plat_write(seq, strlen(seq)); }

int fp__plat_read(uint8_t *buf, size_t cap, int timeout_ms) {
    struct pollfd p[2] = {{STDIN_FILENO, POLLIN, 0}, {g_wake[0], POLLIN, 0}};
    int nfds = g_wake[0] >= 0 ? 2 : 1;
    int r = poll(p, (nfds_t)nfds, timeout_ms);
    if (r < 0) return errno == EINTR ? 0 : -1;
    if (r == 0) return 0;
    if (nfds == 2 && (p[1].revents & POLLIN)) {
        char drain[64];
        while (read(g_wake[0], drain, sizeof drain) > 0) {}
        if (!(p[0].revents & POLLIN)) return 0;   /* woken for posted work only */
    }
    if (!(p[0].revents & POLLIN) && !(p[0].revents & (POLLHUP | POLLERR | POLLNVAL))) return 0;
    if (p[0].revents & (POLLHUP | POLLERR | POLLNVAL)) {
        if (!(p[0].revents & POLLIN)) return -1;
    }
    ssize_t n = read(STDIN_FILENO, buf, cap);
    if (n < 0) return (errno == EINTR || errno == EAGAIN) ? 0 : -1;
    if (n == 0) return -1;             /* end of input */
    return (int)n;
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
    const char *ct = getenv("COLORTERM");
    if (ct && (strstr(ct, "truecolor") || strstr(ct, "24bit"))) return 1;
    const char *tp = getenv("TERM_PROGRAM");
    if (tp && strcmp(tp, "Apple_Terminal") == 0) return 0;   /* Terminal.app: 256 colors */
    const char *term = getenv("TERM");
    if (!term || strcmp(term, "linux") == 0 || strcmp(term, "vt100") == 0) return 0;
    return 1;
}
