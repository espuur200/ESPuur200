# UI toolkit

Written for people working on ESPuur200's code or hardware.

The screen is divided into docked regions measured in cells: a status row at
the top, a function-key bar at the bottom and a content area between them.
Current rules:

- With 14 rows or more, the screen has a status row and a key bar.
- With fewer rows, the status row is dropped to give the content more room.
  On a grid of at least 80 columns the key bar gives its right-hand 16 cells
  to an info field.
- The key bar always shows F1-F10, as inverse boxes without key numbers,
  grouped as on the HP 200LX so that a key is known by its place (decided
  2026-11-20). The boxes are placed in pixels, not cells, after HP Calc's
  in the Connectivity Pack (measured in DOSBox 2026-11-29: boxes of 61
  pixels, 2 apart inside a group, 8 between groups, on its 640-wide
  screen): 2 pixels between the keys of a group (`E200_KEYBAR_KEY_GAP`),
  at least 6 between groups and before the info field, the pixels left
  over going to the two group gaps. A label is centred in its box to the
  pixel, and one wider than the box loses its last characters; a key
  with no label is an empty box, so the groups keep their shape. Until
  2026-11-29 the gaps were whole cells (one inside a group, three or more
  between), which cut six-letter labels such as Cancel on 640×200.
- With fewer than 64 columns the bar takes two rows: F1-F4 then F9 at the
  right edge, and under them F5-F8 then F10. A blank pixel line keeps each
  box apart from the one below it. On 320×240 with the 16-dot font
  (40 × 15) the boxes are 61 pixels wide and the gap before F9 and F10 9.
- Otherwise it takes one row in groups of F1-F4, F5-F8 and F9-F10; the boxes
  are as wide as fits, the leftover going to the two gaps.
- A screen whose function keys go elsewhere (the terminal while a session
  shows) has no key bar (`e200_layout_compute_no_keys`); it keeps the
  status row on every grid, as nothing else would show the info.
- The smallest supported grid is 40 × 10.

## Network icons

The status row ends with the network's state as icons (`indicator.c`,
decided 2026-11-25), so that every app shows it, the terminal included:
Wi-Fi as a fan of a dot and three arcs, 3 cells wide, and the tailnet as a
padlock, 2 cells, with a blank cell between. The fan is drawn by hand for
each font size (8 to 16 dots), as arcs worked out from circles came out
ragged at these sizes; the padlock is drawn from rectangles.

- **Wi-Fi.** Up: one to three solid arcs for the signal, the rest dotted
  (thresholds -70 and -60 dBm, with 3 dB of margin against the last
  level, so that it does not flicker). Joining: the arcs fill in turn, a
  step every 400 ms. Off on purpose (short idle, `port_net_pause`): all
  dotted, with no cross, as this is not a fault. Lost (a link that dropped
  or a join that failed, until the link is up again): dotted and crossed
  out. No icon when the settings name no network.
- **The tailnet** (only with `E200_TAILNET=on`): a solid padlock when up, a
  hollow one while waiting for Wi-Fi or joining, crossed out when
  MicroLink failed to start or needs a login.
- **The cross** is two pixels wide from 10 dots up, with paper either side:
  a one-pixel line at 45° falls on the dotted arcs' own diagonals and is
  lost in them.
- **Room.** The icons take their cells first, then the info, then the
  title in what is left: a title too long for both is cut, down to 8
  cells, before the info is left out (before 2026-11-25 the info went
  first, so a long note name hid `Ln Col`). A cut title keeps a trailing
  ` *`, the editor's mark for unsaved changes. On a short screen (no
  status row) the icons go to the right end of the key bar's info field
  when the info leaves room.
- **State.** `e200_hal_net_status` gives the Wi-Fi state, the RSSI and the
  tailnet's state; the run loop (`app_run.c`) passes it to
  `e200_indicator_update` before each wait and draws the screen again when
  the icons change, so the apps need not know about it. The state is one
  for the program, which the render tests set for their cases with icons
  (`_net1` to `_net5`). On the device `hal_net.c` keeps the state in
  atomics and reads the RSSI from the driver at most every 5 s;
  `tailnet.c` maps MicroLink's state (`port_tailnet_state`). The
  simulator takes it from `--net`.

On 640×200 with the 16-dot font (80 × 12) this leaves 11 text rows and boxes
48 pixels (6 cells) wide beside the info field, so that a six-letter label
fits; with the 12-dot font the boxes are HP Calc's 61. The editor's messages are kept to the 14
usable cells of that field so that they fit on this panel.

## Function keys

The function keys follow the HP 200LX where that makes sense (its User's
Guide, chapters 1, 7 and 24; decided 2026-11-20):

- **F1 is Help** in every app, as on the 200LX: the help pages ("Help
  pages" below); the terminal takes Ctrl+F1 while a session runs.
- **F10 is OK and F9 Cancel** in every list and question, beside Enter and
  Esc (and Y and N where the question has them). The key bar labels them
  while a question waits (`Yes`, `No`, `Cancel` and `OK` on F3, F6, F9
  and F10 for Memo's exit box with unsaved changes, `No`/`Yes` for
  creating a note or folder).
- **The editor's keys are Memo's** (since 2026-11-26, step 18): F2 Bold,
  F3 Underline, F4 Find (Shift+F4 Repeat Last Find) and F5 Find and
  Replace (since 18b), F7 Promote, F8 Demote, F9 Open (the quick switcher) and
  F10 Save. F6 is Memo's print field, which a Markdown note has no use
  for, so it follows the link under the cursor. The commands that had
  function keys before (completion on F2, the font size on F3, the file
  browser on F4, back on F7, close on F8) are in the menus ([Menus](#menus)
  below); close is also Ctrl+Q, as before.
- **Japanese input is off the function keys:** Ctrl+Space, Ctrl+\\ and the
  Kana key in the editor, Ctrl+Space and Kana in the terminal (where
  Ctrl+\\ is the remote program's). F6 and F7 stay hiragana and katakana
  while composing, as in MS-IME.
- **The terminal** shows no key bar once a session starts, since every
  function key goes to the remote program; its own commands are Ctrl+F3
  and Ctrl+F8, beside the host's Ctrl+F10.
- **The launcher key and the app keys** stand for the 200LX's `&...` key
  and its blue app keys: Fn+8 and Fn+1 to Fn+7 on the ZMK keymap's Fn layer
  (Sym+& for the launcher on the Tab5 Keyboard), sent as F20 and F13 to
  F19 so that they reach the device over I2C, BLE or a terminal's escape
  sequences alike (`E200_KEY_APPS`, `E200_KEY_APP1`...; decided
  2026-11-20). **Ctrl+F10 is the app used last**, the launcher apart. The
  app host keeps these keys (below).

## Menus

The editor has the menu bar of the 200LX's Memo (step 18a, built and
checked on the CoreS3-Lite 2026-11-26, a lone Alt arriving as I2C keyboard
reports; Memo of the Connectivity Pack in DOSBox was the reference).
`menu.c` is the toolkit, for every app: the app keeps its menus as static
tables (a title and items, each with `&` before the letter that chooses
it, the shortcut shown at the right, a command number) and a small state,
and a callback says which commands cannot be chosen now (dimmed) and
which settings are on (a check mark, √, as the fonts have no ✓).

- **Opening.** `E200_KEY_MENU` opens the bar with the first title chosen.
  Every keyboard gives it two ways: the Menu (Application) key, and Alt
  pressed and let go with no other key or modifier in between, as on a PC
  and in the Connectivity Pack, where `Menu=<Alt>`. `hidkbd.c` finds the
  lone Alt in the boot reports, so BLE, the I2C keyboard, ZMK and the Tab5
  Keyboard all have it; the simulator finds it in SDL's key events; the
  console has no lone Alt, so it takes kitty's code for Menu,
  `ESC [ 57363 u`. Alt and a menu's letter open that menu, dropped down.
- **Keys.** Left and Right move along the bar (keeping a menu down if one
  is), Down or Enter drops a menu, Up and Down move in it past separators
  and dimmed items, Home and End go to its ends, Enter or F10 chooses, a
  letter chooses the title or item that has it, Esc or F9 closes the menu
  and then the bar, Menu closes both. Every key is used while the bar is
  open, so nothing is typed into the note. A title with no menu is a
  command (Memo's Quit).
- **Drawing.** The bar takes the top row (the status row, or the first
  text row where there is none) with a rule under it; the chosen title is
  inverse. Titles are padded with a cell each side when they fit, else set
  one cell apart, and on 40 columns, where they do not fit at all, the bar
  starts at a later title so that the chosen one shows. A menu drops in a
  framed box with the shadow of the calculator's message boxes, under its
  title, kept above the key bar: separators take a row while there is
  room, become a line between items when there is not (the Edit menu on
  640×200), and past that the menu scrolls. The key bar shows Cancel and
  OK while the bar is open.

The editor's menus, with the vault's commands put where they fit Memo's:

| Menu | Items |
|---|---|
| File | New... (the new note's name, as in the file browser), Open... F9 (the quick switcher), Insert... Shift+F9, Files... (the file browser), Save F10, Save As... Shift+F10, Exit Ctrl+Q, then the last two notes visited (`1`, `2`) |
| Edit | Undo, Redo, Cut, Copy, Paste, Delete, Select All, Promote F7, Demote F8 |
| View | Character Size... (a dialog), Ctrl Characters, Ruler, Status (checked while on) |
| Format | Bold F2, Underline F3, Toggle Checkbox Ctrl+L, Margins... |
| Search | Goto Line Number..., Goto Heading... Ctrl+Shift+O, Find... F4, Find/Replace... F5, Repeat Last Find Shift+F4, Search Notes... Ctrl+Shift+F, Search Results (dimmed until a search) |
| Links | Follow link F6, Backlinks... Shift+F6, Back Alt+Left, Forward Alt+Right (in Search until step 11) |
| Options | Text completion (checked when on; dimmed without a client), Japanese input Ctrl+Space (dimmed without a converter) |
| Quit | Closes the editor, as Ctrl+Q |
| Help | Keys... F1 |

A menu has at most nine rows besides its separators, so that it fits
under the bar on the smallest grid without scrolling.

**Bold and Underline** are Memo's text styles written as Markdown, `**`
and `_` (`_` rather than `*`, so that the two never share a character):
around a selection the markers are added, or taken away when the
selection is already between them, and the selection stays on the same
text; with nothing selected a pair is put in and the cursor between, and
pressing the key again with the cursor at the closing marker steps over
it, which is how Memo starts and stops a style while typing. Each is one
undo step.

**Promote and Demote** are Memo's outline levels on Markdown's own
outline: a heading loses or gains one `#` (levels 1-6), a list item (`-`,
`*`, `+` or `1.` after any indent) loses or gains one level of indent, a
tab (Promote also takes up to four spaces). Other lines are left alone;
when nothing changed the info field says `Not an outline`, `Top level` or
`Lowest level`. Every line the selection touches is done, as one undo
step, through `e200_editor_begin_step` and the editor's insert and delete
at a position, which record the edits under one group.

## Dialogs, Find and Replace

`dialog.c` is the dialog toolkit (step 18b, built and checked on the
CoreS3-Lite 2026-11-26), after
Memo's boxes: a frame with a title bar and the calculator's shadow,
holding text fields (a label, the text over a line), check boxes
(`[x]`), centred lines of text and buttons, which wrap onto more
rows on a narrow screen. A button is drawn as HP Calc's
(`e200_button_draw`, since 2026-11-29): a frame of one pixel above and on
the left and `E200_BUTTON_EDGE` (2) on the right and below the label's
row, as its shadow, with the corners cut; the one in focus is inverse.
The edge below goes past the row, so the box is that many pixels taller
(and a blank line more) for each row of buttons, and the rows those
pixels and the box's shadow reach into are kept free of the content (a
box at the foot of the screen takes them whole, so it starts a row
higher). Calc's Error Message box draws its OK the same way. The box
itself, its shadow and title bar are `e200_box_draw` (`menu.h`), shared
by the menus, the dialogs, Calc's message and pick boxes (Set Custom
Keys and Set Startup Application, which had no shadow before) and
Filer's boxes. A box sits in the middle of the content, or at
its foot across its width (Memo's Find and Replace, so that the matches
above stay in sight). The app gives static tables and keeps an
`e200_dialog`; the toolkit gives back the command of the button pressed.
Tab, Shift+Tab, Up and Down move the focus; Alt and a letter (the letter
alone outside a field) goes to a control, ticks a check box or presses a
button; Space does the same for the control in focus; a button's
function key presses it, a dimmed one never; Enter presses the button in
focus or else the default, F10 the default; Esc and F9 cancel. A field
edits with Left, Right, Home, End, Backspace and Delete, scrolls to keep
its cursor in sight, and starts with its text selected whole, so that
typing replaces it. Japanese input works in fields as in the note: the
text being composed shows underlined in the field, its candidates on a
row the box leaves free.

The editor's dialogs, compared with Memo in the Connectivity Pack:

- **Find (F4):** Search for, Case sensitive, Prev (F3), Next (F4), OK,
  Cancel; the last text comes back selected. Next and OK look forward from
  after the cursor (after the selection), Prev back from before it, and
  the dialog closes. **Shift+F4** repeats the last search in its
  direction, without the dialog (the dialog when there has been none).
- **Find and Replace (F5):** Search for, Replace with, Case sensitive,
  Find Next (F4, also Enter), Replace (F5), Replace All (F6), Cancel. It
  stays open while finding and replacing. Replace is dimmed until a match
  is found; it replaces the selected match and finds the next. Replace
  All replaces every match from the cursor to the end, closes the dialog,
  says `Replaced N` and is one undo step.
- **Goto Line Number** (Search in the menus): the logical line, as the
  status row counts it; one past the end goes to the last line. The
  number is remembered.
- Not found: Memo's Error box, `Text not found`, with OK. Searches do
  not wrap round, as Memo's do not.
- Search is byte for byte, ASCII letters folded unless Case sensitive is
  ticked (`e200_editor_find`), so Japanese is found as typed. As in Memo
  the line of a match, or of the line gone to, goes to the top of the
  window.
- Departure: Memo puts the cursor on the first character of a match; here
  the match is selected, which shows it whole on a small screen and lets
  the next search start after it.

## Typeover, words and the exit box

Step 18c (built and checked on the CoreS3-Lite 2026-11-26), each checked
against Memo in DOSBox first:

- **Typeover.** Ins switches it; the status row says `REPLACE` before
  `Ln` (an `R` before `L` in the key bar's info field on a short screen),
  Memo's name for it, and nothing in insert mode, the usual one. A typed
  character takes the place of the one at the cursor (a full-width one
  whole) and is added at the end of a line; Enter goes to the start of
  the next line without breaking this one (a new line at the end of the
  note), Backspace only steps back, Ctrl+Enter breaks the line (in
  insert mode Ctrl+Enter still follows a link). A selection is replaced
  as in insert mode. `e200_editor_overwrite` records the old character
  and the new one under one undo group, and a run of typeover shares a
  group while the cursor stays where the last one left it, so it undoes
  as typing does; a space after a word starts a new step. Text settled
  by Japanese input is inserted, not typed over.
- **Words.** Ctrl+Left and Ctrl+Right go to the start of this or the
  previous word and of the next one (`E200_MOVE_WORD_LEFT`, `_RIGHT`),
  with Shift to select. As in Memo, a word is letters and digits, so
  `foo-bar` is two and punctuation and spaces are passed over; a line end
  is a stop of its own (from the last word of a line Ctrl+Right goes to
  the start of the next). For Japanese a run of kanji, of hiragana or of
  katakana is a word. While a suggestion shows, Ctrl+Right still takes its
  next word instead.
- **Exit box.** Closing with unsaved changes asks in Memo's box, `Exit
  Notes` / `Save changes?`, with Yes (F3, the focus, Y), No (F6, N) and
  Cancel (F9, Esc); F10 is OK, which is Yes. Other keys keep it open.
- **Modified** stays the ` *` after the title (`*` in the info field on a
  short screen): Memo's `MODIFIED` box would take the room the title
  needs on 40 columns.

## View, Margins, Save As and Insert

Step 18d (built 2026-11-26 and checked on the CoreS3-Lite, but for Save As
and Insert, which would write or read notes on the owner's card), after
Memo's View, Format and File menus:

- **Character Size** is Memo's dialog: one choice for each font, 16 to 8
  dot and then the smoothed fonts' sizes above 16 from the smallest up
  when there are any (`e200_font_sizes`; the bitmap sizes keep their
  numbers either way, which `tools/ime_bench.py --font` counts on), each with the columns and rows
  it gives on this panel (`16 dot, 40 x 15` on the CoreS3-Lite), the one in
  use chosen. The toolkit has radio buttons for it (`E200_DLG_RADIO`: a
  run of them next to each other is one choice). A dialog has up to 12
  controls, but keeps text for the first 8 only, so a text field must be
  among them (a field past them ends the dialog): nine sizes and two
  buttons fit without every dialog growing by the text of four more
  fields.
- **Ctrl Characters** draws a pilcrow at each line end, as Memo does. The
  fonts' own ¶ is two cells wide and the cell after a line's end is one,
  so it is drawn by hand into that cell (`draw_pilcrow`, flipping pixels
  so that it shows on a selection too).
- **Ruler** puts Memo's ruler over the text: a dot a cell, `:` every five,
  the tens digit every ten, and `]` after the right margin. It takes a
  row of text, so it starts off.
- **Status** off gives the status row to the text; the info then goes to
  the key bar's field where there is one (80 columns), as on short
  screens.
- **Margins** (Format) sets the right margin: lines wrap at that many
  cells, or at the window's width if that is less; 0 is the window's
  width, and less than 20 is taken as 20. It starts from the setting
  `E200_WRAP_COLUMN` (0 by default), which matters on wide panels: 133
  columns at 12 dot on 800×480 are too wide to read. Memo's left margin
  is not taken: a Markdown note has no use for one.
- **Save As** (Shift+F10) asks for a name in the vault, as the new-note
  field takes it (`.md` added, folders counted from the vault root), and
  the editor goes on with the note under the new name; the old file is
  left as it was saved. A name already taken asks `Replace it?`, with No
  in focus so that Enter never writes over a note. A folder that is not
  there is refused (`No such folder`), and so is a name outside the vault.
- **Insert** (Shift+F9) picks a note with the quick switcher, titled
  `Insert note`, and puts its text at the cursor (in place of a
  selection) as one undo step, CR LF made LF, up to 4 MB.
- **The last notes** visited, two of them as in Memo, stand at the foot of
  the File menu as `1` and `2`, from the history of Back; they are not
  kept across a restart.
- **Not kept:** Ctrl Characters, Ruler and Status last until the editor
  restarts; the margin comes back from the setting. Character Size is
  kept in the session (since 2026-12-09, step E11c). New stays the new note's name rather than
  Memo's empty untitled memo, which a vault has no place for.

## Help pages

Help is after Memo's and HP Calc's in the Connectivity Pack (step 18e,
built and checked on the CoreS3-Lite 2026-11-27): a topic fills the content under its title, words in it
are cross-references to other topics, and the keys are Memo's: Tab or
Right chooses the next cross-reference (underlined; the chosen one
inverse) and Shift+Tab or Left the one before, Enter follows it, F8 or
Backspace goes back (16 deep), F1 is the index, F3 how to use help, F6
and F7 page as PgUp and PgDn do, Esc or F9 closes. `help.c` is the
viewer, for every app; `help_text.c` holds the books for Notes, Calc, the
terminal and the launcher, each a static table of pages with `{label|id}`
cross-references in their text. Text is wrapped to the screen at spaces;
a line with a gap of two spaces after its first words (a key and what it
does) goes on under its text when it wraps, so lists of keys keep their
columns on 40 columns, and a run with no space in it, such as `(more)`
around a reference, is never broken. Every app's Help menu has Index,
How to Use Help, and in Notes and Calc Keys and About; a test checks that
every cross-reference has its page. One page's text is not static: a page
whose text is `e200_help_fonts_notice` (Fonts Licence, reached from About
in Notes, Calc and Filer) shows the notice of the smoothed fonts in use,
their copyright and the SIL Open Font License's text as the fonts file
carries them (`e200_font_notice`, [ADR-0007](../decisions/ADR-0007-Smoothed-Fonts.md)),
and that text itself when there is none to show.

## Menus in the other apps

The other apps have menu bars from the same toolkit (step 18e):

- **Calc**, after HP Calc's: File (Exit), Clear (Stack, Registers, Calc
  Line), Applications (since 9b, [The applications](Dev-Calculator.md#the-applications) under "Calculator"),
  Options (Number Format..., Calculator Modes...), Quit, Help. Number
  Format is HP Calc's dialog, Fixed Point, Scientific, Engineering or All
  as a choice and the digits (0-11) in a field, beside the quicker F2 and
  its letters, which stay. HP Calc's Edit (the clipboard) waits for a
  later step.
- **The launcher**, after the Application Manager's: Application (Open
  F5, Close F6, Exit), Quit (back to the app used last), Help. Add, Edit,
  Delete and Order wait for a launcher that can change its list.
- **The terminal**: Session (End Session Ctrl+F8), View (Font Size
  Ctrl+F3), Quit (as closing the window: a session is asked about first),
  Help. The menu opens over a session too: no terminal program receives
  Alt alone or the Menu key, so nothing is taken from it, while Alt with
  a key still goes to the remote side as Meta.

Each app keeps its own help pages and menu state, so that leaving one with
its menu open and coming back finds it as it was.
