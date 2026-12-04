#!/usr/bin/env bash
# scripts/demo.sh — run the whole VSTS system on one x86-64 machine with
# emulated cameras and telemetry. See README "Quick start" and
# docs/deployment.md for what runs where.
#
#   ./scripts/demo.sh            build, prepare and start (4 cameras)
#   ./scripts/demo_export.sh     export one minute of camera 1 to MKV
#   ./scripts/demo_stop.sh       stop everything (--clean also deletes demo-data/)
#
# Variables:
#   DEMO_CAMERAS     2..20 cameras (default 4)
#   DEMO_STORAGE_GB  size of the storage image in GB (default 4)
#   DEMO_PORT        dashboard port (default 5001)
#   DEMO_HOST        dashboard listen address (default 127.0.0.1; the Docker
#                    image sets 0.0.0.0 and publishes the port on the host's
#                    loopback only)
#   DEMO_DIR         runtime data directory (default ./demo-data)
#   DEMO_SKIP_BUILD  1 = do not rebuild
#
# Root is used only for: loading the vcan kernel module and creating vcan0,
# and giving drm_manager the cap_dac_override and cap_kill capabilities.
# Each sudo call is announced before it runs.
#
# The daemon writes to a pre-allocated image file in DEMO_DIR, never to a
# disk. The resource manager changes cgroups and can freeze the processes it
# manages: run the demo in a VM or on a machine you can spare.

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

DEMO_CAMERAS="${DEMO_CAMERAS:-4}"
DEMO_STORAGE_GB="${DEMO_STORAGE_GB:-4}"
DEMO_PORT="${DEMO_PORT:-5001}"
DEMO_HOST="${DEMO_HOST:-127.0.0.1}"
DEMO_DIR="$(mkdir -p "${DEMO_DIR:-$ROOT/demo-data}" && cd "${DEMO_DIR:-$ROOT/demo-data}" && pwd)"
CLIP_SECONDS="${DEMO_CLIP_SECONDS:-3600}"

step() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
info() { printf '    %s\n' "$*"; }
die()  { printf '\n\033[1;31mERROR: %s\033[0m\n' "$*" >&2; exit 1; }
as_root() {
    printf '    \033[1;33msudo: %s\033[0m\n' "$1"; shift
    sudo "$@"
}
t0=$(date +%s)
elapsed() { echo "$(( $(date +%s) - t0 ))s"; }

# ---------------------------------------------------------------- checks
step "Checking the system"
[ "$(uname -m)" = "x86_64" ] || die "x86-64 only (found $(uname -m))"
if [ -r /etc/os-release ]; then
    . /etc/os-release
    [ "${ID:-}" = "ubuntu" ] && [ "${VERSION_ID:-}" = "24.04" ] \
        || info "note: tested on Ubuntu 24.04, found ${PRETTY_NAME:-unknown}"
fi
missing=()
for t in cmake ninja pkg-config gcc g++ ffmpeg ffprobe mosquitto gst-launch-1.0 go ip; do
    command -v "$t" >/dev/null || missing+=("$t")
done
[ ${#missing[@]} -eq 0 ] || die "missing tools: ${missing[*]}
    Install the packages from docs/deployment.md section 2 (Go from go.dev)."
for el in rtspsrc rtph264depay rtph265depay h264parse h265parse tcpclientsink tsdemux; do
    gst-inspect-1.0 "$el" >/dev/null 2>&1 \
        || die "GStreamer element '$el' missing: sudo apt install gstreamer1.0-plugins-good gstreamer1.0-plugins-bad"
done
[ "$(stat -fc %T /sys/fs/cgroup)" = "cgroup2fs" ] \
    || die "cgroups v2 required (/sys/fs/cgroup is $(stat -fc %T /sys/fs/cgroup))"
if [ -S /tmp/telemetry_daemon.sock ] || pgrep -x telemetry_poc >/dev/null; then
    die "a VSTS daemon is already running on this machine. Stop it first
    (./scripts/demo_stop.sh or ./scripts/stop_system.sh); the demo shares its socket names."
fi
case "$DEMO_CAMERAS" in ''|*[!0-9]*) die "DEMO_CAMERAS must be a number" ;; esac
[ "$DEMO_CAMERAS" -ge 2 ] && [ "$DEMO_CAMERAS" -le 20 ] || die "DEMO_CAMERAS must be 2..20"
fstype="$(stat -fc %T "$DEMO_DIR")"
[ "$fstype" != "tmpfs" ] || die "$DEMO_DIR is on tmpfs; put DEMO_DIR on ext4 or xfs"
need_mb=$(( DEMO_STORAGE_GB * 1024 + DEMO_CAMERAS * 700 + 500 ))
free_mb=$(( $(df -Pk "$DEMO_DIR" | awk 'NR==2{print $4}') / 1024 ))
[ "$free_mb" -ge "$need_mb" ] || die "need about ${need_mb} MB free in $DEMO_DIR, have ${free_mb} MB"
info "ok: $(nproc) CPUs, ${free_mb} MB free, cgroups v2, $DEMO_CAMERAS cameras"

# ---------------------------------------------------------------- build
if [ "${DEMO_SKIP_BUILD:-0}" != "1" ]; then
    step "Building ($(elapsed))"
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release >"$DEMO_DIR/cmake.log" 2>&1 \
        || { tail -20 "$DEMO_DIR/cmake.log"; die "cmake failed, see $DEMO_DIR/cmake.log"; }
    ninja -C build >"$DEMO_DIR/build.log" 2>&1 \
        || { grep -m5 -E 'error|FAILED' "$DEMO_DIR/build.log"; die "build failed, see $DEMO_DIR/build.log"; }
    (cd src/web_server_go && CGO_ENABLED=0 go build -o "$ROOT/build/telemetry_web_server" .) \
        || die "Go build failed"
    info "done"
fi

# ---------------------------------------------------------------- config
step "Writing demo configuration ($(elapsed))"
IMG="$DEMO_DIR/storage.img"
CFG="$DEMO_DIR/system.yaml"
# system.yaml with the first DEMO_CAMERAS streams and the image as storage
awk -v n="$DEMO_CAMERAS" -v img="$IMG" '
    /^cameras:/ {c=1}
    c && /^[a-z]/ && !/^cameras:/ {c=0}
    c && !/^[ \t]*#/ && /- *\{ *id:/ { k++; if (k > n) next }
    /^storage:/ {s=1}
    s && /^[a-z]/ && !/^storage:/ {s=0}
    s && /^  device:/ { print "  device: \"" img "\"   # demo image file"; next }
    { print }
' config/system.yaml >"$CFG"
grep -q "device: \"$IMG\"" "$CFG" || die "could not set storage.device in $CFG"
export TL_CONFIG="$CFG"
info "$CFG"

# ---------------------------------------------------------------- media
step "Camera clips ($(elapsed))"
need_media=0
for ((i = 1; i <= DEMO_CAMERAS; i++)); do [ -s "src/media/cam$i.ts" ] || need_media=1; done
if [ "$need_media" = "1" ]; then
    CAMERAS="$DEMO_CAMERAS" DURATION="$CLIP_SECONDS" ./scripts/make_demo_media.sh
else
    info "src/media/cam1..$DEMO_CAMERAS.ts exist, reusing"
fi

# ---------------------------------------------------------------- storage
step "Storage image ($(elapsed))"
if [ ! -f "$IMG" ]; then
    fallocate -l "${DEMO_STORAGE_GB}G" "$IMG" 2>/dev/null || truncate -s "${DEMO_STORAGE_GB}G" "$IMG"
    info "created $IMG (${DEMO_STORAGE_GB} GB), formatting"
    mkdir -p logs
    TELEMETRY_FORMAT_STORAGE=1 ./build/telemetry_poc --foreground >"$DEMO_DIR/format.log" 2>&1 &
    fpid=$!
    for _ in $(seq 1 120); do
        grep -q 'Storage initialized successfully' "$DEMO_DIR/format.log" 2>/dev/null && break
        kill -0 "$fpid" 2>/dev/null || break
        sleep 1
    done
    kill -TERM "$fpid" 2>/dev/null || true
    wait "$fpid" 2>/dev/null || true
    rm -f /tmp/telemetry_daemon.sock /tmp/telemetry_poc.lock
    grep -q 'Storage initialized successfully' "$DEMO_DIR/format.log" \
        || { tail -20 "$DEMO_DIR/format.log"; die "formatting failed, see $DEMO_DIR/format.log"; }
    grep -m1 'Auto-sized' "$DEMO_DIR/format.log" | sed 's/^/    /' || true
else
    info "$IMG exists, keeping its recording"
fi

# ---------------------------------------------------------------- privileges
step "Privileged setup ($(elapsed))"
if ! ip link show vcan0 >/dev/null 2>&1; then
    # The module may already be loaded (always the case in a container, which
    # cannot load modules itself); load it only if creating vcan0 fails.
    if ! as_root "create the vcan0 interface (virtual CAN bus for the J1939 emulator)" \
            ip link add dev vcan0 type vcan 2>/dev/null; then
        as_root "load the vcan kernel module" modprobe vcan \
            || die "cannot load vcan; on cloud kernels: sudo apt install linux-modules-extra-\$(uname -r)"
        as_root "create the vcan0 interface" ip link add dev vcan0 type vcan
    fi
fi
ip link show vcan0 | grep -q ',UP' || as_root "bring vcan0 up" ip link set vcan0 up
if ! getcap build/drm_manager 2>/dev/null | grep -q cap_kill; then
    as_root "let drm_manager write cgroup files and signal processes (setcap)" \
        setcap cap_dac_override,cap_kill+ep build/drm_manager
fi
info "vcan0 up, drm_manager capabilities set"

# ---------------------------------------------------------------- broker
step "Starting Mosquitto on 127.0.0.1:1884 and :9001 ($(elapsed))"
cat >"$DEMO_DIR/mosquitto.conf" <<EOF
per_listener_settings true
listener 1884 127.0.0.1
allow_anonymous true
listener 9001 127.0.0.1
protocol websockets
allow_anonymous true
pid_file $DEMO_DIR/mosquitto.pid
log_dest file $DEMO_DIR/mosquitto.log
EOF
if [ -f "$DEMO_DIR/mosquitto.pid" ] && kill -0 "$(cat "$DEMO_DIR/mosquitto.pid")" 2>/dev/null; then
    info "already running"
else
    mosquitto -c "$DEMO_DIR/mosquitto.conf" -d
    sleep 1
    kill -0 "$(cat "$DEMO_DIR/mosquitto.pid")" 2>/dev/null \
        || die "Mosquitto did not start (port 1884 or 9001 taken?), see $DEMO_DIR/mosquitto.log"
fi

# ---------------------------------------------------------------- recorder
step "Starting emulators, daemon, resource manager, MQTT bridge ($(elapsed))"
export EXPORT_LOCAL_DIR="$DEMO_DIR/exports"
export STAND_MQTT_PORT=1884
mkdir -p "$EXPORT_LOCAL_DIR" logs
TELEMETRY_POC_HOME="$ROOT" ./scripts/telemetry-autostart.sh >"$DEMO_DIR/autostart.log" 2>&1 \
    || { cat "$DEMO_DIR/autostart.log"; die "autostart failed"; }
sed 's/^/    /' "$DEMO_DIR/autostart.log"

# ---------------------------------------------------------------- dashboard
step "Starting the dashboard on $DEMO_HOST:$DEMO_PORT ($(elapsed))"
(
    cd src/web_server_go
    STAND_LOCAL=1 STAND_WORK_DIR="$ROOT" \
    setsid "$ROOT/build/telemetry_web_server" --host "$DEMO_HOST" --port "$DEMO_PORT" \
        --exports "$EXPORT_LOCAL_DIR" --mqtt-ws http://127.0.0.1:9001 \
        </dev/null >"$DEMO_DIR/dashboard.log" 2>&1 &
    echo $! >"$DEMO_DIR/dashboard.pid"
)
for _ in $(seq 1 20); do
    curl -fs "http://127.0.0.1:$DEMO_PORT/api/system/status" >/dev/null 2>&1 && break
    sleep 0.5
done
curl -fs "http://127.0.0.1:$DEMO_PORT/api/system/status" >/dev/null \
    || die "dashboard did not start, see $DEMO_DIR/dashboard.log"

step "Running ($(elapsed))"
cat <<EOF
    Dashboard:   http://127.0.0.1:$DEMO_PORT/?operator=Example%20Transit&bus=DEMO-001
                 (map, gauges and charts update within a minute;
                  start a scenario on the "DRM" tab)
    Camera 1:    ffplay -rtsp_transport tcp rtsp://127.0.0.1:8554/stream
    Export:      ./scripts/demo_export.sh      (one minute of camera 1 to MKV)
    Logs:        logs/ and $DEMO_DIR/
    Stop:        ./scripts/demo_stop.sh        (--clean deletes $DEMO_DIR)
EOF
