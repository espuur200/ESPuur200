#include "e200/hal.h"

const char *e200_key_name(e200_key key)
{
    switch (key) {
    case E200_KEY_NONE: return "None";
    case E200_KEY_CHAR: return "Char";
    case E200_KEY_ENTER: return "Enter";
    case E200_KEY_ESC: return "Esc";
    case E200_KEY_BACKSPACE: return "Backspace";
    case E200_KEY_TAB: return "Tab";
    case E200_KEY_DELETE: return "Delete";
    case E200_KEY_INSERT: return "Insert";
    case E200_KEY_UP: return "Up";
    case E200_KEY_DOWN: return "Down";
    case E200_KEY_LEFT: return "Left";
    case E200_KEY_RIGHT: return "Right";
    case E200_KEY_HOME: return "Home";
    case E200_KEY_END: return "End";
    case E200_KEY_PAGE_UP: return "PgUp";
    case E200_KEY_PAGE_DOWN: return "PgDn";
    case E200_KEY_MENU: return "Menu";
    case E200_KEY_F1: return "F1";
    case E200_KEY_F2: return "F2";
    case E200_KEY_F3: return "F3";
    case E200_KEY_F4: return "F4";
    case E200_KEY_F5: return "F5";
    case E200_KEY_F6: return "F6";
    case E200_KEY_F7: return "F7";
    case E200_KEY_F8: return "F8";
    case E200_KEY_F9: return "F9";
    case E200_KEY_F10: return "F10";
    case E200_KEY_APPS: return "Apps";
    case E200_KEY_APP1: return "App1";
    case E200_KEY_APP2: return "App2";
    case E200_KEY_APP3: return "App3";
    case E200_KEY_APP4: return "App4";
    case E200_KEY_APP5: return "App5";
    case E200_KEY_APP6: return "App6";
    case E200_KEY_APP7: return "App7";
    case E200_KEY_CAPTURE: return "Capture";
    case E200_KEY_MEMO: return "Memo";
    case E200_KEY_REC_ON: return "RecOn";
    case E200_KEY_REC_OFF: return "RecOff";
    case E200_KEY_KANA: return "Kana";
    case E200_KEY_SCREEN_OFF: return "ScreenOff";
    case E200_KEY_STANDBY: return "Standby";
    case E200_KEY_POINTER: return "Pointer";
    case E200_KEY_QUIT: return "Quit";
    }
    return "?";
}
