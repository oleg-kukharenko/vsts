#!/bin/bash
# scripts/stop_system.sh — stop all telemetry processes
set -e

echo "=== Stopping telemetry system ==="

# NOTE: killall truncates process names to 15 chars (/proc/PID/comm),
# so "emitter_telemetry" (19 chars) would be missed. Use pkill -f instead.

# 0. Thaw cgroups frozen by drm_manager: a frozen process does not handle
#    SIGTERM until it is thawed.
for f in /sys/fs/cgroup/telemetry.slice/*/cgroup.freeze; do
    [ -w "$f" ] && echo 0 >"$f" 2>/dev/null || true
done

# 1. Graceful stop (SIGTERM)
echo "  Sending SIGTERM..."
killall -q mqtt_export_service emitter_video_gui telemetry_poc drm_manager passenger_counter emitter_depth 2>/dev/null || true
pkill -f 'build/emitter_telemetry' 2>/dev/null || true

sleep 2

# 2. Force kill (SIGKILL) anything still alive
echo "  Force-killing remaining..."
killall -9 -q mqtt_export_service emitter_video_gui telemetry_poc drm_manager passenger_counter emitter_depth 2>/dev/null || true
pkill -9 -f 'build/emitter_telemetry' 2>/dev/null || true

# 3. Clean up stale sockets, lock files, and temp files
rm -f /tmp/telemetry_daemon.sock /tmp/drm.sock /tmp/telemetry_poc.lock \
      /tmp/drm_bus_context.json /tmp/drm_depth_active \
      /tmp/telemetry_gps.fifo /tmp/telemetry_sensors.json /tmp/telemetry_rssi.json 2>/dev/null || true

echo "=== Telemetry system stopped ==="
