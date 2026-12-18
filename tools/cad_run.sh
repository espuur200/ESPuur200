#!/bin/sh
# Run a heavy CAD job (build123d scripts such as hardware/own_device/case.py, kicad-cli's STEP
# export, renders of the boards) so that, when memory runs out, the job is what goes and not the
# editor:
#
#   tools/cad_run.sh ../case/.venv/bin/python case.py
#
# - It refuses to start while another job run through it is still running (one at a time).
# - It refuses to start with less than ESP200_CAD_NEED_GB (default 10) of MemAvailable, and lists
#   the processes holding the most memory, so that they can be closed first.
# - It runs the job in a systemd scope of its own, capped at what was available less 2 GB (at
#   most 12 GB), with no swap, so the job stops at its cap before the machine runs short.
# - It sets the job's OOM score adjustment to 1000, so that if the machine runs short anyway, the
#   kernel kills the job before the editor (whose processes have 300).
set -eu

[ $# -ge 1 ] || { echo "usage: $0 COMMAND [ARGS...]" >&2; exit 2; }

need_gb=${ESP200_CAD_NEED_GB:-10}
avail_kb=$(awk '/^MemAvailable:/ {print $2}' /proc/meminfo)
if [ "$avail_kb" -lt $((need_gb * 1024 * 1024)) ]; then
    echo "cad_run: only $((avail_kb / 1024)) MB available, $need_gb GB needed; not started." >&2
    echo "cad_run: the largest processes (RSS, MB):" >&2
    ps -eo rss=,comm= --sort=-rss | head -6 | awk '{printf "  %6d %s\n", $1 / 1024, $2}' >&2
    exit 3
fi

cap_kb=$((avail_kb - 2 * 1024 * 1024))
max_kb=$((12 * 1024 * 1024))
[ "$cap_kb" -le "$max_kb" ] || cap_kb=$max_kb

lock=${XDG_RUNTIME_DIR:-/tmp}/esp200-cad.lock
echo "cad_run: $((avail_kb / 1024)) MB available, capped at $((cap_kb / 1024)) MB" >&2
flock -n -E 4 "$lock" \
    systemd-run --user --scope --quiet -p MemoryMax="${cap_kb}K" -p MemorySwapMax=0 \
    choom -n 1000 -- "$@" || {
        rc=$?
        [ "$rc" -ne 4 ] || echo "cad_run: another job run through cad_run.sh is still running; not started." >&2
        exit "$rc"
    }
