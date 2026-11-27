#!/bin/sh
# A private sshd on this machine's tailnet address, for the board's Filer
# and terminal checks without anyone typing a passphrase (step 19f).
#
#   tools/test_sshd.sh start     # make the keys once, start sshd, print the paths
#   tools/test_sshd.sh stop
#   tools/test_sshd.sh status
#
# Everything is in ~/.local/share/esp200/test-sshd (TEST_SSHD_DIR): a host
# key and a client key made for it (ECDSA P-256, as the board's libssh2 on
# mbedTLS has no Ed25519; the client key has no passphrase), the sshd's
# config and log, and `files`, the scratch folder SFTP works in. It runs
# as the current user on port 2222 (TEST_SSHD_PORT) of `tailscale ip -4`.
# The client key logs in only here, and only to SFTP (inside `files`) or to
# `top -d 0.5` for a terminal: no shell. `start` also writes the files the
# board's settings need, beside the keys:
#
#   test.env      E200_SSH_KEY naming the client key
#   ssh_config    the alias `test` for this sshd
#
#   tools/device_settings.py ~/.config/esp200/settings.env \
#       ~/.config/esp200/tailnet.env ~/.local/share/esp200/test-sshd/test.env \
#       --ssh-config ~/.local/share/esp200/test-sshd/ssh_config
#
# and the usual settings copied again afterwards put the owner's key back.
# The first connect asks for the host key on the board (its fingerprint is
# printed by `start`).

set -eu
dir=${TEST_SSHD_DIR:-$HOME/.local/share/esp200/test-sshd}
port=${TEST_SSHD_PORT:-2222}
sshd=$(command -v sshd || echo /usr/sbin/sshd)
sftp_server=/usr/lib/openssh/sftp-server
[ -x "$sftp_server" ] || sftp_server=/usr/lib/sftp-server

running() {
    [ -f "$dir/sshd.pid" ] && kill -0 "$(cat "$dir/sshd.pid")" 2>/dev/null
}

case "${1:-}" in
start)
    if running; then echo "already running (pid $(cat "$dir/sshd.pid"))"; exit 0; fi
    ip=$(tailscale ip -4 | head -n 1)
    [ -n "$ip" ] || { echo "no tailnet address" >&2; exit 1; }
    mkdir -p "$dir/files"
    chmod 700 "$dir"
    [ -f "$dir/host_key" ] || ssh-keygen -q -t ecdsa -b 256 -N '' -C test-sshd-host -f "$dir/host_key"
    [ -f "$dir/key" ] || ssh-keygen -q -t ecdsa -b 256 -N '' -C esp200-test -f "$dir/key"
    cp "$dir/key.pub" "$dir/authorized_keys"
    chmod 600 "$dir/authorized_keys"
    # SFTP inside files, top for anything else: no shell for the key.
    cat > "$dir/login.sh" <<EOF
#!/bin/sh
case "\${SSH_ORIGINAL_COMMAND:-}" in
*sftp-server*|internal-sftp*) cd "$dir/files" && exec $sftp_server -d "$dir/files" ;;
esac
exec top -d 0.5
EOF
    chmod 700 "$dir/login.sh"
    cat > "$dir/sshd_config" <<EOF
Port $port
ListenAddress $ip
HostKey $dir/host_key
AuthorizedKeysFile $dir/authorized_keys
PidFile $dir/sshd.pid
UsePAM no
StrictModes no
PasswordAuthentication no
KbdInteractiveAuthentication no
PubkeyAuthentication yes
AllowTcpForwarding no
X11Forwarding no
PermitTunnel no
AllowAgentForwarding no
Subsystem sftp $sftp_server
ForceCommand $dir/login.sh
EOF
    printf 'E200_SSH_KEY=%s\n' "$dir/key" > "$dir/test.env"
    printf 'Host test\n  HostName %s\n  Port %s\n  User %s\n  IdentityFile %s\n' \
        "$ip" "$port" "$(id -un)" "$dir/key" > "$dir/ssh_config"
    "$sshd" -f "$dir/sshd_config" -E "$dir/sshd.log"
    i=0
    while ! running && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
    running || { echo "sshd did not start; see $dir/sshd.log" >&2; exit 1; }
    echo "running on port $port (pid $(cat "$dir/sshd.pid")); scratch folder $dir/files"
    ssh-keygen -l -f "$dir/host_key.pub"
    ;;
stop)
    if running; then kill "$(cat "$dir/sshd.pid")"; echo stopped; else echo "not running"; fi
    ;;
status)
    if running; then echo "running (pid $(cat "$dir/sshd.pid"))"; else echo "not running"; fi
    ;;
*)
    echo "usage: $0 start|stop|status" >&2
    exit 2
    ;;
esac
