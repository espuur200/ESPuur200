# SSH terminal

Written for people using an ESPuur200.

Open the terminal from Applications (Fn+2, or T in the launcher), or
with Ctrl+F10 from the editor. Type
`user@host`, `user@host:port` or an alias (see below), or pick an alias
with Up and Down, and press Enter (F10); F9 or Esc goes back. A host seen for the first time shows its key's SHA-256
fingerprint and asks whether to trust it (Y or F10, N or F9); a trusted key is kept, and a host
whose key has changed is refused. The login uses the key file named by
`E200_SSH_KEY` if the server takes it (its passphrase is asked for if it
has one), and otherwise asks for a password. Nothing typed for a password
or passphrase is shown, and it is wiped from memory once used.

While the shell runs, every key goes to the remote program, the function
keys too, so the device's own commands move to Ctrl and the screen has no
key bar:

| Keys | Action |
|---|---|
| Ctrl+F1 | Help (F1 alone before connecting), at its page for a session; keys as in the editor's help, and Ctrl+F1 closes it too. While it shows, no key goes to the remote program; the session goes on underneath. |
| Alt alone or Menu | The menus, over the session too: Session (End Session), View (Font Size), Quit, Help. No terminal sends Alt alone, so the remote program loses nothing; Alt with a key still goes to it, as Meta. |
| Ctrl+F3 | Change the font size; the remote side is told the new size |
| Ctrl+F8 | End the session |
| Ctrl+F10 | The app used last, usually the editor. The session goes on. |
| Ctrl+Alt++, Ctrl+Alt+- | The display brighter, dimmer, as in the editor; not sent to the remote program |
| Ctrl+Alt+Up, Ctrl+Alt+Down | The sound louder, quieter, as in the editor; not sent to the remote program |
| Fn+Space, Ctrl+Alt+R | A full refresh of an e-paper screen, as in the editor; not sent to the remote program, on any device |
| Ctrl+Space | Japanese input on or off (so does the Kana key). Settled text is sent as if typed. Ctrl+\ goes to the remote program, and Ctrl+@ sends the NUL that Ctrl+Space would. |
| Shift+PgUp, Shift+PgDn | Scroll back through older lines |
| Fn+8, Fn+1 to Fn+7 | Applications and the apps, as everywhere |

Every other key goes to the remote program: F1-F10 alone, Esc, Ctrl+\
and Ctrl and Alt chords (also while Japanese input is on, as long as
nothing is being composed). A keyboard's F13-F20 are taken as Fn+1 to Fn+8.

When the session is over its last screen stays; Enter or F10 connects
again, and Esc or F9 goes back to the editor.

Closing the terminal (F6 in the launcher), or the simulator's window, asks
`End session?` while a session is there: Y or F10 ends it, N, Esc or F9
keeps it and stays in the terminal. Closing the window asks each open app
in turn, the editor about unsaved changes first.

| Setting | Meaning | Default |
|---|---|---|
| `E200_SSH_HOST` | `user@host[:port]` offered first | none |
| `E200_SSH_KEY` | Private key file to log in with (OpenSSH or PEM format) | none |

**Aliases.** `~/.config/esp200/ssh_config` (or `--ssh-config FILE`) gives
hosts short names, in the form of OpenSSH's `~/.ssh/config`, so entries
can be copied from there:

```
Host home
    HostName 192.0.2.10
    User me
    IdentityFile ~/.config/esp200/id_ecdsa

Host work
    HostName work.example.org
    User alice
    Port 2222
```

Only `Host`, `HostName`, `User`, `Port` and `IdentityFile` are read.
Settings before the first `Host`, or under `Host *`, apply to every host.
A host that needs `ProxyJump` or `ProxyCommand` is refused. What you type
wins over the file: `bob@work` logs in as bob.

**A key for the device.** Make a key for the device alone, keep it outside
the vault, and give each server its public half. The board's libssh2 runs
on mbedTLS, which has no Ed25519, so make an ECDSA key (or an RSA key in
PEM format); the simulator takes the same key:

```sh
ssh-keygen -t ecdsa -b 256 -f ~/.config/esp200/id_ecdsa -C esp200
ssh-copy-id -i ~/.config/esp200/id_ecdsa.pub me@server
```

Then name it with `IdentityFile` in the alias file, or for every host with
`E200_SSH_KEY=/home/me/.config/esp200/id_ecdsa` in `settings.env`, and copy
it to the board with `tools/device_settings.py` ([Settings](User-Getting-Started.md#settings)), which sends the
`.pub` file too. The board needs that file, as it cannot work out the
public key from a key in OpenSSH's format. A key with a passphrase is
asked for it on each connection. On the board, unlocking the key takes
some 5 s (OpenSSH's default of 16 bcrypt rounds or more; `ssh-keygen -a`
sets fewer, which also makes a stolen key file easier to break). If the
device is lost, take its public key out of each server's
`~/.ssh/authorized_keys`.

On the board, Enter on the connect screen also wakes Wi-Fi if idle had
turned it off, so the connection is tried again for up to 30 s while
Wi-Fi and the tailnet come back.

Trusted host keys are kept in `~/.local/share/esp200/known_hosts`, one
`host:port type SHA256:fingerprint` line each, apart from OpenSSH's own
file. `--known-hosts FILE` names another. To accept a changed key, take the
host's line out of the file. A `--screenshot` run never connects.

## On the device

The SSH terminal works on the board too (`CONFIG_ESP200_SSH`, on by
default), with libssh2 on ESP-IDF's mbedTLS: see "A key for the device" above for the key it needs. The log has a line for the
handshake and one for the key login, each with its time, the memory left
and the worker's stack margin, and the methods agreed. While a session is
open, Wi-Fi stays on through idle.
