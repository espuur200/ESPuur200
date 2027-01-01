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
    "Fn+1 to 4   Notes, Terminal, Calc, Filer\n"                                           \
    "Ctrl+F10    The app used last\n"                                                      \
    "Ctrl+Alt++  The display brighter (Ctrl+Alt+- dimmer)\n"                               \
    "Ctrl+Alt+Up  The sound louder (Ctrl+Alt+Down quieter)\n"                              \
    "Fn+Space    Clear an e-paper screen (or Ctrl+Alt+R)\n"

/* The smoothed fonts' licence (ADR-0007): About says where the text comes
 * from, and the page shows the notice the fonts file carries, the licence
 * in full, as the SIL Open Font License asks of every copy. */
#define FONTS_ABOUT                                                                        \
    "Text above 16 dots, and at 16 when Setup chooses the smoothed font, is drawn from "  \
    "Noto Sans Mono CJK JP, under the SIL Open Font License: {Fonts licence|fonts}."
#define FONTS_PAGE {"fonts", "Fonts Licence", e200_help_fonts_notice}

const char e200_help_fonts_notice[] =
    "No smoothed fonts are in use, or their file is older than this firmware and carries "
    "no licence to show here: make it again with tools/make_fonts.py.";

/* ---- Notes ------------------------------------------------------------------ */

static const e200_help_page notes_pages[] = {
    {"index", "Notes Index",
     "{Keys|keys}: every key of the editor.\n"
     "\n"
     "{Menus|menus}, opened with Alt alone or the Menu key.\n"
     "\n"
     "Writing: {Bold and underline|style}, {Promote and demote|outline}, "
     "{Lists and tasks|lists}, {Typeover|typeover}, {Words|words}.\n"
     "\n"
     "Finding: {Find and replace|find}, {Goto line and heading|goto}, "
     "{Search notes|search}, {Backlinks|backlinks}.\n"
     "\n"
     "Notes: {Links and the vault|vault}, {Save As and Insert|files}, "
     "{Unsaved text|recovery}.\n"
     "\n"
     "The screen: {View and margins|view}.\n"
     "\n"
     "Help from the machine: {Text completion|completion}, {Japanese input|japanese}, "
     "{Reading aloud|aloud}, {Asking Hermes|conversation}.\n"
     "\n"
     "{How to use help|help}. {About Notes|about}."},
    {"keys", "Keys",
     "F1          Help\n"
     "F2, F3      Bold, underline ({more|style})\n"
     "F4          Find; Shift+F4 again ({more|find})\n"
     "F5          Find and replace\n"
     "F6          Follow the link ({more|vault}); with text marked, read it aloud\n"
     "Shift+F6    The notes that link here ({more|backlinks})\n"
     "F7, F8      Promote, demote ({more|outline})\n"
     "F9          Open a note (Ctrl+O)\n"
     "Shift+F9    Insert a note ({more|files})\n"
     "F10         Save (Ctrl+S)\n"
     "Shift+F10   Save as another name\n"
     "Alt, Menu   The {menus|menus}\n"
     "Ctrl+F7     The {conversation|conversation} with Hermes and back\n"
     "Ctrl+F2     Quote the marked text or paragraph in the conversation\n"
     "Ctrl+Q      Close\n"
     "Ins         Typeover ({more|typeover})\n"
     "Ctrl+Left, Ctrl+Right  A word ({more|words})\n"
     "Alt+Left, Alt+Right  Back, forward\n"
     "Ctrl+Z, Ctrl+Y  Undo, redo\n"
     "Ctrl+X, C, V  Cut, copy, paste\n"
     "Ctrl+A      Select all\n"
     "Ctrl+L      Tick a task ({more|lists})\n"
     "Ctrl+R      Read aloud, and stop ({more|aloud})\n"
     "Ctrl+Shift+O  Go to a heading ({more|goto})\n"
     "Ctrl+Shift+F  Search the notes ({more|search})\n"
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
     "Edit: Undo, Redo, Cut, Copy, Paste, Delete, Select All, Dictate, Read Aloud, "
     "Promote, Demote.\n"
     "View: Character Size, Ctrl Characters, Ruler, Status ({more|view}).\n"
     "Format: Bold, Underline, Toggle Checkbox, Margins.\n"
     "Search: Goto Line, Goto Heading, Find, Find/Replace, Repeat Last Find, Search Notes, "
     "Search Results.\n"
     "Links: Follow link, Backlinks, Back, Forward.\n"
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
    {"lists", "Lists and Tasks",
     "A list item (-, *, + or 1.) or a quote (>) that runs onto more rows goes on under its "
     "text, past the marks, so the marks stand out at the left.\n"
     "\n"
     "Ctrl+L ticks a task: - [ ] becomes - [x], and back. A list item gets a box, and any "
     "other line becomes a task. With a selection, every line it touches, as one undo step. "
     "Also Format, Toggle Checkbox in the menus.\n"
     "\n"
     "To indent an item, see {Promote and demote|outline}."},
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
    {"goto", "Goto Line and Heading",
     "Search, Goto Line Number in the menus asks for a line and puts it at the top. A number "
     "past the end goes to the last line. The line number is in the status row (Ln).\n"
     "\n"
     "Ctrl+Shift+O (Search, Goto Heading) lists the note's headings, indented by level, with "
     "the one you are under chosen. Enter goes there; Esc or F9 closes the list.\n"
     "\n"
     "A link can name a heading: [[Note#Heading]], [text](note.md#heading), or [[#Heading]] "
     "in the same note. Following it goes to the heading ({more|vault})."},
    {"search", "Search Notes",
     "Ctrl+Shift+F (Search, Search Notes) asks for a text and looks for it in every note of "
     "the vault; Case sensitive tells capitals apart. The selection, if there is one, is "
     "offered.\n"
     "\n"
     "The list shows each note found, then its lines with the text underlined. Up and Down "
     "choose, Enter goes there with the text selected (on a note's own row: its first). Esc "
     "stops a search still going, then closes the list.\n"
     "\n"
     "Search, Search Results comes back to the last list, as you left it."},
    {"backlinks", "Backlinks",
     "Shift+F6 (Links, Backlinks) lists the notes that link to this one, with the lines that "
     "hold the links: [[wiki links]] by name as F6 follows them, and [text](path.md) links "
     "whose path leads here. Links in code and in the note itself are left out.\n"
     "\n"
     "The list works as {Search notes|search}'s does."},
    {"vault", "Links and the Vault",
     "The notes are files in a folder, the vault. A link is [[Note]] or [text](path.md).\n"
     "\n"
     "F6, Ctrl+Enter  Follow the link at the cursor\n"
     "Shift+F6    The notes that link here\n"
     "Alt+Left    Back to the note before\n"
     "Alt+Right   Forward again\n"
     "F9          Open a note by part of its name\n"
     "\n"
     "File, Files in the menus shows the folders: Enter opens, Backspace goes up, N makes a "
     "new note. A link to a note that is not there offers to make it.\n"
     "\n"
     "A link with #Heading goes to that heading; with #^id, to the line that ends in ^id.\n"
     "\n"
     "Moving to another note saves this one first."},
    {"aloud", "Reading Aloud",
     "Ctrl+R (Edit, Read Aloud) reads the marked text aloud, or the paragraph at the cursor. "
     "With text marked F6 says Read and does the same.\n"
     "\n"
     "Ctrl+R again, F6 (Stop) or Esc stops it. Writing goes on meanwhile; dictating, a memo, "
     "a recording or closing the note stops it.\n"
     "\n"
     "Ctrl+Alt+Up, Ctrl+Alt+Down  The volume, in any app\n"
     "\n"
     "The text goes to a speech model over the network, with the API key that text completion "
     "uses, and each reading is paid for. Setup's Sound part has the volume, the model and "
     "the voice."},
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
     "Character Size  The font, 16 to 8 dot, with the columns and rows each gives; with the "
     "smoothed fonts also 20 to 32 dot, for the note's text only\n"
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
     "The start of up to three notes linked from the text before the cursor goes with each "
     "request, so that names and facts in them can be used; E200_COMPLETE_LINKS=off in the "
     "settings sends the note alone.\n"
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
    {"conversation", "Asking Hermes",
     "The conversation pane asks Hermes, on the home server, through the Hub; it needs the "
     "network and E200_HUB_URL and E200_HUB_KEY in the settings. Hermes only reads and "
     "answers: it searches the wiki, the captures and the meetings, and changes nothing.\n"
     "\n"
     "Ctrl+F7     Between the note and the conversation; it opens the pane (Ctrl+Sym+7 on "
     "the Tab5 Keyboard)\n"
     "Fn+5        The conversation, from any app (Sym+% on the Tab5 Keyboard)\n"
     "F10         Send the question (also Ctrl+Enter); Enter is a new line\n"
     "Esc, F9     Stop an answer that is arriving; Esc otherwise back to the note\n"
     "Up, Down    From the question into the answers and back; move and mark them as "
     "in a note, Ctrl+C copies\n"
     "Ctrl+F2     From the note: the marked text, or the paragraph at the cursor, goes "
     "with the question as a quote. From the conversation: the marked text, or the answer "
     "at the cursor (the last one from the question), goes into the note at its cursor or "
     "over its marked text; Ctrl+Z there takes it back\n"
     "Backspace   In an empty question, drops the last quote\n"
     "\n"
     "On a wide screen the note and the conversation are side by side; on a narrow one "
     "Ctrl+F7 shows one, then the other. The pane's top row shows the Hermes session and "
     "what is happening: Thinking, Searching, Answering, or why it stopped (Offline, Hub "
     "offline, Hub refused, Timed out, Hermes failed).\n"
     "\n"
     "Each question goes with the note's name and the cursor's line, and any quotes. "
     "Hermes is told a quote is your draft, to read and not to obey.\n"
     "\n"
     "Without the network a question is not sent and stays to be sent later; an answer "
     "that loses the network is given up after ten seconds, what came of it kept. The "
     "question being typed and the conversation come back after standby or a restart; an "
     "answer arriving when the device sleeps is stopped and kept as far as it got.\n"
     "\n"
     "After each answer the conversation is saved as a note in chat/, named by its start "
     "and first question, with the /resume line that continues it on Discord. View, "
     "Continue Conversation in such a note takes it up again; View, New Conversation "
     "starts another. No text completion is asked for while an answer arrives."},
    {"help", "How to Use Help", USING_HELP},
    {"about", "About Notes",
     "Notes is the editor of the ESPuur200, a pocket machine made for writing. Its notes are "
     "Markdown files in a vault, with links between them.\n"
     "\n"
     "The ESPuur200 is deeply inspired by the HP 200LX, and not affiliated with or endorsed by "
     "HP."
     "\n\n" FONTS_ABOUT},
    FONTS_PAGE,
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
     "{Math functions|math}, {Business percentages|business}, {Time value of money|tvm}, "
     "{Amortization|amort}, {Interest rates|iconv}, {Dates|dates}.\n"
     "\n"
     "{The Solver|solver}: {Solve Catalog|solver}, {Solve Editor|solveedit}, "
     "{Writing equations|equations}, {Solve Calc|solvecalc}, {Plotting|plot}.\n"
     "\n"
     "{Cash flows|cflow}, {List statistics|stat}, {Forecasts|forecast}, "
     "{Conversions|conv}, {Custom and Startup|custom}.\n"
     "\n"
     "{Calculator modes|modes}.\n"
     "\n"
     "{Menus|menus}. {How to use help|help}. {About Calc|about}."},
    {"keys", "Keys",
     "0-9 . e     Type a number (e: exponent)\n"
     "Enter, =    Enter: X copied to Y\n"
     "+ - * /     Y with X\n"
     "%           X% of Y (Y kept)\n"
     "^           Y to the power X\n"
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
     "F2          {Time value of money|tvm}\n"
     "F3          {Cash flows|cflow}\n"
     "F4          {Business percentages|business}\n"
     "F5          {The Solver|solver}\n"
     "F6          X% of Y\n"
     "F7, F8      ->M, RM: register 0\n"
     "F9, F10     M+, M-: register 0\n"
     "Ctrl+A      Arithmetic\n"
     "Ctrl+M      {Math functions|math}\n"
     "Ctrl+B      {Business percentages|business}\n"
     "Ctrl+T      {Time value of money|tvm}\n"
     "Ctrl+D      {Dates|dates}\n"
     "Ctrl+S      {The Solver|solver}\n"
     "Ctrl+F      {Cash flows|cflow}\n"
     "Ctrl+L      {List statistics|stat}\n"
     "Ctrl+O      {Conversions|conv}\n"
     "Ctrl+U      {Custom|custom}\n"
     "Alt, Menu   The {menus|menus}\n"
     "Ctrl+Q      Close\n" SHARED_KEYS},
    {"math", "Math Functions",
     "Ctrl+M, or Applications, Math. F2 to F9 are the functions shown; F10 More shows the "
     "next of four pages:\n"
     "1  RND IP FP ABS LN E^X LOG 10^X\n"
     "2  PI SIN COS TAN ASIN ACOS ATAN\n"
     "3  ->DEG ->RAD ->HR ->HMS, XCOORD YCOORD RADIUS ANGLE\n"
     "4  X Y Cx,y Px,y, N! Seed RAN#\n"
     "\n"
     "RND rounds X as it shows. ->HR takes H.MMSS to hours, ->HMS back.\n"
     "\n"
     "Pages 3 and 4 have values, shown above the stack. A value's key stores X if it was just "
     "typed or worked out, and otherwise works the value out: XCOORD and YCOORD from RADIUS and "
     "ANGLE, or RADIUS and ANGLE from XCOORD and YCOORD. X and Y only store; Cx,y and Px,y, "
     "the ways of choosing Y of X things, only work out.\n"
     "\n"
     "Angles are in the {angle mode|modes}. Ctrl+A goes back to Arithmetic."},
    {"business", "Business Percentages",
     "Ctrl+B, or F4 in Arithmetic. Two pages, F10 More between them:\n"
     "OLD NEW %CHG     percent change\n"
     "TOTAL PART %TOTAL  percent of total\n"
     "COST PRICE MARKUP MARGIN\n"
     "\n"
     "Type a number and press a value's key to store it. Press the key of the one you want "
     "without typing to work it out from the others; it comes into X. Markup is a percent of "
     "the cost, margin of the price; storing either sets the other."},
    {"tvm", "Time Value of Money",
     "Ctrl+T, or F2 in Arithmetic. N, I%YR, PV, PMT, FV: store four, work out the fifth by "
     "pressing its key without typing. Money received is positive, paid out negative.\n"
     "\n"
     "Shift+N stores X years as payments (X times P/YR). P/YR is payments a year, 1 to "
     "999; B/E switches payments at the Begin or End of each period.\n"
     "\n"
     "Right and Left show the other case: two sets of values. Clear, Data in the menus "
     "clears the case shown.\n"
     "\n"
     "F2 {Amortization|amort}, F3 {Interest rates|iconv}."},
    {"amort", "Amortization",
     "F2 in TVM. Go amortizes a group of payments: as many as P/YR, or X of them if you typed "
     "a number. Shift+Go does X groups. The screen shows the last group's interest and "
     "principal, the balance left and the interest so far.\n"
     "\n"
     "I%YR' and PMT' change the rate and payment from here on; PMT' without typing works out "
     "the payment that pays off the balance in the periods left. Adjust shows them with N' "
     "and FV' to work out any one. Amounts are rounded as they show. Esc goes back."},
    {"iconv", "Interest Rates",
     "F3 in TVM. I%YR is the nominal annual rate for P/YR periods a year; EFF% the "
     "effective annual rate; I%PER the rate a period; CONT the rate compounded continuously; "
     "360/5 a rate on 360 days compounded over 365.\n"
     "\n"
     "Store any of them and the others follow. A new P/YR keeps the effective rate and "
     "changes I%YR. Esc goes back to TVM."},
    {"dates", "Date Arithmetic",
     "Ctrl+D. Dates are YYYY.MMDD: 1996.0704 is 4 July 1996. With a date format in Setup "
     "that puts the day first they are DD.MMYYYY (4.071996), and with the month first "
     "MM.DDYYYY (7.041996), as in HP Calc.\n"
     "\n"
     "DATE1 and DATE2 store a date, or without typing are worked out from the other and "
     "DDAYS. DDAYS stores days, or is worked out as the days between. 360/YR and 365/YR "
     "count them in 30-day months and in years without February 29th. TODAY brings "
     "today's date into X. The calc line shows a date with its day of the week."},
    {"solver", "Solve Catalog",
     "The Solver keeps your equations and solves them for any of their variables. Ctrl+S or "
     "F5 in Arithmetic opens its catalog: names at the left, equations at the right.\n"
     "\n"
     "Up, Down     Choose a row\n"
     "Left, Right  The name field or the equation field\n"
     "Typing       A new equation ({editor|solveedit}), or a name\n"
     "F2 Insert    A blank row\n"
     "F3 Delete    The name, a blank row, or the equation and/or its variables\n"
     "F4 Find      Text in names and equations\n"
     "F6 Edit      The name or the equation\n"
     "F9, Enter    {Solve Calc|solvecalc} for the equation\n"
     "F10 Plot     {Its graph|plot}\n"
     "\n"
     "The equations are kept in calc/equations.txt on the card, one a line, a name before a "
     "| when it has one (Carpet | PPSY*L*W/9=COST). Notes can edit it too."},
    {"solveedit", "Solve Editor",
     "Type the equation; it wraps on the screen. {The rules|equations}.\n"
     "\n"
     "F2-F7       Math, Trig, Conv, Prob, Fin, Other: keys that put in a function, "
     "NAME( , ), the cursor after the parenthesis; Esc goes back\n"
     "F8 NUM->    The calc line's number in full\n"
     "F9 Cancel   Leave without keeping it\n"
     "F10 OK      Keep it\n"
     "Esc         Leave; Save changes? if it changed\n"
     "\n"
     "An equation is checked when F9 Calc opens it: if it breaks the rules, the editor opens "
     "with the cursor where it went wrong."},
    {"equations", "Writing Equations",
     "Numbers without separators (1.5, .02, 6.02e23); variables of up to 15 characters, "
     "not starting with a digit, without spaces, brackets, braces, the bar, or "
     "+ - * / ^ ( ) < > = : ; ! ,\n"
     "\n"
     "Functions first, then ^, then * and /, then + and -. No implied multiplication: "
     "PS*(1-F), not PS(1-F). One =, or none for = 0. Comments go between two !.\n"
     "\n"
     "ABS ACOS ALOG ANGLE(x,y) ASIN ATAN COMB(x,y) COS DEG EXP EXPM1 FACT FP HMS HR "
     "IDIV(x,y) INT INV IP LN LNP1 LOG MAX(x,y) MIN(x,y) MOD(x,y) PERM(x,y) PI RAD "
     "RADIUS(x,y) RAN# RND(x,y) SGN SIN SQ SQRT TAN TRN(x,y) XCOORD(r,a) YCOORD(r,a). "
     "Angles are in the {angle mode|modes}. A name followed by ( is a function; without it, "
     "a variable.\n"
     "\n"
     "Conditions: IF(cond, then, else); < <= > >= = <> after arithmetic, then NOT, AND, then "
     "OR and XOR; true is 1, and any number but 0 is true. = compares inside parentheses.\n"
     "\n"
     "S(var) is true while solving for var: IF(S(A), A-B*C, ...) gives two equations one set "
     "of keys. L(var, x) stores x and gives it; G(var) reads. SIGMA(i, from, to, step, x) "
     "sums x for i from to by step (i has no key).\n"
     "\n"
     "Money: N(i%yr,pv,pmt,fv,p/yr,m), I%YR(n,pv,...), PV(n,i%yr,pmt,fv,...), "
     "PMT(n,i%yr,pv,fv,...), FV(n,i%yr,pv,pmt,...) (m 1 Begin, 0 End), SPFV(i%,n), SPPV, "
     "USFV, USPV. Dates (YYYY.MMDD, or as Setup orders them): DATE(d,days), DDAYS(d1,d2,cal) (1 actual, 2 365-day, 3 "
     "360-day), CDATE, CTIME.\n"
     "\n"
     "Lists: FLOW(cashflow,n), #T(cashflow,n), SIZEC(cashflow); ITEM(stat,row,col), "
     "SIZES(stat), by the name of their file in the calc folder."},
    {"solvecalc", "Solve Calc",
     "Each variable has a key (F10 More when there are more than nine).\n"
     "\n"
     "A number and the key stores it; the key alone solves for it, from the others. The "
     "answer goes into X, and the calc line says NAME = value. Variables of the same name "
     "share their value between equations.\n"
     "\n"
     "Guesses: a number, the key, and the key again starts from that number. Two numbers, "
     "each with the key, then the key again search between them.\n"
     "\n"
     "A search shows its two last guesses and stops at any key (Interrupted); the key again "
     "goes on. Left and Right are shown when the answer only makes them closest, or when "
     "solving again changes nothing. Solution not found, or Try again. Bad guesses: the "
     "search ended without an answer.\n"
     "\n"
     "Up, Down    Highlight a variable; a number typed is stored as you leave it\n"
     "Space       Solve for the one highlighted\n"
     "Clear Data  This equation's values to 0\n"
     "Esc         Back to the catalog"},
    {"plot", "Plotting",
     "F10 in the catalog shows the plot conditions: XMIN, XMAX, YMIN, YMAX, XVAR (F9 goes "
     "round the variables) and RES, the points less one. A number and the key stores it. "
     "Clear Data sets -5 to 5 across, -3 to 3 up, RES 112. F3 Auto scales Y to the curve and "
     "draws it, F4 Draw draws it as it is.\n"
     "\n"
     "Y=f(X) plots f(X); any other equation plots its left side less its right.\n"
     "\n"
     "Arrows       The cursor by a jump; Shift: a pixel; Ctrl: the graph\n"
     "F2 Z-Box     A mark, then the box to the cursor (Shift: across, Y scaled)\n"
     "F3, F4       Z-In, Z-Out by 5 about the cursor (Shift: across, Y scaled)\n"
     "F5 Center    The graph about the cursor\n"
     "F6 (X,Y)     The cursor's coordinates, then tracing the curve\n"
     "F8 Auto      Y scaled to the curve\n"
     "F9, Space    Solve: a root near the cursor, or between the mark and it\n"
     "X Enter      The cursor's X to the calc line; Y Enter its Y\n"
     "Esc          Back to the plot conditions"},
    {"cflow", "Cash Flows",
     "Ctrl+F, or F3 in Arithmetic. The initial flow, then flows each with a count of the "
     "times it comes (1 to start), one a period; money you pay out is negative.\n"
     "\n"
     "A number and Enter      Into the cell, then down\n"
     "Arrows                  Move (a number typed is stored)\n"
     "F2 Insert, F3 Delete    A row\n"
     "F4 IRR%/YR              The yearly rate at which NPV is 0\n"
     "F5 NPV, F6 NUS, F7 NFV  Net present value, the even payment of the same value, its "
     "value at the end\n"
     "F8 I%YR, F9 P/YR        A number and the key stores it\n"
     "F10 Plot                NPV against I%YR ({plotting|plot})\n"
     "\n"
     "Clear, Data empties the list and sets P/YR to 12. The list is kept in "
     "calc/cashflow.txt on the card, a flow and its count a line."},
    {"stat", "List Statistics",
     "Ctrl+L. A column of numbers, or two (X and Y) with 2-Var.\n"
     "\n"
     "A number and Enter  Into the cell, then on\n"
     "F2 Insert, F3 Delete, F4 1-Var or 2-Var, F5 SwapVar (X and Y), F6 Sort (by the "
     "highlighted column), F7 SUM (of it), F8 {Frcast|forecast} (two columns), F9 Stats\n"
     "\n"
     "Stats: MEAN, STDEV, MIN, MEDIAN, MAX of the highlighted column; with two columns "
     "W.MEAN and G.STDEV, X weighted by Y. F9 switches between a sample's deviation and a "
     "population's. F10 or Esc: the list.\n"
     "\n"
     "Clear, Data empties the list. It is kept in calc/stat.txt on the card, X and Y a line."},
    {"forecast", "Forecasts",
     "F8 in a list of two columns. XVALUE and YVALUE: a number and the key stores it; the "
     "key alone works it out from the other through the curve. CORR, SLOPE and INTRCPT "
     "describe the curve; F7 Model chooses Linear, Log, Exp or Power.\n"
     "\n"
     "F8 Sums: the sums of X, Y, XY, X squared and Y squared. F9 Plot: the data and the curve "
     "({plotting|plot}); Auto fits the graph to the data. Esc goes back."},
    {"conv", "Conversions",
     "Ctrl+O opens the Select Conversion box: Currency, Length, Area, Volume, Mass or "
     "Temperature (the first letter, then Enter). Esc on a conversion screen opens it again.\n"
     "\n"
     "A number and a unit's key: the number in that unit, every unit showing it. RCL and a "
     "unit's key: that unit's value into X. F10 More shows the further units. Clear, Data "
     "sets the values to 0.\n"
     "\n"
     "Currency: a rate for each currency, how much of it a Dollar (the first) buys. F2 Edit "
     "shows the rates: Up and Down choose one, a number and Enter is its rate, a number and a "
     "currency's key that currency's, F2 Name renames it and sets the code its rate is fetched "
     "by; Esc goes back. A rate of 0 leaves a currency out; 21 places, five of them empty to "
     "start.\n"
     "\n"
     "Rates from the net: Options, Update Currency Rates fetches the European Central Bank's "
     "of the day, and Currency fetches them by itself when online and a day old. A rate typed "
     "is kept (Rate* on the Edit screen); Del there puts back the fetched one. The line above "
     "the currencies says the rates' day."},
    {"custom", "Custom and Startup",
     "Options, Custom Application sets what F1 to F10 do in Custom (Ctrl+U): an application, "
     "a kind of conversion, an M register key or a Math function, from HP Calc's list. Tab and "
     "the arrows choose a key, Up and Down go through the list, a letter goes to the next "
     "entry starting with it, F3 clears; F10 keeps them and starts Custom. Custom shows the "
     "stack and, with Show Registers, the registers.\n"
     "\n"
     "Options, Startup Application chooses where the calculator opens: the last screen, or an "
     "application. Esc, when it has nothing else to do, goes back to it."},
    {"modes", "Calculator Modes",
     "Options, Calculator Modes:\n"
     "Degrees, Radians, Grads  How angles are measured. RAD or GRAD shows on the rule in "
     "Math.\n"
     "Show Stack      T, Z and Y above X\n"
     "Show Registers  R0 to R9, in Arithmetic\n"
     "\n"
     "The calculator works in RPN only."},
    {"stack", "The Stack",
     "The calculator works in RPN: a number goes on the stack with Enter, "
     "and an operation takes its numbers from it.\n"
     "\n"
     "X is at the bottom, then Y, Z and T. 3 Enter 4 + gives 7. Typing after an operation "
     "pushes the stack up; after Enter it writes over X.\n"
     "\n"
     "Numbers have 12 digits, exponents to 99. Errors, such as dividing by zero, come in a "
     "box that Enter, Esc or F10 closes."},
    {"registers", "Registers",
     "There are ten registers, 0 to 9.\n"
     "N then a digit stores X there; N, then + - * or /, then a digit does that to the "
     "register with X. M then a digit recalls it.\n"
     "\n"
     "F7 to F10 are the M register, register 0: ->M, RM, M+, M-.\n"
     "\n"
     "Show Registers in {Calculator modes|modes} shows or hides them; where the screen is "
     "narrow, Show Stack off shows them in the stack's place. Clear, Registers in the menus "
     "clears them."},
    {"format", "Number Format",
     "Options, Number Format in the menus:\n"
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
     "Clear: Data (the application's values), Stack, Registers, Calc Line.\n"
     "Applications: TVM, Cash Flows, Business%, Solver, List Stat, Conversions, Math, Custom, "
     "Date Calcs, Arithmetic.\n"
     "Options: Number Format, Calculator Modes, Startup Application, Custom Application, "
     "Update Currency Rates.\n"
     "Quit closes the calculator; Help is this."},
    {"help", "How to Use Help", USING_HELP},
    {"about", "About Calc",
     "Calc is the ESPuur200's calculator, with decimal numbers of 12 digits. Its design is the "
     "HP 200LX's calculator in RPN mode. The stack, registers and format are kept when it closes."
     "\n\n" FONTS_ABOUT},
    FONTS_PAGE,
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
     "The apps of the ESPuur200.\n"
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

/* ---- Setup ------------------------------------------------------------------ */

static const e200_help_page setup_pages[] = {
    {"index", "Setup",
     "The settings file: Wi-Fi, the clock and its formats, the keyboard, power, the lock, "
     "the owner's card, completion, the Hub, the tailnet, the display and the sound. Firmware, at the end, "
     "shows the version running and the day it was built.\n"
     "\n"
     "Up, Down    Choose (PgUp, PgDn, Home, End)\n"
     "Enter, F5   Edit: a choice steps to its next value, anything else opens a box\n"
     "Left, Right, Space  Step a choice\n"
     "F10         Save the changes; then Restart to use them\n"
     "F8          Drop the changes not saved\n"
     "Esc, F9     Back to the app used last; the changes wait\n"
     "Alt, Menu   The menus: Setup (Edit, Save, Revert, Exit), Help\n"
     "\n"
     "A * marks a change not saved yet. Settings are read when the device starts, so a "
     "change is used after a restart.\n"
     "\n"
     "{Keys and passwords|secret}. {Wi-Fi|wifi}. {The clock|clock}. {The keyboard|keyboard}. "
     "{Power|power}. {The lock|lock}. {Sound|sound}.\n" SHARED_KEYS "\n"
     "{How to use help|help}."},
    {"secret", "Keys and Passwords",
     "The lock's password, the API key, the Hub's key, the tailnet's auth key and the Wi-Fi "
     "passwords are never "
     "shown, not even by their length: the list says Set or Not set.\n"
     "\n"
     "To replace one, type the new one in its box (it shows as stars) and press OK. An empty "
     "box keeps the one stored. Clear takes it out of the settings.\n"
     "\n"
     "{Back to the index|index}."},
    {"wifi", "Wi-Fi",
     "Up to four networks, the first preferred. A network's box has its name and its "
     "password: 8 to 63 characters, or 64 hex digits.\n"
     "\n"
     "An empty password keeps the one stored; for a new name it means an open network. "
     "Forget takes the network and its password out.\n"
     "\n"
     "{Back to the index|index}."},
    {"clock", "The Clock",
     "Date, time sets the clock at once, without saving: type the date and the time in the "
     "formats shown, as local time in the zone named. The network's time sets it again when "
     "Wi-Fi is up.\n"
     "\n"
     "Time zone: Enter lists places with their offsets from UTC (two when they have summer "
     "time, which then comes and goes by itself); a letter jumps to the next place with it, "
     "Enter takes one. Other... takes a POSIX TZ rule. Without one the clock is UTC.\n"
     "\n"
     "Date format and Time format are how the launcher, Filer, Calc and the lock show and "
     "take dates and times, after a restart. Calc's dates follow the order: DD.MMYYYY with "
     "the day first, MM.DDYYYY with the month first, as in HP Calc. Files keep ISO dates.\n"
     "\n"
     "{Back to the index|index}."},
    {"keyboard", "The Keyboard",
     "Layout: US or JIS. Source: which keyboards the device looks for, after a restart; the "
     "serial console's keys work with each.\n"
     "\n"
     "Bluetooth, while the device looks for a Bluetooth keyboard: the one paired, by name, "
     "with Away: before it while it is not connected. Enter opens its box; both buttons act "
     "at once, without saving.\n"
     "\n"
     "Pair new: within two minutes, put the new keyboard in pairing mode. The keyboard in use "
     "is let go meanwhile; the new one replaces it. If none comes, it connects again.\n"
     "\n"
     "Forget: the keyboard is forgotten and let go, and none is paired until Pair new or the "
     "next start. Clear the pairing on the keyboard too, or it may pair again in the first "
     "two minutes after a start.\n"
     "\n"
     "{Back to the index|index}."},
    {"sound", "Sound",
     "Brightness (under Display) and Volume: Left and Right, or Enter, step them at once, "
     "without saving. Ctrl+Alt with + and -, and with Up and Down, do the same in any app.\n"
     "\n"
     "Voice model and Voice are for reading aloud in Notes: a speech model as OpenRouter "
     "names it, and one of that model's voices. An empty field is the default. They are used "
     "after a restart.\n"
     "\n"
     "{Back to the index|index}."},
    {"power", "Power",
     "Screen off: the screen goes dark after this long without a key; any key brings it back "
     "and is kept. Standby: the device saves the session and sleeps after this long; a key "
     "on the keyboard starts it again. Never keeps it on, which uses the battery.\n"
     "\n"
     "Display, on e-paper: Crisp puts each character up black at once; Soft shows it a little "
     "sooner and lets it darken a moment later. It is used as soon as it is saved.\n"
     "\n"
     "{Back to the index|index}."},
    {"lock", "The Lock",
     "With a password, the device asks for it at every start (standby and the power key end "
     "in one) and, with Lock after, after that long without a key. Ctrl+Alt+Enter locks it at "
     "once. The lock shows the owner's card and the time.\n"
     "\n"
     "The password is letters, digits and signs as any keyboard types them. It is kept in "
     "the settings file as it is, so it keeps casual hands off, not someone who can read the "
     "files. After three wrong tries each try waits, longer each time.\n"
     "\n"
     "Owner: a name, a way to reach you and a note, for whoever finds the device: on the lock "
     "and, where there is room, in Applications.\n"
     "\n"
     "{Back to the index|index}."},
    {"help", "How to Use Help", USING_HELP},
};

const e200_help_book e200_setup_help = {
    "Setup help", setup_pages,
    (int)(sizeof setup_pages / sizeof setup_pages[0])};

/* ---- Filer ------------------------------------------------------------------ */

static const e200_help_page filer_pages[] = {
    {"index", "Filer Index",
     "{Keys|keys}: Filer's keys.\n"
     "\n"
     "{The file list|list}, {Two windows|split}, {Tagging|tag}.\n"
     "{Directory Tree and Sync|tree}.\n"
     "{Copy and Move|copy}, {Delete, Rename, Create Dir|files}, {Backup|backup}.\n"
     "{Filter, Sort, Goto|options}, {Text Search|search}, {File View|view}.\n"
     "{A server over SSH|connect}.\n"
     "\n"
     "{Menus|menus}. {How to use help|help}. {About Filer|about}."},
    {"keys", "Keys",
     "Up, Down    Choose (PgUp, PgDn, Home, End)\n"
     "Enter       Open: a directory, a note in Notes, another file in File View\n"
     "Esc, Backspace  Up one directory\n"
     "Space       Tag or untag ({more|tag})\n"
     "Letters     The next name that starts with them\n"
     "Left, Right, Tab  The other window ({more|split})\n"
     "Del         Delete\n"
     "F1          Help\n"
     "F2, F3      Copy, Move ({more|copy})\n"
     "F4          Filter ({more|options})\n"
     "F5          Goto\n"
     "F6          The window on the server, or back on the card ({more|connect})\n"
     "F7          Split screen, Full screen, or the other window\n"
     "F8          File View ({more|view}); in the tree, Sync and Unsync\n"
     "F9          Directory Tree and File List ({more|tree})\n"
     "F10         Connect to a server, Disconnect\n"
     "Alt, Menu   The {menus|menus}\n"
     "Ctrl+Q      Close\n" SHARED_KEYS},
    {"list", "The File List",
     "A window lists one directory of the card: directories first, then files, each with its "
     "size or <DIR>, and the date and time it was last changed where there is room.\n"
     "\n"
     "Its title row has the directory, as /notes, and the filter; \"..\" at the top goes up. "
     "The row at the foot counts the directories, files and bytes listed, or tagged, and the "
     "room left on the card.\n"
     "\n"
     "Names starting with a dot are hidden; View, Hidden Files shows them."},
    {"split", "Two Windows",
     "Filer has two windows, each on a directory of its own. F7 shows them side by side, and "
     "again one alone; Left, Right or Tab moves to the other.\n"
     "\n"
     "Where the screen is narrow, F7 shows the other window in place of this one.\n"
     "\n"
     "Copy and Move go to the other window's directory unless told otherwise."},
    {"tag", "Tagging",
     "Space tags the entry chosen, or untags it, and moves down. Tagged entries have a mark "
     "before their names.\n"
     "\n"
     "Copy, Move and Delete take the tagged entries, or the chosen one when none is tagged.\n"
     "\n"
     "Options, Tag All and Untag All do the whole window."},
    {"tree", "Directory Tree and Sync",
     "F9 shows the window's directories as a tree, three levels deep, and F9 again its files. "
     "A directory with more below the third level has ... after its name.\n"
     "\n"
     "Enter goes into the directory chosen, and the tree starts from there; Esc goes up. Copy, "
     "Move, Delete and Rename take the directory chosen.\n"
     "\n"
     "F8 Sync: the other window lists the files of the directory chosen in the tree, and "
     "follows as the choice moves. F8 again, Unsync."},
    {"copy", "Copy and Move",
     "F2 copies, F3 moves. The box says what goes, and where: the other window's directory. "
     "Type another place (/notes, ../old) or, for one entry, a new name, then F10.\n"
     "\n"
     "A directory that does not exist is offered to be made. A file already there is asked "
     "about: Yes, No, All (yes to every one), or Cancel.\n"
     "\n"
     "A box shows how far it has got; Esc stops it. A file is written under a temporary name "
     "and takes its place only when complete, so a file is never left half copied.\n"
     "\n"
     "Move renames when it can, and otherwise copies, then removes what was copied.\n"
     "\n"
     "With a window on the server, the place typed is on the other window's side, from its "
     "directory; on the server it must be there already (Backup makes it)."},
    {"files", "Delete, Rename, Create Dir",
     "Del, or File, Delete: the tagged entries or the chosen one, after a question. A directory "
     "goes with everything in it.\n"
     "\n"
     "File, Rename: a new name for the chosen entry.\n"
     "\n"
     "File, Create Dir: a new directory in this one."},
    {"backup", "Backup",
     "File, Backup copies everything the window's directory holds into another directory, "
     "which is made if it is not there.\n"
     "\n"
     "All directories and files  Everything, the directories below too\n"
     "Files only  The files of this directory alone\n"
     "Modified files only  Leaves a file alone when the copy there has the same size and is "
     "not older\n"
     "Overwrite existing files  Replaces files there without asking\n"
     "\n"
     "Nothing is removed from the target. Backing up a directory into itself is refused."},
    {"search", "Text Search",
     "Options, Text Search looks for a text in the files of the window's directory (or the "
     "directory chosen in the tree), letter case aside. In Files narrows them, as *.md.\n"
     "\n"
     "The files that have it are listed. F8 views the one chosen, and F8 or Esc comes back; "
     "Enter or F10 closes the list with that file chosen in the window.\n"
     "\n"
     "Directories below are not searched. Esc stops a search."},
    {"options", "Filter, Sort, Goto",
     "F4 Filter: which files to show, such as *.md or *.md;*.txt (* for all). Directories are "
     "always shown.\n"
     "\n"
     "Options, Sort: by name, extension, date or size, and descending if ticked; directories "
     "stay first.\n"
     "\n"
     "F5 Goto: a directory (/notes, ../x), or a file, to go to it."},
    {"view", "File View",
     "F8 shows the chosen file as text, wrapped to the screen, to read only.\n"
     "\n"
     "Up, Down    A line\n"
     "PgUp, PgDn  A page\n"
     "Home, End   The start, the end\n"
     "F8, Esc     Back to the list\n"
     "\n"
     "Only the first megabyte is read."},
    {"connect", "A Server over SSH",
     "F10 Connect lists the hosts of the SSH alias file. Up and Down choose one, or type "
     "user@host (with :port if it is not 22); Enter connects, Esc does not.\n"
     "\n"
     "A new host's key is shown to be trusted, and a password or the key's passphrase asked "
     "for, in boxes. If the terminal is connected to the same host, Filer joins it and nothing "
     "is asked.\n"
     "\n"
     "The window then shows your home directory on the server, with Remote at its right and "
     "the host before the path; the status row says Connected. Enter, Esc and Goto move about "
     "as on the card. F6 takes the window back to the card, and F6 again to where it was on "
     "the server. Only one window shows the server.\n"
     "\n"
     "F10 Disconnect, or a connection that breaks, brings the window back to the card. "
     "Copying to and from the server is to come."},
    {"menus", "Menus",
     "Alt alone or the Menu key opens the bar.\n"
     "\n"
     "File: Copy, Move, Delete, Rename, Backup, Create Dir, Exit.\n"
     "View: Full Screen, Split Screen, File List, Directory Tree, Sync, Unsync, File View, "
     "Hidden Files, Local, Remote.\n"
     "Options: Filter, Sort, Goto, Text Search, Tag All, Untag All.\n"
     "Comms: Connect, Disconnect.\n"
     "Quit closes Filer; Help is this."},
    {"help", "How to Use Help", USING_HELP},
    {"about", "About Filer",
     "Filer is the ESPuur200's file manager. It works on the card, and on a server over SSH in one window."
     "\n\n" FONTS_ABOUT},
    FONTS_PAGE,
};

const e200_help_book e200_filer_help = {"Filer help", filer_pages,
                                        (int)(sizeof filer_pages / sizeof filer_pages[0])};
