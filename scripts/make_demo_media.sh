#!/usr/bin/env bash
# scripts/make_demo_media.sh — synthetic camera clips for the camera emulator.
#
# Generates src/media/cam1.ts ... camN.ts from the FFmpeg testsrc2 pattern,
# with the camera number, codec and a clock burned into every frame (the clock
# restarts with every SEGMENT, so loop seams are visible). Codec,
# resolution, frame rate and bitrate of each camera are read from
# config/system.yaml (cameras.streams), so the clips always match what the
# daemon expects.
#
# Each clip is encoded once as a short segment and then looped to DURATION
# with stream copy, which is fast even for 20 one-hour clips.
#
# Usage:
#   ./scripts/make_demo_media.sh                    # 4 cameras, 1 hour each
#   CAMERAS=20 ./scripts/make_demo_media.sh         # all 20 cameras
#   CAMERAS=2 DURATION=600 ./scripts/make_demo_media.sh
#
# Variables:
#   CAMERAS    number of cameras, 1..number of streams in system.yaml (default 4)
#   DURATION   clip length in seconds (default 3600; see docs/deployment.md 4.3)
#   SEGMENT    length of the encoded segment in seconds (default 60)
#   BITRATE    override the bitrate of every camera, e.g. 700k
#   MEDIA_DIR  output directory (default: src/media)
#   TL_CONFIG  configuration file (default: config/system.yaml)
#   PARALLEL   simultaneous encodes (default: number of CPUs / 2)

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CONFIG="${TL_CONFIG:-$ROOT/config/system.yaml}"
MEDIA_DIR="${MEDIA_DIR:-$ROOT/src/media}"
CAMERAS="${CAMERAS:-4}"
DURATION="${DURATION:-3600}"
SEGMENT="${SEGMENT:-60}"
BITRATE="${BITRATE:-}"
PARALLEL="${PARALLEL:-$(( $(nproc) / 2 > 0 ? $(nproc) / 2 : 1 ))}"

command -v ffmpeg >/dev/null || { echo "ffmpeg not found: sudo apt install ffmpeg" >&2; exit 1; }
[ -f "$CONFIG" ] || { echo "config not found: $CONFIG" >&2; exit 1; }

# One line per camera from cameras.streams: "id codec fps bitrate width height"
mapfile -t STREAMS < <(
    awk '/^cameras:/{c=1} c&&/^[a-z]/&&!/^cameras:/{c=0}
         c&&!/^[ \t]*#/&&/- *\{ *id:/{
            line=$0; out="";
            n=split("id codec fps bitrate width height", keys, " ");
            for (i=1;i<=n;i++) {
                if (match(line, keys[i] ": *\"?[^,\" }]+")) {
                    v=substr(line, RSTART, RLENGTH); sub(/^[a-z]+: *"?/, "", v); out=out v " ";
                } else { out=out "- "; }
            }
            print out
         }' "$CONFIG")

[ "${#STREAMS[@]}" -gt 0 ] || { echo "no cameras.streams found in $CONFIG" >&2; exit 1; }
if [ "$CAMERAS" -lt 1 ] || [ "$CAMERAS" -gt "${#STREAMS[@]}" ]; then
    echo "CAMERAS must be 1..${#STREAMS[@]} (streams in $CONFIG)" >&2; exit 1
fi
if [ "$SEGMENT" -gt "$DURATION" ]; then SEGMENT="$DURATION"; fi

mkdir -p "$MEDIA_DIR"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

make_cam() {
    local id="$1" codec="$2" fps="$3" rate="$4" w="$5" h="$6"
    [ -n "$BITRATE" ] && rate="$BITRATE"
    local seg="$TMP/cam${id}_seg.ts" out="$MEDIA_DIR/cam${id}.ts"
    local gop="$fps"                       # one IDR per second, no B-frames
    local enc
    if [ "$codec" = "h265" ]; then
        enc=(-c:v libx265 -preset fast -b:v "$rate"
             -x265-params "keyint=${gop}:min-keyint=${gop}:bframes=0:scenecut=0:repeat-headers=1:log-level=error")
    else
        enc=(-c:v libx264 -preset fast -b:v "$rate" -g "$gop" -keyint_min "$gop" -bf 0 -sc_threshold 0)
    fi
    local label="CAM ${id}  ${codec^^}  ${w}x${h}@${fps}"
    ffmpeg -nostdin -hide_banner -loglevel error -y \
        -f lavfi -i "testsrc2=size=${w}x${h}:rate=${fps}" -t "$SEGMENT" \
        -vf "drawtext=text='${label}':x=24:y=$((h / 12)):fontsize=$((h / 18)):fontcolor=white:box=1:boxcolor=black@0.6:boxborderw=8,drawtext=text='%{pts\:hms}':x=24:y=h-th-24:fontsize=$((h / 14)):fontcolor=yellow:box=1:boxcolor=black@0.6:boxborderw=8" \
        -pix_fmt yuv420p "${enc[@]}" -an -f mpegts "$seg"
    local loops=$(( (DURATION + SEGMENT - 1) / SEGMENT - 1 ))
    ffmpeg -nostdin -hide_banner -loglevel error -y \
        -stream_loop "$loops" -i "$seg" -t "$DURATION" -c copy -f mpegts "$out"
    rm -f "$seg"
    printf '  cam%-2s %-4s %sx%s@%s %-6s %s\n' "$id" "$codec" "$w" "$h" "$fps" "$rate" "$(du -h "$out" | cut -f1)"
}

echo "Generating $CAMERAS clips of ${DURATION}s in $MEDIA_DIR (parallel: $PARALLEL)"
running=0
for ((i = 0; i < CAMERAS; i++)); do
    read -r id codec fps rate w h <<<"${STREAMS[$i]}"
    make_cam "$id" "$codec" "$fps" "$rate" "$w" "$h" &
    running=$((running + 1))
    if [ "$running" -ge "$PARALLEL" ]; then wait -n; running=$((running - 1)); fi
done
wait
echo "Done."
