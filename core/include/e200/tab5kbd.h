/* M5Stack's Tab5 Keyboard in its normal mode: each key's press and release
 * as a row and a column of its 5 × 14 matrix, turned into HID boot reports
 * (what e200_hidkbd decodes) with US usages. It needs no HAL, so that the
 * tests can drive it.
 *
 * The keyboard's own HID mode cannot type Shift with an arrow or any
 * function key, so the port reads the matrix and maps it here:
 *
 *   - Ctrl and Alt are themselves.
 *   - Aa is Shift while held. Tapped alone it shifts the next key; tapped
 *     again before that key, it toggles Caps Lock, and a tap while Caps
 *     Lock is on turns it off (as the keyboard's own firmware does with a
 *     single and a double click).
 *   - Sym is a layer while held: the second symbol printed on a key (? / <
 *     > { } | : " = , ~), F1-F10 on the digits, F11 and F12 on - and +,
 *     Page Up and Page Down on Up and Down, Home and End on Left and Right,
 *     the screen off on Del (Keyboard Power, hal.h), Insert on
 *     Backspace, on & the launcher (F20, the HP 200LX's "&..."
 *     key; hal.h), on C the capture key (F21), on V the memo key (F22), and on R and T
 *     a long recording on and off (F23, F24).
 *   - Keys printed with a shifted symbol (+ ! @ # $ % ^ & * ( ) _ and the
 *     Sym layer's ? < > { } | : " ~) carry Shift in the report while held.
 *
 * A key's meaning is taken when it is pressed, so that letting go of Sym
 * or Aa first does not change a key still held. */
#ifndef E200_TAB5KBD_H
#define E200_TAB5KBD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define E200_TAB5KBD_ROWS 5
#define E200_TAB5KBD_COLS 14

typedef struct {
    uint8_t usage[E200_TAB5KBD_ROWS][E200_TAB5KBD_COLS]; /* 0: up */
    bool shifted[E200_TAB5KBD_ROWS][E200_TAB5KBD_COLS];  /* carries Shift */
    bool ctrl, alt, aa, sym;
    bool aa_used;      /* another key went down while Aa was held */
    bool one_shot;     /* Aa tapped: shift the next key */
    bool caps;         /* Caps Lock as this map last toggled it */
    bool caps_tap;     /* a Caps Lock press to send, then its release */
} e200_tab5kbd;

void e200_tab5kbd_init(e200_tab5kbd *k);

/* One event as the keyboard's register 0x20 gives it: bit 7 pressed, bits
 * 6-4 the row, bits 3-0 the column (0xFF is an empty queue). Writes up to
 * two reports to `out` (8 bytes each) and returns how many: 0 when nothing
 * changed, 2 when Caps Lock is tapped (pressed, then released). */
int e200_tab5kbd_event(e200_tab5kbd *k, uint8_t event, uint8_t out[2][8]);

/* Every key up, as when the keyboard goes away. */
void e200_tab5kbd_release_all(e200_tab5kbd *k);

#ifdef __cplusplus
}
#endif

#endif
