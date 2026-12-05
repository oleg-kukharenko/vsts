#!/bin/bash
# scripts/telemetry-autostart.sh — auto-start all telemetry processes
# Used by systemd telemetry.service on the stand.
set -e

DIR="${TELEMETRY_POC_HOME:-$(cd "$(dirname "$0")/.." && pwd)}"
cd "$DIR"
mkdir -p logs

# Network topology (VPS_HOST, STAND_TUNNEL_PORT, STAND_MQTT_PORT) — deployed
# from config/network.env by scripts/deploy.sh. Optional: the defaults below
# cover a stand running before its first deploy.
if [ -f /etc/telemetry/network.env ]; then
    set -a; . /etc/telemetry/network.env; set +a
fi

echo "[$(date)] Starting telemetry system..."

# Ensure vcan0 is up (needed for CAN emulation). sudo only when something is
# missing, so a prepared host (scripts/setup_vcan.sh, demo) needs no password.
if ! ip link show vcan0 >/dev/null 2>&1; then
    sudo modprobe vcan 2>/dev/null || true
    sudo ip link add dev vcan0 type vcan 2>/dev/null || true
fi
ip link show vcan0 2>/dev/null | grep -q ',UP' || sudo ip link set vcan0 up 2>/dev/null || true

# Stop any previously running processes
# NOTE: killall truncates process names to 15 chars (/proc/PID/comm).
# "emitter_telemetry" (19 chars) becomes "emitter_telemet" → killall misses it.
# Use pkill -f (matches full cmdline) instead.
echo "  Stopping old processes..."
killall -q mqtt_export_service emitter_video_gui telemetry_poc drm_manager 2>/dev/null || true
pkill -9 -f 'build/emitter_telemetry' 2>/dev/null || true
sleep 1
# The daemon saves its index and superblock on SIGTERM and can then take
# a minute to close 20 camera streams. Removing its lock file and starting
# a second daemon meanwhile put two writers on the same storage device, so
# wait for it to exit; after 90 s kill it (the index is saved by then).
for _ in $(seq 1 90); do
    pidof telemetry_poc >/dev/null || break
    sleep 1
done
if pidof telemetry_poc >/dev/null; then
    echo "  telemetry_poc did not exit in 90 s, killing it"
    killall -9 -q telemetry_poc 2>/dev/null || true
    sleep 1
fi
# Clean up stale sockets, lock files, and root-owned temp files
rm -f /tmp/telemetry_daemon.sock /tmp/drm.sock /tmp/telemetry_poc.lock \
      /tmp/telemetry_gps.fifo /tmp/telemetry_sensors.json /tmp/telemetry_rssi.json \
      /tmp/drm_bus_context.json 2>/dev/null || true

# 1. Telemetry emitter (creates FIFO/vcan — start before daemon so data sources are ready)
setsid ./build/emitter_telemetry </dev/null >"logs/emitter_telemetry.log" 2>&1 &
echo "  emitter_telemetry PID=$!"

# 2. Video emitter (all cameras, offscreen). Skipped with NO_VIDEO_EMITTER=1
#    or with CAMERA_EMULATOR_HOST set (in /etc/telemetry/network.env): the
#    cameras then run on another host (cameras.emitter_host in system.yaml).
if [ "${NO_VIDEO_EMITTER:-0}" != "1" ] && [ -z "${CAMERA_EMULATOR_HOST:-}" ]; then
    QT_QPA_PLATFORM=offscreen setsid ./build/emitter_video_gui --all-on </dev/null >"logs/emitter_video.log" 2>&1 &
    echo "  emitter_video_gui PID=$!"
fi

sleep 2  # wait for emitters to create FIFO/sockets

# 3. Daemon (main process — starts after emitters so data sources are ready)
setsid ./build/telemetry_poc --foreground </dev/null >"logs/daemon.log" 2>&1 &
echo "  telemetry_poc PID=$!"

sleep 5  # daemon needs time to init storage and create IPC socket

# 4. DRM manager (uses setcap cap_dac_override,cap_kill for cgroup access — no sudo)
setsid ./build/drm_manager </dev/null >"logs/drm_manager.log" 2>&1 &
echo "  drm_manager PID=$!"

# 5. MQTT export (must start after all other processes to detect them on first /proc scan)
# Publishes to LOCALHOST, not to the VPS address: the plaintext fleet listener
# on the public IP was closed 2026-10-22, and this service supports neither TLS
# nor username/password. ssh-tunnel.service forwards (-L) our localhost port to
# the VPS broker's localhost listener, so telemetry reaches the dashboard over
# the existing SSH connection. The tunnel must be up for data to flow —
# check with: systemctl status ssh-tunnel
MQTT_HOST=${MQTT_BROKER:-localhost} MQTT_PORT=${STAND_MQTT_PORT:-1884} TL_BURN_SUBS=1 setsid ./build/mqtt_export_service </dev/null >"logs/mqtt_export.log" 2>&1 &
echo "  mqtt_export_service PID=$!"

# NOTE: emitter_depth and passenger_counter are managed by DRM scenario engine
# (spawned on scenario start, killed on stop). Not started at boot.

echo "[$(date)] All processes launched."
