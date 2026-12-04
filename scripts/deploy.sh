#!/usr/bin/env bash
# scripts/deploy.sh — Unified build + deploy for VSTS Telemetry PoC
#
# Phases:
#   1. Cleanup zombies & stale child processes on stand and VPS.
#   2. Rebuild C/C++ stand binaries (ninja).
#   3. Independent version bump (web += 1 patch+build, mobile += 1 build).
#   4. Build Go web server (CGO_ENABLED=0).
#   5. Build Flutter APK.
#   6. Deploy C/C++ binaries -> stand.
#   7. Deploy Go binary + static + APK + version.json -> VPS.
#   8. Start services on stand and VPS, reload nginx.
#   9. Verify both ends.
#
# Example of a two-machine deployment (recorder + dashboard server), see
# docs/deployment.md section 12. All hosts come from config/network.env
# (copy config/network.env.example):
#   VPS_HOST            dashboard server, reached as root@$VPS_HOST
#   STAND_LAN_SSH       recorder over the LAN, e.g. vsts@192.0.2.12 (optional)
#   STAND_WORK_DIR      repository path on the recorder
#   STAND_TUNNEL_PORT   reverse tunnel port on the server
#
# Usage:
#   ./scripts/deploy.sh                       # server root@$VPS_HOST
#   ./scripts/deploy.sh root@server.example.org
#
# The recorder is reached directly via $STAND_LAN_SSH; if that fails the script
# falls back to the reverse tunnel on the server at localhost:$STAND_TUNNEL_PORT
# (requires $STAND_SSH_KEY on the server, default /etc/telemetry/ssh_key).

set -uo pipefail   # no -e: errors are surfaced explicitly so they don't go silent

# === Configuration ===========================================================
ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
# Single network config — also the EnvironmentFile of the tunnel and of the
# dashboard server's systemd unit.
NETWORK_ENV="$ROOT_DIR/config/network.env"
[ -f "$NETWORK_ENV" ] || { echo "copy config/network.env.example to config/network.env and edit it" >&2; exit 1; }
set -a; . "$NETWORK_ENV"; set +a
[ -n "${STAND_TUNNEL_PORT:-}" ] || { echo "config/network.env must define STAND_TUNNEL_PORT" >&2; exit 1; }
[ -n "${VPS_HOST:-}" ] || [ -n "${1:-}" ] || { echo "config/network.env must define VPS_HOST" >&2; exit 1; }

VPS_REMOTE="${1:-root@${VPS_HOST}}"
STAND_HOST="${STAND_LAN_SSH:-}"
STAND_BIN_DIR="${STAND_WORK_DIR:-/home/vsts/vsts}/build"
STAND_SSH_KEY_ON_VPS="${STAND_SSH_KEY:-/etc/telemetry/ssh_key}"
GO_DIR="$ROOT_DIR/src/web_server_go"
BUILD_DIR="$ROOT_DIR/build"
GO_BINARY="$BUILD_DIR/telemetry_web_server"
MOBILE_DIR="$ROOT_DIR/mobile"
FLUTTER="$HOME/flutter/bin/flutter"
GO_VERSION_JSON="$GO_DIR/app/version.json"
PUBSPEC="$MOBILE_DIR/pubspec.yaml"

STAND_BINS=(telemetry_poc emitter_telemetry emitter_video_gui drm_manager
            mqtt_export_service emitter_depth event_query incident_report
            passenger_counter)

# === Helpers =================================================================
log()  { printf '\033[1;36m[%s]\033[0m %s\n' "$1" "$2"; }
warn() { printf '\033[1;33m[%s] WARN: %s\033[0m\n' "$1" "$2" >&2; }
die()  { printf '\033[1;31m[%s] ERROR: %s\033[0m\n' "$1" "$2" >&2; exit 1; }
indent() { sed 's/^/    /'; }

STAND_DIRECT=0
if [ -n "$STAND_HOST" ] && ssh -o ConnectTimeout=3 -o BatchMode=yes "$STAND_HOST" true 2>/dev/null; then
    STAND_DIRECT=1
fi

stand_ssh() {
    # $1 = remote command string. Direct LAN when reachable, else tunnel via VPS.
    if [ "$STAND_DIRECT" = 1 ]; then
        ssh -o ConnectTimeout=10 "$STAND_HOST" "$1"
    else
        ssh "$VPS_REMOTE" "ssh -o StrictHostKeyChecking=accept-new -o ConnectTimeout=10 \
            -i $STAND_SSH_KEY_ON_VPS ${STAND_SSH_USER:-vsts}@localhost -p $STAND_TUNNEL_PORT \"$1\""
    fi
}

stand_scp_to() {
    # $1 = local src, $2 = remote dst on stand.
    local src="$1" dst="$2"
    if [ "$STAND_DIRECT" = 1 ]; then
        scp -q "$src" "$STAND_HOST:$dst"
    else
        local tmp="/tmp/deploy.$(basename "$src").$$"
        scp -q "$src" "$VPS_REMOTE:$tmp" || return 1
        ssh "$VPS_REMOTE" "scp -o StrictHostKeyChecking=accept-new \
            -i $STAND_SSH_KEY_ON_VPS -P $STAND_TUNNEL_PORT \
            $tmp ${STAND_SSH_USER:-vsts}@localhost:$dst && rm -f $tmp"
    fi
}

echo "=== VSTS Telemetry — unified build & deploy ==="
echo "VPS:   $VPS_REMOTE"
echo "Stand: $STAND_HOST $( [ "$STAND_DIRECT" = 1 ] && echo "(direct LAN)" || echo "(via VPS tunnel)" )"
echo ""

# === PHASE 1: Zombie & stale-process cleanup =================================
log "1/9" "Cleaning zombies and stale processes on stand…"
stand_ssh '
    set +e
    # Real zombies (defunct) — report, then nudge their parents with SIGCHLD
    zombies=$(ps -eo pid,ppid,state,comm | awk "\$3==\"Z\"")
    if [ -n "$zombies" ]; then
        echo "Found zombies:"
        echo "$zombies"
        for ppid in $(echo "$zombies" | awk "{print \$2}" | sort -u); do
            kill -CHLD "$ppid" 2>/dev/null
        done
    fi
    # Stop service and kill anything under our build/ tree (incl. gst-launch children)
    sudo systemctl stop telemetry.service 2>/dev/null
    sleep 1
    sudo pkill -9 -f "build/(telemetry_poc|emitter_|drm_manager|mqtt_export|passenger_counter)" 2>/dev/null
    sudo pkill -9 -f "gst-launch-1.0.*rtspsrc" 2>/dev/null
    sleep 1
    remaining=$(pgrep -af "build/(telemetry_poc|emitter_|drm_manager|mqtt_export|passenger_counter)")
    if [ -n "$remaining" ]; then
        echo "Survivors after kill -9:"
        echo "$remaining"
    else
        echo "Stand clean."
    fi
' 2>&1 | indent

log "1/9" "Cleaning zombies and stale processes on VPS…"
ssh "$VPS_REMOTE" '
    set +e
    zombies=$(ps -eo pid,ppid,state,comm | awk "\$3==\"Z\"")
    if [ -n "$zombies" ]; then
        echo "Found zombies:"
        echo "$zombies"
        for ppid in $(echo "$zombies" | awk "{print \$2}" | sort -u); do
            kill -CHLD "$ppid" 2>/dev/null
        done
    fi
    # Stop service then kill any rogue telemetry_web_server not under its cgroup
    systemctl stop telemetry-go 2>/dev/null
    sleep 1
    for pid in $(pgrep -f telemetry_web_server); do
        cg=$(head -1 /proc/$pid/cgroup 2>/dev/null)
        case "$cg" in
            *telemetry-go*) ;;
            *) kill -9 "$pid" 2>/dev/null && echo "killed stale telemetry_web_server PID $pid" ;;
        esac
    done
    echo "VPS clean."
' 2>&1 | indent

# === PHASE 2: Build C/C++ stand binaries =====================================
log "2/9" "Building C/C++ binaries (ninja -C build)…"
ninja -C "$BUILD_DIR" "${STAND_BINS[@]}" 2>&1 | tail -5 | indent
for bin in "${STAND_BINS[@]}"; do
    [ -x "$BUILD_DIR/$bin" ] || die "2/9" "missing build/$bin after ninja"
done

# === PHASE 3: Version bump — pubspec is source of truth, version.json mirrors
# Convention: build is the canonical monotonic counter; version is its decimal
# decomposition. build=265 -> "2.6.5", build=300 -> "3.0.0", build=109 -> "1.0.9".
# This keeps APK metadata and mobile Update Check (update_service.dart compares
# packageInfo.buildNumber vs version.json.build) trivially correct, and human-
# readable version always matches the build number visually.
log "3/9" "Bumping build (+1) and deriving version from build…"
NEW_VER=$(python3 <<PY
import json, re, sys
with open("$PUBSPEC") as f: text = f.read()
m = re.search(r"^(version:\s*)(\d+\.\d+\.\d+)\+(\d+)\s*$", text, re.M)
if not m:
    sys.exit("could not parse mobile version line in pubspec.yaml")
build = int(m.group(3)) + 1
# Decompose build into major.minor.patch: each digit becomes one component.
patch = build % 10
minor = (build // 10) % 10
major = build // 100
ver = f"{major}.{minor}.{patch}"

new_line = f"{m.group(1)}{ver}+{build}"
text2 = text[:m.start()] + new_line + text[m.end():]
with open("$PUBSPEC", "w") as f: f.write(text2)

with open("$GO_VERSION_JSON") as f: d = json.load(f)
d["version"] = ver
d["build"] = build
with open("$GO_VERSION_JSON", "w") as f:
    json.dump(d, f, indent=2); f.write("\n")
print(f"{ver}+{build}")
PY
) || die "3/9" "version bump failed"
log "3/9" "$NEW_VER (pubspec + version.json synced; version = decimal of build)"

# === PHASE 4: Build Go web server ===========================================
log "4/9" "Building Go web server…"
( cd "$GO_DIR" && CGO_ENABLED=0 go build -o "$GO_BINARY" . ) || die "4/9" "go build failed"
log "4/9" "$(basename "$GO_BINARY") $(du -h "$GO_BINARY" | cut -f1)"

# === PHASE 5: Build Flutter APK =============================================
log "5/9" "Building Flutter APK (release)…"
( cd "$MOBILE_DIR" && "$FLUTTER" build apk --release 2>&1 | tail -3 ) | indent
APK_SRC="$MOBILE_DIR/build/app/outputs/flutter-apk/app-release.apk"
[ -f "$APK_SRC" ] || die "5/9" "APK not produced at $APK_SRC"
cp "$APK_SRC" "$GO_DIR/app/telemetry.apk"
log "5/9" "telemetry.apk $(du -h "$GO_DIR/app/telemetry.apk" | cut -f1)"

# === PHASE 6: Deploy C/C++ to stand =========================================
log "6/9" "Deploying C/C++ binaries -> stand…"
fail=0
for bin in "${STAND_BINS[@]}"; do
    if stand_scp_to "$BUILD_DIR/$bin" "$STAND_BIN_DIR/$bin"; then
        echo "    + $bin"
    else
        warn "6/9" "scp $bin failed"
        fail=$((fail+1))
    fi
done
[ "$fail" -eq 0 ] || warn "6/9" "$fail binaries did not upload"

# === PHASE 7: Deploy Go + static + APK to VPS ===============================
log "7/9" "Deploying Go server + static + APK -> $VPS_REMOTE…"
ssh "$VPS_REMOTE" 'mkdir -p /var/www/telemetry-go/{static/{css,js,vendor/images},app} \
    /var/www/telemetry/exports/{video_export,incident_reports,incident_video}
if [ ! -L /var/www/telemetry-go/exports ]; then
    rm -rf /var/www/telemetry-go/exports
    ln -s /var/www/telemetry/exports /var/www/telemetry-go/exports
fi'

scp -q "$GO_BINARY" "$VPS_REMOTE:/var/www/telemetry-go/telemetry_web_server" \
    || die "7/9" "go binary scp failed"
ssh "$VPS_REMOTE" 'chmod +x /var/www/telemetry-go/telemetry_web_server'

# static
scp -q "$GO_DIR"/static/index.html "$VPS_REMOTE:/var/www/telemetry-go/static/index.html"
scp -q "$GO_DIR"/static/drm.html   "$VPS_REMOTE:/var/www/telemetry-go/static/drm.html"
scp -q "$GO_DIR"/static/css/dashboard.css "$VPS_REMOTE:/var/www/telemetry-go/static/css/"
scp -q "$GO_DIR"/static/js/dashboard.js   "$VPS_REMOTE:/var/www/telemetry-go/static/js/"
scp -q "$GO_DIR"/static/js/drm.js         "$VPS_REMOTE:/var/www/telemetry-go/static/js/"
scp -q "$GO_DIR"/static/favicon.ico "$VPS_REMOTE:/var/www/telemetry-go/static/" 2>/dev/null
scp -q "$GO_DIR"/static/vendor/*.js  "$GO_DIR"/static/vendor/*.css \
    "$VPS_REMOTE:/var/www/telemetry-go/static/vendor/" 2>/dev/null
scp -q "$GO_DIR"/static/vendor/images/* \
    "$VPS_REMOTE:/var/www/telemetry-go/static/vendor/images/" 2>/dev/null

# app distribution
scp -q "$GO_VERSION_JSON" "$VPS_REMOTE:/var/www/telemetry-go/app/version.json" \
    || die "7/9" "version.json scp failed"
scp -q "$GO_DIR/app/manifest.plist" "$VPS_REMOTE:/var/www/telemetry-go/app/manifest.plist"
echo "    APK upload ($(du -h "$GO_DIR/app/telemetry.apk" | cut -f1))…"
scp -q "$GO_DIR/app/telemetry.apk" "$VPS_REMOTE:/var/www/telemetry-go/app/telemetry.apk" \
    || die "7/9" "APK scp failed"
[ -f "$GO_DIR/app/telemetry.ipa" ] && \
    scp -q "$GO_DIR/app/telemetry.ipa" "$VPS_REMOTE:/var/www/telemetry-go/app/telemetry.ipa"

# Network config (EnvironmentFile for telemetry-go.service)
ssh "$VPS_REMOTE" 'mkdir -p /etc/telemetry'
scp -q "$NETWORK_ENV" "$VPS_REMOTE:/etc/telemetry/network.env" \
    || die "7/9" "network.env scp to VPS failed"

# systemd unit. The nginx site (deploy/nginx/vsts.conf) is installed once by
# hand and is not touched here.
scp -q "$ROOT_DIR/deploy/systemd/telemetry-go.service" \
    "$VPS_REMOTE:/etc/systemd/system/telemetry-go.service"
ssh "$VPS_REMOTE" 'id vsts >/dev/null 2>&1 || useradd --system --home /var/www/telemetry-go vsts
    chown -R vsts:vsts /var/www/telemetry/exports
    [ -f /etc/telemetry/ssh_key ] && chown root:vsts /etc/telemetry/ssh_key && chmod 640 /etc/telemetry/ssh_key; true' 

# === PHASE 7b: Deploy network.env + autossh unit to stand ===================
log "7/9" "Deploying network.env + ssh-tunnel.service -> stand…"
stand_scp_to "$NETWORK_ENV" "/tmp/network.env.deploy" \
    && stand_ssh 'sudo install -D -m 644 /tmp/network.env.deploy /etc/telemetry/network.env && rm /tmp/network.env.deploy' \
    || warn "7/9" "network.env install on stand failed"
stand_scp_to "$ROOT_DIR/scripts/ssh-tunnel.service" "/tmp/ssh-tunnel.service.deploy" \
    && stand_ssh 'sudo install -m 644 /tmp/ssh-tunnel.service.deploy /etc/systemd/system/ssh-tunnel.service && rm /tmp/ssh-tunnel.service.deploy && sudo systemctl daemon-reload && sudo systemctl restart ssh-tunnel' \
    || warn "7/9" "ssh-tunnel.service install on stand failed"

# === PHASE 8: Start services ================================================
log "8/9" "Starting services…"
ssh "$VPS_REMOTE" '
    systemctl daemon-reload
    systemctl enable telemetry-go >/dev/null 2>&1
    systemctl start telemetry-go
    nginx -t 2>&1 | tail -1
    systemctl reload nginx
' 2>&1 | indent

stand_ssh '
    sudo systemctl start telemetry.service
    # Wait up to 20s for the autostart script to fork all subprocesses
    for i in $(seq 1 20); do
        pgrep -f "build/telemetry_poc --foreground" >/dev/null && break
        sleep 1
    done
    systemctl is-active telemetry.service
' 2>&1 | indent

# === PHASE 9: Verify ========================================================
log "9/9" "Verifying…"
echo "  VPS telemetry-go: $(ssh "$VPS_REMOTE" 'systemctl is-active telemetry-go')"
echo "  VPS version.json:"
ssh "$VPS_REMOTE" 'head -4 /var/www/telemetry-go/app/version.json' | indent
echo "  VPS APK:"
ssh "$VPS_REMOTE" 'ls -la /var/www/telemetry-go/app/telemetry.apk' | indent
echo "  Stand top processes:"
stand_ssh 'pgrep -af "build/(telemetry_poc|emitter_|drm_manager|mqtt_export|passenger_counter)" | head -6' 2>&1 | indent

echo ""
log "DONE" "$NEW_VER deployed."
echo "  Dashboard:    https://${VPS_HOST:-<server>}/"
echo "  Stand logs:   ssh ${STAND_HOST:-<recorder>} tail -f ${STAND_WORK_DIR:-/home/vsts/vsts}/logs/daemon.log"
echo "  VPS logs:     ssh $VPS_REMOTE journalctl -u telemetry-go -f"
