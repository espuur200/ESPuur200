#!/bin/sh
# Run test_ssh_live against a private sshd: started here as the current
# user, on a local port, with a host key and client keys made for the run.
# Nothing outside the temporary folder is read or changed; SFTP works in
# its files folder. Exits 77 (the test is skipped) when sshd or ssh-keygen
# is missing or will not start.
#
#   ssh_live.sh TEST_BINARY

set -u
bin=$1
sshd=$(command -v sshd || echo /usr/sbin/sshd)
[ -x "$sshd" ] && command -v ssh-keygen >/dev/null || exit 77

dir=$(mktemp -d) || exit 77
trap 'if [ -f "$dir/sshd.pid" ]; then kill "$(cat "$dir/sshd.pid")" 2>/dev/null; fi; rm -rf "$dir"' EXIT

ssh-keygen -q -t ed25519 -N '' -f "$dir/host_key" &&
ssh-keygen -q -t ed25519 -N '' -f "$dir/key" &&
ssh-keygen -q -t ed25519 -N 'open sesame' -f "$dir/locked_key" || exit 77
cat "$dir/key.pub" "$dir/locked_key.pub" > "$dir/authorized_keys"
chmod 600 "$dir/authorized_keys"

port=$(( 20000 + $$ % 20000 ))
cat > "$dir/sshd_config" <<EOF
Port $port
ListenAddress 127.0.0.1
HostKey $dir/host_key
AuthorizedKeysFile $dir/authorized_keys
PidFile $dir/sshd.pid
UsePAM no
StrictModes no
PasswordAuthentication no
KbdInteractiveAuthentication no
PubkeyAuthentication yes
Subsystem sftp internal-sftp -d $dir/files
EOF
mkdir "$dir/files" || exit 77

"$sshd" -f "$dir/sshd_config" -E "$dir/sshd.log" || exit 77
i=0
while [ ! -f "$dir/sshd.pid" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
[ -f "$dir/sshd.pid" ] || exit 77

"$bin" "$port" "$(id -un)" "$dir/key" "$dir/locked_key" "$dir/known_hosts" "$dir/files"
rc=$?
[ $rc -eq 0 ] || cat "$dir/sshd.log" >&2
exit $rc
