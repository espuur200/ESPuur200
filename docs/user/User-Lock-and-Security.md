# Lock and security

Written for people using an ESPuur200.

## The lock

Setup's Lock part sets a password and when the device locks ([Setup](User-Getting-Started.md#setup)).

The lock asks for its password at every start (deep standby and the power
key end in one) and after the Lock after time without a key; Ctrl+Alt+Enter
locks at once. The lock screen shows the owner's card, the time and the
password as stars; Backspace and Esc edit it, Enter tries it. After three
wrong tries each waits, 5 seconds doubling to 5 minutes. The password is
printable ASCII (letters, digits, signs and spaces between), so any keyboard
layout types it. It sits in the settings file as it is: the lock keeps
casual hands off, not someone who can read the board's files or copy
settings over its console. Beneath the lock the apps go on (a recording,
sending), and a recording's switch still stops it. The owner's card also
shows in Applications above the device's lines where the icons leave room.

## Keys and passwords

Keys and passwords (the lock's too) are never shown, not even by their length: the list says
`Set (hidden)` or `Not set`. Enter on one opens a box where a new one can
be typed (it shows as stars) to replace it, or Clear takes it out; an empty
box keeps the one stored. A network's box has its name and its password:
an empty password keeps the one stored, or for a new name means an open
network, and Forget takes the network out.

The settings file stays on the device: `tools/device_settings.py` prints only the names of the settings it sends, and the board never sends the file back ([Settings](User-Getting-Started.md#settings)). A key for SSH should be one made for the device alone, so that it can be taken off each server if the device is lost ([SSH terminal](User-Terminal.md)).
