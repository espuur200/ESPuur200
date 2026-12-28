# Inspiration: the HP 200LX

Written for anyone curious about where ESPuur200 comes from.

In 1994 Hewlett-Packard made a computer that fitted in a jacket pocket, had
real keys, ran on two AA batteries, and was ready the moment it was opened.
The HP 200LX had a notepad, a calculator, a file manager and more, each one
key away, and people went on using theirs for decades. ESPuur200 owes it a
great deal, and this page says what.

It is not an attempt to build the 200LX again. The question behind ESPuur200
is a different one: what would a machine made for writing look like today,
when a language model can help with the words, a voice can become text, and
notes can answer questions?

## What we learned from it

- **The keyboard does everything.** No pointer and no touch: every command
  has a key, and the menus show which.
- **Function keys that say what they do.** The bar at the bottom of the
  screen names F1 to F10, in the 200LX's groups of four, four and two, so
  that a key is known by its place. F1 is Help, F9 Cancel and F10 OK.
- **An app is one key away,** and stays open while you are in another.
- **The apps' shape.** The editor's keys and menus start from Memo's, Filer
  from the 200LX's Filer, and the launcher from its Application Manager.
- **The calculator,** the closest of all to the original: its ten
  applications, their keys and their messages, in RPN mode.
- **Small, considerate things:** the owner's card, a lock on one key,
  brightness on the keyboard.
- **The feel in the hand.** The keyboard of the
  [Palmtop](future/Future-Palmtop.md), the project's own device, has the
  200LX's key spacing.

## What we do differently

- **Writing comes first.** The 200LX was an organizer and a DOS computer
  that could also take notes. Here the editor is the centre, and the rest is
  there to serve it.
- **Notes are plain Markdown files** on a card, with links between them. Any
  computer can read them, and no program holds them.
- **English and Japanese** are equals, with kana to kanji conversion on the
  device.
- **A network when you want one:** Wi-Fi, a private network to your own
  machines, and an SSH terminal. Without it, the editor, the Japanese input
  and the calculator all still work.
- **Current parts, and open source.** It runs on boards anyone can buy, with
  LCD or e-paper, and in a [simulator](user/User-Simulator.md) on a PC.

## What is new

- **[Text completion](user/User-Text-Completion.md):** pause, and a language
  model suggests the next words in grey. One key takes them, and typing on
  ignores them.
- **[Japanese conversion with a language model](user/User-Japanese-Input.md#conversion-by-the-language-model),**
  offered beside the device's own.
- **[Capture](user/User-Capture.md):** one key writes a thought down or
  records it, whatever you were doing. Speech becomes text, in the note or
  for later.
- **[Asking about your notes](user/User-AI-Editor.md):** a conversation
  beside the page, with an agent that searches them.

These use services you choose, with your own keys: a language model through
OpenRouter, and a server of your own for speech and conversations. Each can
be left off. What you write stays in your own files, and a suggestion becomes
part of it only when you accept it.

## Credit

The HP 200LX and its applications are the work of Hewlett-Packard and the
people there who designed them. ESPuur200 is an independent project, not
affiliated with or endorsed by HP, and none of HP's code is in it. The
200LX's User's Guide, and HP's Connectivity Pack running beside ours, showed
how the original behaves. The developer pages name the 200LX wherever a
behaviour was taken from it or checked against it.
