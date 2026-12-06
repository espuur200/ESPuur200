# Notes and links

Written for people using an ESPuur200.

Notes are Markdown files in a folder, the vault: on the device the SD card's top folder, in the simulator the folder given with `--root`. Markdown is shown as its source, with light styling. The keys for links, backlinks, headings, search, task boxes, the file browser and the quick switcher are in the [editor's key table](User-Editor.md#keys).

## Links

Links are `[[Note]]`, `[[folder/Note|shown text]]` and `[text](path.md)`.
A `[[Note]]` link finds the note by name anywhere in the vault; following a
link to a note that does not exist offers to create it, together with any
folders in the link that are missing (the question then reads `+Folder? Y/N`). Moving to another
note saves the current one first. Links that lead outside the vault, and web
links, are not followed. A link can name a heading, `[[Note#Heading]]`,
`[text](note.md#heading)` (the heading's text or its GitHub-style anchor),
or a block, `[[Note#^id]]` (the line ending in `^id`); following it goes
there, and `[[#Heading]]` goes to a heading of the same note, with Back
returning to the link. A heading that is not there shows `No heading` and
leaves the note at its top.

## Lists and quotes

A list item or a quote that wraps goes on under its text, past its marks
(`- [ ] `, `> `), so the marks stand out at the left; not when the marks
would take half the row.
