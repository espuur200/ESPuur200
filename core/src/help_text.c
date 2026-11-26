/* The apps' help, as books of pages (help.h). Lines are wrapped to the
 * screen; a key and what it does are set two spaces or more apart, so
 * that the text goes on under itself when it wraps. Cross-references are
 * {label|id}. */
#include "e200/help.h"

/* How to use help, in every book (F3). */
#define USING_HELP                                                                         \
    "Tab, Right  The next cross-reference (underlined)\n"                                   \
    "Shift+Tab, Left  The one before\n"                                                    \
    "Enter       Go to the topic chosen\n"                                                 \
    "F8, Backspace  Back to the topic before\n"                                            \
    "F1          The index\n"                                                              \
    "Up, Down    A line\n"                                                                 \
    "PgUp, PgDn  A page (F6, F7)\n"                                                        \
    "Esc, F9     Close help\n"

/* The keys of every app. */
#define SHARED_KEYS                                                                        \
    "Fn+8        Applications (Tab5: Sym+&)\n"                                             \
    "Fn+1, 2, 3  Notes, Terminal, Calc\n"                                                  \
    "Ctrl+F10    The app used last\n"                                                      \
    "Ctrl+Alt++  The display brighter (Ctrl+Alt+- dimmer)\n"

/* ---- Notes ------------------------------------------------------------------ */

static const e200_help_page notes_pages[] = {
    {"index", "Notes Index",
     "{Keys|keys}: every key of the editor.\n"
     "\n"
     "{Menus|menus}, opened with Alt alone or the Menu key.\n"
     "\n"
     "Writing: {Bold and underline|style}, {Promote and demote|outline}, "
     "{Typeover|typeover}, {Words|words}.\n"
     "\n"
     "Finding: {Find and replace|find}, {Goto line|goto}.\n"
     "\n"
     "Notes: {Links and the vault|vault}, {Save As and Insert|files}, "
     "{Unsaved text|recovery}.\n"
     "\n"
     "The screen: {View and margins|view}.\n"
     "\n"
     "Help from the machine: {Text completion|completion}, {Japanese input|japanese}.\n"
     "\n"
     "{How to use help|help}. {About Notes|about}."},
    {"keys", "Keys",
     "F1          Help\n"
     "F2, F3      Bold, underline ({more|style})\n"
     "F4          Find; Shift+F4 again ({more|find})\n"
     "F5          Find and replace\n"
     "F6          Follow the link ({more|vault})\n"
     "F7, F8      Promote, demote ({more|outline})\n"
     "F9          Open a note (Ctrl+O)\n"
     "Shift+F9    Insert a note ({more|files})\n"
     "F10         Save (Ctrl+S)\n"
     "Shift+F10   Save as another name\n"
     "Alt, Menu   The {menus|menus}\n"
     "Ctrl+Q      Close\n"
     "Ins         Typeover ({more|typeover})\n"
     "Ctrl+Left, Ctrl+Right  A word ({more|words})\n"
     "Alt+Left, Alt+Right  Back, forward\n"
     "Ctrl+Z, Ctrl+Y  Undo, redo\n"
     "Ctrl+X, C, V  Cut, copy, paste\n"
     "Ctrl+A      Select all\n"
     "Shift+arrows  Select\n"
     "Ctrl+Home, Ctrl+End  Start, end of the note\n"
     "Ctrl+Space  Japanese input ({more|japanese})\n"
     "Tab         Take the suggestion ({more|completion})\n" SHARED_KEYS},
    {"menus", "Menus",
     "Alt pressed and let go alone, or the Menu key, opens the menu bar. "
     "Alt and a menu's letter opens that menu (Alt+F: File).\n"
     "\n"
     "Left, Right  Along the bar\n"
     "Down, Enter  Open a menu, move in it\n"
     "Letter      The title or item with that letter underlined\n"
     "Enter, F10  Choose\n"
     "Esc, F9     Back, then close\n"
     "\n"
     "File: New, Open, Insert, Files, Save, Save As, Exit, and the last two notes.\n"
     "Edit: Undo, Redo, Cut, Copy, Paste, Delete, Select All, Promote, Demote.\n"
     "View: Character Size, Ctrl Characters, Ruler, Status ({more|view}).\n"
     "Format: Bold, Underline, Margins.\n"
     "Search: Goto Line, Find, Find/Replace, Repeat Last Find, Follow link, Back, Forward.\n"
     "Options: Text completion, Japanese input.\n"
     "\n"
     "A dimmed item cannot be used now; a check mark shows a setting that is on."},
    {"style", "Bold and Underline",
     "F2 makes text bold and F3 underlines it, written in Markdown as **bold** and _underlined_ "
     "(the editor shows _ text underlined).\n"
     "\n"
     "With text selected, the key puts the marks around it, or takes them away if they are "
     "there.\n"
     "\n"
     "With nothing selected, it puts in a pair of marks to type between; at the closing mark, "
     "the same key steps past it. Each is one undo step."},
    {"outline", "Promote and Demote",
     "F7 promotes and F8 demotes a line of the outline:\n"
     "\n"
     "A heading gets one # fewer or more (levels 1 to 6).\n"
     "A list item (-, *, + or 1.) gets one level of indent, a tab, less or more.\n"
     "\n"
     "With a selection, every line it touches, as one undo step. Other lines are left alone."},
    {"typeover", "Typeover",
     "Ins switches typeover on and off; REPLACE shows in the status row while it is on (R "
     "before the line on a short screen).\n"
     "\n"
     "A letter takes the place of the one at the cursor; at the end of a line it is added.\n"
     "Enter       To the start of the next line\n"
     "Backspace   One back, deleting nothing\n"
     "Ctrl+Enter  Break the line\n"
     "\n"
     "See also {Words|words}."},
    {"words", "Words",
     "Ctrl+Right goes to the start of the next word, Ctrl+Left to the start of this one or the "
     "one before. With Shift they select.\n"
     "\n"
     "A word is letters and digits: foo-bar is two words. In Japanese a run of kanji, of "
     "hiragana or of katakana is one. The end of a line is a stop.\n"
     "\n"
     "While a suggestion shows, Ctrl+Right takes its next word instead ({more|completion})."},
    {"find", "Find and Replace",
     "F4 asks what to find. Next (F4, Enter) looks on from the cursor, Prev (F3) back; Case "
     "sensitive tells capitals apart. What is found is selected and its line goes to the top.\n"
     "\n"
     "Shift+F4 finds the same again, without asking.\n"
     "\n"
     "F5 asks what to find and what to put instead, at the foot of the screen:\n"
     "Find Next  F4 or Enter\n"
     "Replace    F5: replace what is found, find the next\n"
     "Replace All  F6: every one from the cursor on, as one undo step\n"
     "\n"
     "The search does not go round past the end: Text not found.\n"
     "\n"
     "In a dialog, Tab moves between fields and buttons, Alt and an underlined letter goes to "
     "one, and Japanese input works in the fields. See also {Goto line|goto}."},
    {"goto", "Goto Line",
     "Search, Goto Line Number in the menus asks for a line and puts it at the top. A number "
     "past the end goes to the last line. The line number is in the status row (Ln)."},
    {"vault", "Links and the Vault",
     "The notes are files in a folder, the vault. A link is [[Note]] or [text](path.md).\n"
     "\n"
     "F6, Ctrl+Enter  Follow the link at the cursor\n"
     "Alt+Left    Back to the note before\n"
     "Alt+Right   Forward again\n"
     "F9          Open a note by part of its name\n"
     "\n"
     "File, Files in the menus shows the folders: Enter opens, Backspace goes up, N makes a "
     "new note. A link to a note that is not there offers to make it.\n"
     "\n"
     "Moving to another note saves this one first."},
    {"files", "Save As and Insert",
     "Shift+F10 saves the note under another name in the vault and goes on with it there. A "
     "name in use asks first; No is chosen unless you choose Yes.\n"
     "\n"
     "Shift+F9 picks another note and puts its text at the cursor, as one undo step.\n"
     "\n"
     "The last two notes you were in are at the foot of the File menu: Alt+F, then 1 or 2."},
    {"recovery", "Unsaved Text",
     "F10 saves the note. Until then a copy of the changes is kept apart from it, a moment after "
     "you stop typing; after a power cut or a reset the note comes back with them, unsaved, and "
     "Recovered shows. Ctrl+Z once goes back to the note as saved.\n"
     "\n"
     "Closing with changes asks: Yes (F3) saves, No (F6) leaves them, Cancel (F9) stays."},
    {"view", "View and Margins",
     "View in the menus:\n"
     "Character Size  The font, 16 to 8 dot, with the columns and rows each gives\n"
     "Ctrl Characters  A mark at each line end\n"
     "Ruler       A ruler over the text\n"
     "Status      The status row on or off\n"
     "\n"
     "Format, Margins sets where lines wrap: 0 is the screen's width. E200_WRAP_COLUMN in the "
     "settings sets it at start."},
    {"completion", "Text Completion",
     "With an API key in the settings, a pause at the end of a line asks a language model for "
     "the next words; they show dimmed after the cursor.\n"
     "\n"
     "Tab         Take all of it\n"
     "Ctrl+Right  Take the next word\n"
     "Esc         Leave it (so does any other key)\n"
     "\n"
     "Options, Text completion in the menus turns it off and on. Nothing is sent while it is "
     "off."},
    {"japanese", "Japanese Input",
     "Ctrl+Space, Ctrl+\\ or the Kana key switches it on and off; あ shows while it is on.\n"
     "\n"
     "Type romaji; Space converts.\n"
     "Space       The next candidate\n"
     "1-9         Pick a candidate\n"
     "Left, Right  Between phrases\n"
     "Shift+Left, Shift+Right  A phrase shorter, longer\n"
     "Enter       Settle the text\n"
     "Esc         Back to the kana\n"
     "F6, F7      Hiragana, katakana\n"
     "Tab         The language model's sentence, when one is offered"},
    {"help", "How to Use Help", USING_HELP},
    {"about", "About Notes",
     "Notes is the editor of the ESP200, a pocket writing device after the HP 200LX. Its "
     "keys and menus follow the 200LX's Memo; its notes are Markdown files in a vault, with "
     "links between them."},
};

const e200_help_book e200_notes_help = {"Notes help", notes_pages,
                                        (int)(sizeof notes_pages / sizeof notes_pages[0])};

/* ---- Calc ------------------------------------------------------------------- */

static const e200_help_page calc_pages[] = {
    {"index", "Calc Index",
     "{Keys|keys}: the calculator's keys.\n"
     "\n"
     "{The stack|stack}, {Registers|registers}, {Number format|format}.\n"
     "\n"
     "{Menus|menus}. {How to use help|help}. {About Calc|about}."},
    {"keys", "Keys",
     "0-9 . e     Type a number (e: exponent)\n"
     "Enter, =    Enter: X copied to Y\n"
     "+ - * /     Y with X\n"
     "%           X% of Y (Y kept)\n"
     "Z           Square root\n"
     "X           1/X\n"
     "L           Change sign\n"
     "C           X and Y swapped\n"
     "V           Roll the stack down\n"
     "B           Last X\n"
     "N, digit    STO: X to a register ({more|registers})\n"
     "M, digit    RCL: a register to X\n"
     "Backspace   Take back, or clear X\n"
     "Del         Clear X\n"
     "F2          Format ({more|format})\n"
     "F3          Clear the stack or registers\n"
     "F5          Registers\n"
     "F7, F8      ->M, RM: register 0\n"
     "F9, F10     M+, M-: register 0\n"
     "Alt, Menu   The {menus|menus}\n"
     "Ctrl+Q      Close\n" SHARED_KEYS},
    {"stack", "The Stack",
     "The calculator works in RPN, as the 200LX's does: a number goes on the stack with Enter, "
     "and an operation takes its numbers from it.\n"
     "\n"
     "X is at the bottom, then Y, Z and T. 3 Enter 4 + gives 7. Typing after an operation "
     "pushes the stack up; after Enter it writes over X.\n"
     "\n"
     "Numbers have 12 digits, exponents to 499. Errors, such as dividing by zero, come in a "
     "box that Enter, Esc or F10 closes."},
    {"registers", "Registers",
     "There are ten registers, 0 to 9.\n"
     "N then a digit stores X there; N, then + - * or /, then a digit does that to the "
     "register with X. M then a digit recalls it.\n"
     "\n"
     "F7 to F10 are the M register, register 0: ->M, RM, M+, M-.\n"
     "\n"
     "F5 shows or hides them; Clear in the menus or F3 then R clears them."},
    {"format", "Number Format",
     "F2, or Options, Number Format in the menus:\n"
     "Fixed       A number of places, 0 to 11\n"
     "Scientific  One digit before the point\n"
     "Engineering  Exponents in threes\n"
     "All         Every digit\n"
     "\n"
     "The format changes only how numbers show; they are kept to 12 digits."},
    {"menus", "Menus",
     "Alt alone or the Menu key opens the bar.\n"
     "\n"
     "File: Exit.\n"
     "Clear: Stack, Registers, Calc Line.\n"
     "Options: Number Format, Show Registers.\n"
     "Quit closes the calculator; Help is this."},
    {"help", "How to Use Help", USING_HELP},
    {"about", "About Calc",
     "Calc is the ESP200's calculator, after the HP 200LX's Calculator in RPN mode, with "
     "decimal numbers of 12 digits. The stack, registers and format are kept when it closes."},
};

const e200_help_book e200_calc_help = {"Calc help", calc_pages,
                                       (int)(sizeof calc_pages / sizeof calc_pages[0])};

/* ---- Terminal --------------------------------------------------------------- */

static const e200_help_page term_pages[] = {
    {"index", "Terminal Index",
     "{Connecting|connect}, {During a session|session}, {Japanese input|japanese}, "
     "{Menus|menus}.\n"
     "\n"
     "{How to use help|help}."},
    {"connect", "Connecting",
     "Type user@host[:port], or an alias from the SSH config (Up and Down pick one).\n"
     "\n"
     "F10, Enter  Connect, or after a session the list again\n"
     "F9, Esc     Close (cancel connecting)\n"
     "F3          Font size\n"
     "F1          Help\n"
     "\n"
     "A new host's key is asked about once and kept; a key that changed is refused. The key "
     "named by E200_SSH_KEY logs in, asking for its passphrase.\n" SHARED_KEYS},
    {"session", "During a Session",
     "Every key goes to the remote side, F1 to F10, Esc and Ctrl+\\ too, but for these:\n"
     "Ctrl+F1     Help\n"
     "Ctrl+F3     The font size\n"
     "Ctrl+F8     End the session\n"
     "Ctrl+F10    The app used last\n"
     "Shift+PgUp, Shift+PgDn  Scroll back\n"
     "Ctrl+Space  Japanese input (or Kana)\n"
     "Ctrl+@      The NUL that Ctrl+Space would send\n"
     "Alt alone, Menu  The {menus|menus}\n"
     "\n"
     "Alt with a key goes to the remote side, as Meta.\n" SHARED_KEYS},
    {"japanese", "Japanese Input",
     "Ctrl+Space or Kana switches it; type romaji.\n"
     "Space       Convert, the next candidate\n"
     "Enter       Send the text\n"
     "F6, F7      Hiragana, katakana\n"
     "Esc         Back to the kana"},
    {"menus", "Menus",
     "Alt alone or the Menu key opens the bar.\n"
     "\n"
     "Session: End Session.\n"
     "View: Font Size.\n"
     "Quit closes the terminal (asking first while a session runs); Help is this."},
    {"help", "How to Use Help", USING_HELP},
};

const e200_help_book e200_term_help = {"Terminal help", term_pages,
                                       (int)(sizeof term_pages / sizeof term_pages[0])};

/* ---- Applications ----------------------------------------------------------- */

static const e200_help_page launcher_pages[] = {
    {"index", "Applications",
     "The apps, as the 200LX's Application Manager shows them.\n"
     "\n"
     "Arrows      Choose\n"
     "Enter, F5   Open\n"
     "Letter      Open the app with that letter underlined\n"
     "F6          Close the app chosen (asking about unsaved work)\n"
     "Esc, F9     Back to the app used last\n"
     "Alt, Menu   The menus: Application (Open, Close), Quit, Help\n"
     "\n"
     "Apps stay open behind one another; a closed one starts afresh.\n" SHARED_KEYS "\n"
     "{How to use help|help}."},
    {"help", "How to Use Help", USING_HELP},
};

const e200_help_book e200_launcher_help = {
    "Applications help", launcher_pages,
    (int)(sizeof launcher_pages / sizeof launcher_pages[0])};
