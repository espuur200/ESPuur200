/* Keys from a USB or Bluetooth keyboard: HID keyboard reports in the boot
 * format (a modifier byte, a reserved byte and up to six usages of the keys
 * held down) turned into key events. It needs no HAL, so that every board's
 * port shares it and the tests can drive it.
 *
 * A keyboard reports only which keys are down; this decoder finds the keys
 * newly pressed, applies the layout (US or JIS) and Caps Lock, and repeats
 * the last key held, as a PC does. Feed each report with the time it came,
 * then take events with e200_hidkbd_next until it returns false; while a key
 * is held, call it again after e200_hidkbd_wait_ms.
 *
 * Alt pressed and let go with no other key or modifier in between gives
 * E200_KEY_MENU, as Alt alone opens the menus on a PC and in the HP 200LX
 * Connectivity Pack. */
#ifndef E200_HIDKBD_H
#define E200_HIDKBD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "e200/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    E200_HID_LAYOUT_US = 0,
    E200_HID_LAYOUT_JIS
} e200_hid_layout;

/* Parse a layout's name as the settings give it ("us" or "jis"). */
bool e200_hid_layout_parse(const char *name, e200_hid_layout *out);

#define E200_HIDKBD_KEYS 6
#define E200_HIDKBD_QUEUE 8

#define E200_HIDKBD_REPEAT_DELAY_MS 500
#define E200_HIDKBD_REPEAT_RATE_MS  33

typedef struct {
    e200_hid_layout layout;
    uint8_t mods;                    /* the last report's modifier byte */
    uint8_t keys[E200_HIDKBD_KEYS];  /* and its usages, 0 for none */
    bool caps;                       /* Caps Lock */
    /* The key that repeats while held: its usage (0 for none), the event
     * it gives and when it is next due. */
    uint8_t repeat_usage;
    e200_key_event repeat_ev;
    uint64_t repeat_at;
    bool alt_alone; /* Alt went down with nothing else held, and nothing since */
    e200_key_event queue[E200_HIDKBD_QUEUE];
    uint8_t queue_len;
} e200_hidkbd;

void e200_hidkbd_init(e200_hidkbd *k, e200_hid_layout layout);

/* Take a report: at least the modifier byte, the reserved byte and the
 * usages (8 bytes from a boot keyboard; a longer report's tail is the same
 * six usages, so only the first eight bytes are read). A report of every
 * usage 0x01 (too many keys down) changes nothing. Returns false for a
 * report too short to read. */
bool e200_hidkbd_report(e200_hidkbd *k, const uint8_t *report, size_t len, uint64_t now_ms);

/* All keys up, as when the keyboard goes away: nothing repeats. */
void e200_hidkbd_release(e200_hidkbd *k);

/* The next key event: one from the last report, or a repeat that is due.
 * Returns false when there is none yet. */
bool e200_hidkbd_next(e200_hidkbd *k, e200_key_event *ev, uint64_t now_ms);

/* Milliseconds until e200_hidkbd_next has something, 0 if it has now, or
 * -1 if nothing is held. */
int e200_hidkbd_wait_ms(const e200_hidkbd *k, uint64_t now_ms);

/* The event one key gives with the modifier byte `mods` and Caps Lock, as
 * e200_hidkbd_report would make it. Returns false for a usage that is no
 * key here (a modifier, Caps Lock, F11, an unknown usage). */
bool e200_hidkbd_key(e200_hid_layout layout, uint8_t usage, uint8_t mods, bool caps,
                     e200_key_event *ev);

#ifdef __cplusplus
}
#endif

#endif
