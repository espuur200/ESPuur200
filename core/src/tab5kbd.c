#include "e200/tab5kbd.h"

#include <string.h>

/* A key's US usage, and whether it needs Shift. */
typedef struct {
    uint8_t usage;
    bool shift;
} key;

#define K(u)  {(u), false}
#define S(u)  {(u), true}
#define NONE  {0, false}

/* HID usages (USB HID Usage Tables, keyboard page). */
enum {
    U_A = 0x04, U_B, U_C, U_D, U_E, U_F, U_G, U_H, U_I, U_J, U_K, U_L, U_M,
    U_N, U_O, U_P, U_Q, U_R, U_S, U_T, U_U, U_V, U_W, U_X, U_Y, U_Z,
    U_1 = 0x1E, U_2, U_3, U_4, U_5, U_6, U_7, U_8, U_9, U_0,
    U_ENTER = 0x28, U_ESC, U_BACKSPACE, U_TAB, U_SPACE, U_MINUS, U_EQUAL,
    U_LBRACKET, U_RBRACKET, U_BACKSLASH,
    U_SEMICOLON = 0x33, U_QUOTE, U_GRAVE, U_COMMA, U_DOT, U_SLASH, U_CAPS,
    U_F1 = 0x3A,
    U_INSERT = 0x49, U_HOME, U_PGUP, U_DELETE, U_END, U_PGDN,
    U_RIGHT = 0x4F, U_LEFT, U_DOWN, U_UP,
    U_F17 = 0x6C, /* App5: Notes' conversation with Hermes */
    U_F20 = 0x6F, /* the launcher, the HP 200LX's "&..." key */
    U_F21 = 0x70, /* the capture key */
    U_F22 = 0x71, /* the memo key */
    U_F23 = 0x72, /* recording on, off */
    U_F24 = 0x73,
    U_POWER = 0x66 /* Keyboard Power: the screen off now */
};

#define F(n) K(U_F1 + (n) - 1)

/* The matrix as M5Stack's firmware (user_keyboard_handle.c) names it; the
 * modifier keys are handled apart and have no usage here. */
static const key base[E200_TAB5KBD_ROWS][E200_TAB5KBD_COLS] = {
    {K(U_ESC), K(U_1), K(U_2), K(U_3), K(U_4), K(U_5), K(U_6), K(U_7), K(U_8), K(U_9), K(U_0),
     K(U_MINUS), S(U_EQUAL), K(U_DELETE)},
    {K(U_GRAVE), S(U_1), S(U_2), S(U_3), S(U_4), S(U_5), S(U_6), S(U_7), S(U_8), S(U_9), S(U_0),
     K(U_LBRACKET), K(U_RBRACKET), K(U_BACKSLASH)},
    {K(U_TAB), K(U_Q), K(U_W), K(U_E), K(U_R), K(U_T), K(U_Y), K(U_U), K(U_I), K(U_O), K(U_P),
     K(U_SEMICOLON), K(U_QUOTE), K(U_BACKSPACE)},
    {NONE /* Sym */, NONE /* Aa */, K(U_A), K(U_S), K(U_D), K(U_F), K(U_G), K(U_H), K(U_J),
     K(U_K), K(U_L), K(U_UP), S(U_MINUS), K(U_ENTER)},
    {NONE /* Ctrl */, NONE /* Alt */, K(U_Z), K(U_X), K(U_C), K(U_V), K(U_B), K(U_N), K(U_M),
     K(U_DOT), K(U_LEFT), K(U_DOWN), K(U_RIGHT), K(U_SPACE)},
};

/* With Sym held; NONE where the key is as without it. */
static const key sym[E200_TAB5KBD_ROWS][E200_TAB5KBD_COLS] = {
    {NONE, F(1), F(2), F(3), F(4), F(5), F(6), F(7), F(8), F(9), F(10), F(11), F(12),
     K(U_POWER) /* Del: the screen off */},
    {S(U_GRAVE), S(U_SLASH), NONE, NONE, NONE, K(U_F17) /* %: the conversation */, NONE,
     K(U_F20), K(U_SLASH), S(U_COMMA),
     S(U_DOT), S(U_LBRACKET), S(U_RBRACKET), S(U_BACKSLASH)},
    {NONE, NONE, NONE, NONE, K(U_F23) /* R: recording on */, K(U_F24) /* T: off */, NONE, NONE,
     NONE, NONE, NONE, S(U_SEMICOLON), S(U_QUOTE), K(U_INSERT) /* Backspace */},
    {NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE, K(U_PGUP), K(U_EQUAL),
     NONE},
    {NONE, NONE, NONE, NONE, K(U_F21) /* C: capture */, K(U_F22) /* V: memo */, NONE, NONE, NONE, K(U_COMMA),
     K(U_HOME), K(U_PGDN), K(U_END), NONE},
};

#define ROW_SYM 3
#define COL_SYM 0
#define ROW_AA  3
#define COL_AA  1
#define ROW_CTRL 4
#define COL_CTRL 0
#define ROW_ALT 4
#define COL_ALT 1

#define MOD_CTRL  0x01
#define MOD_SHIFT 0x02
#define MOD_ALT   0x04

void e200_tab5kbd_init(e200_tab5kbd *k)
{
    memset(k, 0, sizeof *k);
}

void e200_tab5kbd_release_all(e200_tab5kbd *k)
{
    bool caps = k->caps;
    e200_tab5kbd_init(k);
    k->caps = caps;
}

static void make_report(const e200_tab5kbd *k, uint8_t extra, uint8_t r[8])
{
    memset(r, 0, 8);
    bool shift = k->aa;
    int n = 0;
    if (extra) r[2 + n++] = extra;
    for (int row = 0; row < E200_TAB5KBD_ROWS; row++)
        for (int col = 0; col < E200_TAB5KBD_COLS; col++) {
            if (!k->usage[row][col]) continue;
            if (k->shifted[row][col]) shift = true;
            if (n < 6) r[2 + n++] = k->usage[row][col];
        }
    r[0] = (uint8_t)((k->ctrl ? MOD_CTRL : 0) | (k->alt ? MOD_ALT : 0) | (shift ? MOD_SHIFT : 0));
}

int e200_tab5kbd_event(e200_tab5kbd *k, uint8_t event, uint8_t out[2][8])
{
    const bool down = (event & 0x80) != 0;
    const int row = (event >> 4) & 0x07, col = event & 0x0F;
    if (event == 0xFF || row >= E200_TAB5KBD_ROWS || col >= E200_TAB5KBD_COLS) return 0;

    if (down && k->aa && !(row == ROW_AA && col == COL_AA)) k->aa_used = true;

    if (row == ROW_CTRL && col == COL_CTRL) {
        k->ctrl = down;
    } else if (row == ROW_ALT && col == COL_ALT) {
        k->alt = down;
    } else if (row == ROW_SYM && col == COL_SYM) {
        k->sym = down;
    } else if (row == ROW_AA && col == COL_AA) {
        if (down) {
            if (!k->aa) k->aa_used = false;
            k->aa = true;
        } else if (k->aa) {
            k->aa = false;
            if (!k->aa_used) {
                if (k->caps) {
                    k->caps = false;
                    k->one_shot = false;
                    k->caps_tap = true;
                } else if (k->one_shot) {
                    k->one_shot = false;
                    k->caps = true;
                    k->caps_tap = true;
                } else {
                    k->one_shot = true;
                }
            }
        }
    } else if (down) {
        key m = base[row][col];
        if (k->sym && sym[row][col].usage) m = sym[row][col];
        k->usage[row][col] = m.usage;
        k->shifted[row][col] = m.shift || k->one_shot;
        k->one_shot = false;
    } else {
        k->usage[row][col] = 0;
        k->shifted[row][col] = false;
    }

    if (k->caps_tap) {
        k->caps_tap = false;
        make_report(k, U_CAPS, out[0]);
        make_report(k, 0, out[1]);
        return 2;
    }
    make_report(k, 0, out[0]);
    return 1;
}
