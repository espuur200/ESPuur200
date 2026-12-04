#!/usr/bin/env python3
"""Copy a settings file to the device over its USB console.

    python3 tools/device_settings.py
    python3 tools/device_settings.py ~/.config/esp200/settings.env wifi.env

The files (by default ~/.config/esp200/settings.env, the simulator's) are
joined in the order given, so a later file's value for a name wins, and
sent to the board without their comment and blank lines, which saves them as its settings file in the flash
partition (port/cores3, CONFIG_ESP200_SETTINGS_UPLOAD; the protocol is in
port/components/e200port/settings_upload.c). The board reads its settings when it
starts, so it is restarted afterwards unless --no-reset is given; an
unsaved note on it is lost then.

The terminal's files go with them, into the same partition. The private
key named by E200_SSH_KEY is sent as the board's /flash/ssh_key, with the
public key beside it (the same name and ".pub") when there is one, and
E200_SSH_KEY is changed to /flash/ssh_key in what is sent. The host aliases
(~/.config/esp200/ssh_config, or --ssh-config FILE) are sent as
/flash/ssh_config, with each IdentityFile naming that key changed the same
way. The board holds one key: an alias naming another is refused. With
--no-ssh none of this is sent and E200_SSH_KEY goes as it is.

The board's libssh2 (on mbedTLS) has no Ed25519: use an ECDSA key, or an
RSA key in PEM format. For a key in OpenSSH's own format the .pub file is
needed, as the board cannot work out the public key from it.

The settings hold the API key and the Wi-Fi password, and the key file is
secret: this tool prints only the names it sends, never a value, and the
board never sends a file back.

Needs pyserial. Close idf.py monitor first.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from device_screenshot import Board, fnv1a  # noqa: E402

COMMAND = b"\x1dS"
MAX_LEN = 4096
BOARD_KEY = "/flash/ssh_key"
DEFAULT_SSH_CONFIG = "~/.config/esp200/ssh_config"


def setting_value(data, name):
    """The last value given for `name` in settings text, or None."""
    value = None
    for m in re.finditer(rb"^\s*(?:export\s+)?" + name.encode() + rb"\s*=(.*)$", data, re.M):
        v = m.group(1).strip()
        if len(v) >= 2 and v[:1] in (b'"', b"'") and v[-1:] == v[:1]:
            v = v[1:-1]
        value = v.decode()
    return value


def same_file(a, b):
    a, b = os.path.expanduser(a), os.path.expanduser(b)
    try:
        return os.path.samefile(a, b)
    except OSError:
        return os.path.abspath(a) == os.path.abspath(b)


def board_ssh_config(path, key):
    """The alias file with IdentityFile changed to the board's key."""
    out = []
    with open(path, "rb") as f:
        for line in f.read().decode().splitlines():
            m = re.match(r"^(\s*IdentityFile)(\s*=\s*|\s+)(.*?)\s*$", line, re.I)
            if m:
                value = m.group(3).strip('"')
                if not key or not same_file(value, key):
                    raise SystemExit(f"{path}: IdentityFile {value} is not E200_SSH_KEY's key; "
                                     "the board holds only that one")
                line = m.group(1) + " " + BOARD_KEY
            out.append(line)
    return ("\n".join(out) + "\n").encode()


def send(board, data, name=None):
    """Send one file; name None is the settings file."""
    if len(data) > MAX_LEN:
        what = name or "the settings"
        raise SystemExit(f"{what} is {len(data)} bytes; the board takes {MAX_LEN} at most")
    head = b"%d %08x" % (len(data), fnv1a(data))
    if name:
        head += b" " + name.encode()
    board.s.reset_input_buffer()
    board.s.write(COMMAND + head + b"\n")
    board.s.flush()
    # The contents go only once the board says it took the command: a board
    # that missed it would type them into the open note as keys.
    for line in board.lines(5):
        if line.startswith("[e200-settings "):
            result = line[len("[e200-settings "):-1]
            if result == "ready":
                break
            raise SystemExit(f"the board said, for {name or 'the settings'}: {result}")
        board.log(line)
    else:
        raise SystemExit("the board did not take the command; nothing secret was sent "
                         "(is it still starting, or is its firmware older than the \"ready\" "
                         "answer?); try again")
    board.s.write(data)
    board.s.flush()
    for line in board.lines(5):
        if line.startswith("[e200-settings "):
            result = line[len("[e200-settings "):-1]
            if result != "ok":
                raise SystemExit(f"the board said, for {name or 'the settings'}: {result}")
            return
        board.log(line)
    raise SystemExit("no answer from the board (is CONFIG_ESP200_SETTINGS_UPLOAD on?)")


def main():
    ap = argparse.ArgumentParser(description="Copy a settings file to the device.")
    ap.add_argument("files", nargs="*",
                    default=[os.path.expanduser("~/.config/esp200/settings.env")],
                    help="settings files, joined in order (default: the simulator's)")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0", help="serial port (default %(default)s)")
    ap.add_argument("--no-reset", action="store_true",
                    help="do not restart the board (the settings apply at its next start)")
    ap.add_argument("--ssh-config", default=DEFAULT_SSH_CONFIG,
                    help="host alias file to send (default %(default)s, if it is there)")
    ap.add_argument("--no-ssh", action="store_true",
                    help="send neither the SSH key nor the alias file")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the board's log")
    args = ap.parse_args()

    data = b""
    for path in args.files:
        with open(path, "rb") as f:
            part = f.read()
        if part and not part.endswith(b"\n"):
            part += b"\n"
        # Comment and blank lines stay on the dev machine: the board's
        # settings file has room for 4 KB, and a commented file is larger.
        data += b"".join(line for line in part.splitlines(keepends=True)
                         if line.strip() and not line.lstrip().startswith(b"#"))

    # The terminal's files: read them all before sending anything.
    files = []  # (board name, contents)
    if not args.no_ssh:
        key = setting_value(data, "E200_SSH_KEY")
        if key:
            key_path = os.path.expanduser(key)
            with open(key_path, "rb") as f:
                files.append(("ssh_key", f.read()))
            if os.path.exists(key_path + ".pub"):
                with open(key_path + ".pub", "rb") as f:
                    files.append(("ssh_key.pub", f.read()))
            else:
                print(f"note: no {key}.pub; a key in OpenSSH's format will not work on the board",
                      file=sys.stderr)
            data = re.sub(rb"^(\s*(?:export\s+)?E200_SSH_KEY\s*=).*$",
                          lambda m: m.group(1) + BOARD_KEY.encode(), data, flags=re.M)
        config = os.path.expanduser(args.ssh_config)
        if os.path.exists(config):
            files.append(("ssh_config", board_ssh_config(config, key)))
        elif args.ssh_config != DEFAULT_SSH_CONFIG:
            raise SystemExit(f"{args.ssh_config}: no such file")

    if len(data) > MAX_LEN:
        raise SystemExit(f"the settings are {len(data)} bytes; the board takes {MAX_LEN} at most")
    names = sorted({m.group(1).decode() for m in
                    re.finditer(rb"^\s*(?:export\s+)?([A-Za-z_][A-Za-z_0-9]*)\s*=", data, re.M)})
    print("sending:", ", ".join(names) if names else "(no settings)")
    if files:
        print("and the files:", ", ".join(name for name, _ in files))
    if not any(n.startswith("E200_WIFI_SSID") for n in names):
        print("note: no E200_WIFI_SSID, so the board will stay offline", file=sys.stderr)

    board = Board(args.port, args.verbose)
    for name, contents in files:
        send(board, contents, name)
    send(board, data)
    print("saved on the board")
    if not args.no_reset:
        board.reset()
        print("the board has started again with them")


if __name__ == "__main__":
    main()
