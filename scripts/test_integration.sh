#!/usr/bin/env bash
# scripts/test_integration.sh — end-to-end check on one machine, no hardware.
#
# Starts the demo with 2 emulated cameras and a 1 GB storage image, lets it
# record for RECORD_SECONDS, then checks:
#   1. the dashboard API answers and reports the system as running;
#   2. the storage image has a valid superblock (disk-status API);
#   3. telemetry arrives on the MQTT broker;
#   4. the resource manager answers on its socket and lists processes;
#   5. a 20-second export of camera 1 produces a playable MKV;
#   6. after kill -9 of the daemon and a restart, data recorded after the last
#      index checkpoint can still be exported;
#   7. after a clean stop and a restart, the index loads from its checkpoint;
# and stops everything. Needs what scripts/demo.sh needs (sudo for vcan0 and
# setcap). Takes about 4 minutes after the build.
#
#   ./scripts/test_integration.sh
#   DEMO_SKIP_BUILD=1 RECORD_SECONDS=150 ./scripts/test_integration.sh

set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

export DEMO_DIR="${DEMO_DIR:-$ROOT/demo-data-test}"
export DEMO_CAMERAS=2 DEMO_STORAGE_GB=1 DEMO_CLIP_SECONDS=600
export DEMO_PORT="${DEMO_PORT:-5099}"
RECORD_SECONDS="${RECORD_SECONDS:-130}"
API="http://127.0.0.1:$DEMO_PORT"

fails=0
pass() { printf '  PASS  %s\n' "$*"; }
fail() { printf '  FAIL  %s\n' "$*"; fails=$((fails + 1)); }
cleanup() { ./scripts/demo_stop.sh --clean >/dev/null 2>&1 || true; }
trap cleanup EXIT

./scripts/demo.sh || { echo "demo did not start"; exit 1; }

echo
echo "Recording for ${RECORD_SECONDS}s..."
sleep "$RECORD_SECONDS"
echo "Checks:"

# 1. Dashboard API and process state
status="$(curl -fs "$API/api/system/status" || true)"
if echo "$status" | grep -q '"state":"running"'; then pass "dashboard reports the system as running"
else fail "dashboard status: ${status:-no answer}"; fi

# 2. Storage superblock
disk="$(curl -fs "$API/api/system/disk-status" || true)"
if echo "$disk" | grep -q '"status":"valid"'; then pass "storage image has a valid superblock"
else fail "disk status: ${disk:-no answer}"; fi

# 3. MQTT telemetry
n="$(timeout 15 mosquitto_sub -h 127.0.0.1 -p 1884 -t '#' -C 20 -W 12 2>/dev/null | wc -l)"
if [ "$n" -ge 20 ]; then pass "MQTT: 20 messages received"
else fail "MQTT: only $n messages in 12 s"; fi

# 4. Resource manager
if ./build/drm_ctl ps >"$DEMO_DIR/drm_ps.txt" 2>&1 && [ -s "$DEMO_DIR/drm_ps.txt" ]; then
    pass "resource manager answers ($(grep -c . "$DEMO_DIR/drm_ps.txt") lines from drm_ctl ps)"
else fail "drm_ctl ps: $(head -3 "$DEMO_DIR/drm_ps.txt" 2>/dev/null)"; fi

# 5. Export 20 s of camera 1, ending 80 s ago (the newest data is not indexed yet)
end_ms=$(( $(date +%s%3N) - 80000 )); start_ms=$(( end_ms - 20000 ))
out="$DEMO_DIR/test_export.mkv"
if TL_CONFIG="$DEMO_DIR/system.yaml" ./build/video_export tl-mjpeg --cam 0 \
        --start-ms "$start_ms" --end-ms "$end_ms" --out "$out" --codec h265 \
        --output-fps 15 --chunk-ms 5000 >"$DEMO_DIR/test_export.log" 2>&1; then
    dur="$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$out" 2>/dev/null || echo 0)"
    if [ "$(echo "${dur:-0} >= 15" | bc)" = "1" ]; then pass "export: ${dur%.*} s MKV, $(du -h "$out" | cut -f1)"
    else fail "export duration ${dur:-unknown} s (expected about 20)"; fi
else fail "export failed: $(tail -3 "$DEMO_DIR/test_export.log")"; fi

# 6. Power loss: the export above saved an index checkpoint. Record 40 s
#    more, kill the daemon without a clean shutdown, restart it and export a
#    window recorded after that checkpoint. The index must be rebuilt from
#    disk; the stale checkpoint does not contain these chunks.
sleep 40
end_ms=$(( $(date +%s%3N) - 8000 )); start_ms=$(( end_ms - 20000 ))
sleep 3
pkill -9 -x telemetry_poc; sleep 1
rm -f /tmp/telemetry_daemon.sock /tmp/telemetry_poc.lock
TL_CONFIG="$DEMO_DIR/system.yaml" setsid ./build/telemetry_poc --foreground \
    >"$DEMO_DIR/daemon_restart.log" 2>&1 < /dev/null &
for _ in $(seq 1 60); do [ -S /tmp/telemetry_daemon.sock ] && break; sleep 1; done
sleep 3
out2="$DEMO_DIR/test_export_after_kill.mkv"
# Without the index rebuild every frame of the window is "NO SIGNAL". Allow up
# to 20 % for a camera reconnect (2 s) that may fall inside the window.
if TL_CONFIG="$DEMO_DIR/system.yaml" ./build/video_export tl-mjpeg --cam 0 \
        --start-ms "$start_ms" --end-ms "$end_ms" --out "$out2" --codec h265 \
        --output-fps 15 --chunk-ms 5000 >"$DEMO_DIR/test_export2.log" 2>&1; then
    total=$(grep -o '"total_frames": [0-9]*' "$out2.metrics.json" 2>/dev/null | grep -o '[0-9]*$')
    nosig=$(grep -o '"total_no_signal_frames": [0-9]*' "$out2.metrics.json" 2>/dev/null | grep -o '[0-9]*$')
    if [ -n "$total" ] && [ "$total" -gt 0 ] && [ $(( ${nosig:-0} * 5 )) -le "$total" ]; then
        pass "after kill -9 and restart, data recorded after the last index checkpoint exports ($((total - ${nosig:-0}))/$total frames with video)"
    else fail "export after kill -9: ${nosig:-?} of ${total:-?} frames have no video"; fi
else fail "export after kill -9: $(tail -2 "$DEMO_DIR/test_export2.log")"; fi

# 7. Clean stop: SIGTERM saves the index checkpoint, so the next start loads
#    it instead of rescanning the video area.
sleep 10
pkill -TERM -x telemetry_poc
for _ in $(seq 1 90); do pgrep -x telemetry_poc >/dev/null || break; sleep 1; done
rm -f /tmp/telemetry_daemon.sock /tmp/telemetry_poc.lock
TL_CONFIG="$DEMO_DIR/system.yaml" setsid ./build/telemetry_poc --foreground \
    >"$DEMO_DIR/daemon_restart2.log" 2>&1 < /dev/null &
for _ in $(seq 1 60); do [ -S /tmp/telemetry_daemon.sock ] && break; sleep 1; done
if grep -q 'Indexes restored from checkpoint' "$DEMO_DIR/daemon_restart2.log"; then
    pass "after a clean stop the index loads from the checkpoint"
else fail "after a clean stop: $(grep -m1 -E 'INDEX-CKPT|Checkpoint invalid' "$DEMO_DIR/daemon_restart2.log")"; fi

echo
if [ "$fails" -eq 0 ]; then echo "All checks passed."; else echo "$fails check(s) failed; logs in $DEMO_DIR and logs/"; fi
if [ "$fails" -ne 0 ]; then
    # stop, but keep DEMO_DIR with the logs of the failed run
    trap - EXIT
    ./scripts/demo_stop.sh >/dev/null 2>&1
fi
exit "$fails"
