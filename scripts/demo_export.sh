#!/usr/bin/env bash
# scripts/demo_export.sh — export one minute of a camera from the running demo
# to MKV with the telemetry overlay burned in.
#
#   ./scripts/demo_export.sh            camera 1, the minute that ended 90 s ago
#   CAM=3 MINUTES=2 ./scripts/demo_export.sh
#
# The newest 30-60 s are not indexed yet, so the window ends 90 s ago.
# With a VAAPI encoder (/dev/dri/renderD128) the fast path is used; otherwise
# the CPU path (libx265/libx264 from your FFmpeg build; see docs/faq.md about
# GPL-licensed encoders).

set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
DEMO_DIR="${DEMO_DIR:-$ROOT/demo-data}"
CAM="${CAM:-1}"
MINUTES="${MINUTES:-1}"
export TL_CONFIG="${TL_CONFIG:-$DEMO_DIR/system.yaml}"
[ -f "$TL_CONFIG" ] || { echo "no $TL_CONFIG — start the demo first (./scripts/demo.sh)" >&2; exit 1; }
[ -S /tmp/telemetry_daemon.sock ] || { echo "the daemon is not running — start the demo first" >&2; exit 1; }

# The window must lie inside what has been recorded.
pid="$(pgrep -xo telemetry_poc || true)"
up=$(( $(ps -o etimes= -p "$pid" 2>/dev/null || echo 0) ))
need=$(( 90 + MINUTES * 60 + 5 ))
if [ "$up" -lt "$need" ]; then
    echo "the daemon has recorded for ${up}s; wait $(( need - up ))s more for a ${MINUTES}-minute export" >&2
    exit 1
fi

end_ms=$(( $(date +%s%3N) - 90000 ))
start_ms=$(( end_ms - MINUTES * 60000 ))
out_dir="$DEMO_DIR/exports/video_export"
mkdir -p "$out_dir"
out="$out_dir/cam${CAM}_$(date -u -d @$((end_ms / 1000)) +%Y%m%d_%H%M%S).mkv"

fast=0
if [ -e /dev/dri/renderD128 ] && ffmpeg -hide_banner -loglevel error -vaapi_device /dev/dri/renderD128 \
        -f lavfi -i nullsrc=s=64x64 -frames:v 1 -vf 'format=nv12,hwupload' -c:v hevc_vaapi -f null - 2>/dev/null; then
    fast=1
fi
echo "Exporting camera $CAM, ${MINUTES} min, $( [ $fast = 1 ] && echo 'VAAPI fast path' || echo 'CPU path')"
t0=$(date +%s.%N)
if [ "$fast" = "1" ]; then
    TL_H265_FAST=1 ./build/video_export tl-mjpeg --cam $((CAM - 1)) --start-ms "$start_ms" --end-ms "$end_ms" \
        --out "$out" --codec h265 --output-fps 15 --chunk-ms 5000 >"$DEMO_DIR/export.log" 2>&1
else
    ./build/video_export tl-mjpeg --cam $((CAM - 1)) --start-ms "$start_ms" --end-ms "$end_ms" \
        --out "$out" --codec h265 --output-fps 15 --chunk-ms 5000 >"$DEMO_DIR/export.log" 2>&1
fi || { tail -20 "$DEMO_DIR/export.log"; echo "export failed, see $DEMO_DIR/export.log" >&2; exit 1; }
t1=$(date +%s.%N)
echo "Done in $(printf '%.1f' "$(echo "$t1 - $t0" | bc)") s: $out ($(du -h "$out" | cut -f1))"
echo "Play: ffplay \"$out\""
