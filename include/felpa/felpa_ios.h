/* felpa iOS embedding API.
 *
 * iOS apps have no pty, so the host app supplies the terminal surface:
 *   - it receives the ANSI bytes felpa writes (fp_ios_set_output),
 *   - it forwards key, paste and mouse bytes (fp_ios_input),
 *   - it reports its size in cells (fp_ios_set_size),
 *   - and it calls fp_ios_close when the surface goes away (fp_app_run then returns).
 * Use with src/platform/ios.c instead of posix.c. Compile the host with -DFELPA_IOS_HOST if needed.
 */
#ifndef FELPA_IOS_H
#define FELPA_IOS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*fp_ios_output_fn)(const char *bytes, size_t n, void *ctx);

/* Where ANSI output goes. Called from felpa's render path; keep it quick and non-blocking. */
void fp_ios_set_output(fp_ios_output_fn fn, void *ctx);
/* Size of the host surface in cells. Safe to call from the UI thread at any time. */
void fp_ios_set_size(int cols, int rows);
/* Queues input bytes (UTF-8 text, control keys, bracketed paste, SGR mouse reports). Thread-safe. */
int  fp_ios_input(const uint8_t *bytes, size_t n);
/* Ends input: the running fp_app_run returns once pending events are handled. */
void fp_ios_close(void);

#ifdef __cplusplus
}
#endif

#endif
