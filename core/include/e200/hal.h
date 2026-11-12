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

/* ---- Network ---------------------------------------------------------- */

typedef enum {
    E200_NET_DOWN = 0,
    E200_NET_CONNECTING,
    E200_NET_UP
} e200_net_state;

/* Link state. Core code talks to servers with BSD sockets when it is UP. */
e200_net_state e200_hal_net_state(void);

#ifdef __cplusplus
}
#endif

#endif
