# Roadmap

Written for anyone interested in where ESPuur200 is going; nothing here is built yet.

> To be rewritten in phase 6 of the documentation's reorganization: the list below is architecture.md's "Direction" as it was, done steps included.

Planned, in execution order (hardware behavior is not yet validated):

1. **Dependable offline Japanese writing on the CoreS3-SE.** Bring up the
   display, input, SD storage and dictionary. Verify save recovery, cold and
   warm conversion latency, input responsiveness and sleep/resume behavior.
2. **Connected hardware feasibility.** Measure completion on Wi-Fi and run a
   minimal MicroLink compatibility test, including a relay path and reconnects.
   Stress the editor, dictionary, BLE keyboard, display and TLS together with
   MicroLink before committing to full integration. Done for the spike on
   2026-11-20 ([The tailnet through MicroLink](../dev/software/Dev-Networking-and-Tailnet.md#the-tailnet-through-microlink) below): it works on the
   pinned v6.1.1 with two build settings, but the device could not open a
   relayed connection to an idle peer, and internal RAM was tight. Both
   fixed in step 12 (2026-11-29, same section), and the tailnet is in the
   CoreS3-SE's usual build.
3. **Editor features.** Search, backlinks and heading navigation: built
   2026-11-29 (step 11, [Search, backlinks and headings](../dev/software/Dev-Vault.md#search-backlinks-and-headings)), with jumps to a
   `#heading`, task boxes, hanging list items and quotes, and linked-note
   context for completion. The conversation beside the note is built
   (step 14, 2026-12-01, "AI Editor" above): Hermes through the Hub rather
   than a language model directly, streamed answers taken into the note
   with Ctrl+F2, each conversation saved as a note. Dictation is built too
   (step 20g, "Capture"). Later, completion in the middle of a line.
   Whole-sentence LLM conversion (step 6) was built ahead of this order, in
   the simulator; it is checked on the device with completion in item 2.
4. **App host and launcher**, before more apps. A small host owns the
   apps behind one interface (keys, tick, drawing, a checkpoint for deep
   standby, the unsaved-changes question) and the keys every app shares;
   the editor and the terminal move onto it unchanged, then a launcher
   after the HP 200LX's Application Manager (see [Function keys](../dev/software/Dev-UI-Toolkit.md#function-keys)). Done
   2026-11-20: the function-key conventions, the host ("App host") and the
   launcher ([App launcher](../dev/software/Dev-App-Host.md#app-launcher)).
5. **RPN calculator.** Decimal arithmetic, then its equation solver. The
   core and its app are built (2026-11-26, "Calculator"); the math
   functions are in the core (9a, 2026-11-28), and putting them in the
   app, the rest of HP Calc's applications and the Solver come next. The
   SSH terminal (step 7) was built in the simulator ahead of this order.
   On the device it logs in over the tailnet since 2026-11-25 (libssh2 on
   mbedTLS, [SSH on the device](../dev/software/Dev-Terminal-and-SSH.md#ssh-on-the-device)); a memory check with everything else
   running (completion and Japanese input with a shell open) is still to
   do.
6. **File sync** through a server-side file interface, after specifying and
   testing conflict handling and interrupted-transfer recovery.
7. **Memo's menus and keys in the editor** (step 18, planned 2026-11-26
   after comparing the editor with Memo of the Connectivity Pack). In
   order: (a) Alt alone and the Menu key open a menu bar on every
   keyboard, a menu toolkit in the core, every editor command in Memo's
   menus, Memo's function keys (F2 Bold, F3 Underline, F4 Find, F5 Find and
   Replace, F7 Promote, F8 Demote), with completion, the font size, the
   file browser, Back and Close moved into the menus; (b) Find, Repeat
   Last Find, Find and Replace and Goto Line in boxed dialogs, as a dialog
   toolkit; (c) typeover, word movement, Memo's exit box and status
   indicators; (d) View options, Save As, Insert File, New, the notes used
   last, a right margin on wide screens; (e) help pages after Memo's, then
   menus for the other apps. See [Menus](../dev/software/Dev-UI-Toolkit.md#menus) for what is built.
