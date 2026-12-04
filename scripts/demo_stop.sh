#!/usr/bin/env bash
# scripts/demo_stop.sh — stop the demo started by scripts/demo.sh.
#
#   ./scripts/demo_stop.sh          stop all processes, unfreeze and remove cgroups
#   ./scripts/demo_stop.sh --clean  also delete demo-data/ (storage image, logs, exports)
#
# vcan0 and the drm_manager capabilities are left in place; remove them with
#   sudo ip link delete vcan0
#   sudo setcap -r build/drm_manager

set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
DEMO_DIR="${DEMO_DIR:-$ROOT/demo-data}"

# Unfreeze first: a frozen process ignores SIGTERM until it is thawed.
SLICE=/sys/fs/cgroup/telemetry.slice
if [ -d "$SLICE" ]; then
    for f in "$SLICE"/*/cgroup.freeze "$SLICE"/cgroup.freeze; do
        [ -w "$f" ] && echo 0 >"$f" 2>/dev/null
    done
fi

for pidfile in "$DEMO_DIR/dashboard.pid"; do
    [ -f "$pidfile" ] && kill "$(cat "$pidfile")" 2>/dev/null; rm -f "$pidfile"
done
./scripts/stop_system.sh
if [ -f "$DEMO_DIR/mosquitto.pid" ]; then
    kill "$(cat "$DEMO_DIR/mosquitto.pid")" 2>/dev/null
    rm -f "$DEMO_DIR/mosquitto.pid"
fi

# Remove the cgroups created by drm_manager (only empty ones can be removed).
if [ -d "$SLICE" ]; then
    sleep 1
    for d in "$SLICE"/*/; do rmdir "$d" 2>/dev/null; done
    rmdir "$SLICE" 2>/dev/null
    [ -d "$SLICE" ] && echo "note: $SLICE still exists (processes left in it?)"
fi

if [ "${1:-}" = "--clean" ]; then
    rm -rf "$DEMO_DIR"
    echo "removed $DEMO_DIR"
fi
echo "Demo stopped."
