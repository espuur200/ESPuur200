/* Hardware layer. Everything in core/ is portable C and reaches the outside
 * world only through the functions declared here, the C standard library,
 * and (for files and sockets) the POSIX-style calls that both a desktop OS
 * and ESP-IDF provide.
 *
 * Each target supplies one implementation: sim/ for the desktop simulator,
 * and later a port for the device. */
#ifndef E200_HAL_H
#define E200_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/fb.h"
#include "e200/profile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Display ---------------------------------------------------------- */

/* The panel this target drives. Constant for the life of the program. */
const e200_display_profile *e200_hal_display_profile(void);

/* Show the framebuffer. Only `dirty` has changed since the previous flush;
 * a driver may refresh more than that but never needs to. */
void e200_hal_display_flush(const e200_fb *fb, e200_rect dirty);

/* ---- Keyboard --------------------------------------------------------- */

typedef enum {
    E200_KEY_NONE = 0,
    E200_KEY_CHAR, /* a printable character; see e200_key_event.ch */
    E200_KEY_ENTER,
    E200_KEY_ESC,
    E200_KEY_BACKSPACE,
    E200_KEY_TAB,
    E200_KEY_DELETE,
    E200_KEY_INSERT,
    E200_KEY_UP,
    E200_KEY_DOWN,
    E200_KEY_LEFT,
    E200_KEY_RIGHT,
    E200_KEY_HOME,
    E200_KEY_END,
    E200_KEY_PAGE_UP,
    E200_KEY_PAGE_DOWN,
    E200_KEY_MENU,
    E200_KEY_F1,
    E200_KEY_F2,
    E200_KEY_F3,
    E200_KEY_F4,
    E200_KEY_F5,
    E200_KEY_F6,
    E200_KEY_F7,
    E200_KEY_F8,
    E200_KEY_F9,
    E200_KEY_F10,
    E200_KEY_KANA, /* switches Japanese input on and off */
    E200_KEY_QUIT /* the host asked the program to exit (simulator only) */
} e200_key;

#define E200_MOD_SHIFT 0x01u
#define E200_MOD_CTRL  0x02u
#define E200_MOD_ALT   0x04u
#define E200_MOD_FN    0x08u

typedef struct {
    e200_key key;
    uint32_t ch;  /* Unicode code point when key == E200_KEY_CHAR, else 0 */
    uint8_t mods; /* E200_MOD_* */
} e200_key_event;

/* Wait up to timeout_ms for a key press (negative waits forever). Returns
 * false on timeout. Key repeat arrives as repeated presses. */
bool e200_hal_key_wait(e200_key_event *ev, int timeout_ms);

/* Short name of a key for display, such as "F2" or "Enter". */
const char *e200_key_name(e200_key key);

/* ---- Clock ------------------------------------------------------------ */

/* Milliseconds since an arbitrary start. Never goes backwards. */
uint64_t e200_hal_millis(void);

/* Seconds since 1970-01-01 UTC, or 0 if the time is not known yet. */
int64_t e200_hal_unix_time(void);

/* ---- Storage ---------------------------------------------------------- */

/* Directory that holds the user's files. Core code opens files beneath it
 * with the C standard library. */
const char *e200_hal_storage_root(void);

/* The settings file (see settings.h), or NULL if the target has none. It is
 * kept apart from the storage root: it holds the API key, and the notes are
 * synced to other machines. */
const char *e200_hal_settings_file(void);

/* The conversion dictionary for Japanese input (see dict.h), or NULL if the
 * target has none. It is only read, so it may sit on read-only storage. */
const char *e200_hal_dict_file(void);

/* The file that keeps the conversions the user chose (see kkc.h), or NULL
 * to keep them only until power-off. It is written now and then, and like
 * the settings it is kept apart from the storage root. */
const char *e200_hal_learn_file(void);

/* ---- Network ---------------------------------------------------------- */

typedef enum {
    E200_NET_DOWN = 0,
    E200_NET_CONNECTING,
    E200_NET_UP
} e200_net_state;

/* Link state. Core code talks to servers with BSD sockets when it is UP. */
e200_net_state e200_hal_net_state(void);

/* TLS over a socket that the core has already connected. Sockets and the C
 * library do not provide it, so the target does: OpenSSL on the simulator,
 * mbedTLS on the device. The functions are called from a worker thread and
 * must not touch the display or the keyboard. */
typedef struct {
    /* Do the handshake on the connected, non-blocking socket `fd`, checking
     * the server's certificate against `host`. Returns a session, or NULL
     * on failure. The socket stays the caller's to close. */
    void *(*start)(int fd, const char *host, int timeout_ms);
    /* Returns the number of bytes read, 0 if nothing arrived in time, or
     * -1 if the session is closed or broken. */
    int (*read)(void *session, void *buf, size_t cap, int timeout_ms);
    /* Write all n bytes. Returns false if the session broke. */
    bool (*write)(void *session, const void *buf, size_t n, int timeout_ms);
    void (*stop)(void *session);
} e200_tls_ops;

/* The target's TLS implementation, or NULL if it has none. */
const e200_tls_ops *e200_hal_tls(void);

#ifdef __cplusplus
}
#endif

#endif
