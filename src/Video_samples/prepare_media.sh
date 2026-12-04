#!/usr/bin/env bash
#
# prepare_media.sh — Generate 1-hour camera streams from your own MP4 clips
#
# Takes cam1.mp4..cam20.mp4 from SOURCE_DIR, encodes one pass of each with the
# codec/bitrate/fps/resolution from config/system.yaml, repeats it to 1 hour,
# and writes cam1.ts..cam20.ts into src/media/.
#
# No clips ship with the repository. For synthetic test clips use
# scripts/make_demo_media.sh instead. Use only footage you have the right to
# use; recordings of people, number plates or recognisable places are
# personal data in many jurisdictions.
#
# Usage:
#   cd src/Video_samples
#   SOURCE_DIR=/path/to/clips ./prepare_media.sh   # all 20 cameras
#   ./prepare_media.sh 1 3 5        # only cam1, cam3, cam5
#   DURATION=300 ./prepare_media.sh  # 5-minute clips (quick test)
#   PARALLEL=2 ./prepare_media.sh   # limit to 2 simultaneous encodes
#   BITRATE=700k ./prepare_media.sh  # lighter streams for slow storage (see below)
#

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
MEDIA_DIR="$(cd "$SCRIPT_DIR/.." && pwd)/media"
# Where cam{N}.mp4 sources live. Defaults to this directory.
SOURCE_DIR="${SOURCE_DIR:-$SCRIPT_DIR}"

# Defaults
DURATION="${DURATION:-3600}"
PARALLEL="${PARALLEL:-4}"
# Optional override of the per-camera bitrate from the table below, for stands
# whose storage cannot absorb 20 x 1.5 Mbit/s. Measured on the bench: an 8 GB
# SD card in a USB reader sustains ~3 MB/s under the daemon's write pattern
# (per-frame pwritev + fdatasync every second), while 20 cameras at 1.5M need
# over 4 MB/s - the daemon's write queue then grows without bound and whole
# cameras show up as gaps in exports. BITRATE=700k keeps all 20 cameras within
# that card's budget. Storage sizing in system.yaml stays at the nominal 1.5M.
BITRATE="${BITRATE:-}"

# ── Camera config from system.yaml ────────────────────────────────
# MUST mirror cameras.streams[] in config/system.yaml (odd ids h265, even h264):
# emitter_video_gui picks h264parse/h265parse from system.yaml, not from the
# file, so a .ts encoded with the other codec serves a stream nobody can parse
# and the daemon shows the camera as unavailable.
# id  codec   fps  bitrate  width  height
CAM_CFG=(
    "1  h265 15 1.5M 1280 720"
    "2  h264 15 1.5M 1280 720"
    "3  h265 15 1.5M 1280 720"
    "4  h264 15 1.5M 1280 720"
    "5  h265 15 1.5M 1280 720"
    "6  h264 15 1.5M 1280 720"
    "7  h265 15 1.5M 1280 720"
    "8  h264 15 1.5M 1280 720"
    "9  h265 15 1.5M 1280 720"
    "10 h264 15 1.5M 1280 720"
    "11 h265 15 1.5M 1280 720"
    "12 h264 15 1.5M 1280 720"
    "13 h265 15 1.5M 1280 720"
    "14 h264 15 1.5M 1280 720"
    "15 h265 15 1.5M 1280 720"
    "16 h264 15 1.5M 1280 720"
    "17 h265 15 1.5M 1280 720"
    "18 h264 15 1.5M 1280 720"
    "19 h265 15 1.5M 1280 720"
    "20 h264 15 1.5M 1280 720"
)

# ── Helpers ────────────────────────────────────────────────────────

ts()       { date '+%H:%M:%S'; }
log_info() { echo "[INFO]  $(ts) $*"; }
log_error(){ echo "[ERROR] $(ts) $*" >&2; }

get_encoder() {
    case "$1" in
        h264) echo "libx264" ;;
        h265) echo "libx265" ;;
        *)    log_error "Unknown codec: $1"; exit 1 ;;
    esac
}

get_duration() {
    ffprobe -v error -show_entries format=duration \
        -of default=noprint_wrappers=1:nokey=1 "$1" 2>/dev/null || echo "0"
}

# ── Generate one camera TS ────────────────────────────────────────

generate_camera() {
    local cam_id="$1" codec="$2" fps="$3" bitrate="$4" width="$5" height="$6"

    local source="$SOURCE_DIR/cam${cam_id}.mp4"
    local output="$MEDIA_DIR/cam${cam_id}.ts"
    local encoder
    encoder="$(get_encoder "$codec")"

    # Check source exists
    if [[ ! -f "$source" ]]; then
        log_error "cam${cam_id}: source not found: $source"
        return 1
    fi

    # Skip if output already exists and is large enough
    if [[ -f "$output" ]]; then
        local out_bytes
        out_bytes=$(stat -c%s "$output" 2>/dev/null || echo 0)
        if (( out_bytes > 10000000 )); then
            log_info "cam${cam_id}: $output already exists ($(du -h "$output" | cut -f1)), skipping. Delete to regenerate."
            return 0
        fi
    fi

    # Get source duration
    local src_dur
    src_dur="$(get_duration "$source")"
    if [[ "$src_dur" == "0" || -z "$src_dur" ]]; then
        log_error "cam${cam_id}: cannot determine duration of $source"
        return 1
    fi

    log_info "cam${cam_id}: $(du -h "$source" | cut -f1) (${src_dur}s) → ${DURATION}s ${codec} ${bitrate} ${fps}fps ${width}x${height}"

    # Two steps, because the sources are short (5-90 s) and often 4K:
    #   1. encode ONE pass of the source to the target codec/size;
    #   2. repeat that segment up to DURATION with stream copy (no re-encode).
    # Re-encoding the whole looped DURATION instead costs DURATION/src_dur
    # times more CPU for identical output - 20 cameras x 300 s was on course
    # for several hours on the stand laptop before this was split.
    local t0
    t0=$(date +%s)

    local segment
    segment=$(mktemp /tmp/seg_cam${cam_id}_XXXXXX.ts)

    ffmpeg -y -hide_banner -loglevel warning \
        -i "$source" \
        -vf "scale=${width}:${height}" \
        -c:v "$encoder" \
        -b:v "$bitrate" \
        -r "$fps" \
        -g $((fps * 2)) \
        -preset medium \
        -an \
        -f mpegts \
        "$segment"

    local seg_dur loops
    seg_dur="$(get_duration "$segment")"
    loops=$(python3 -c "import math; print(math.ceil($DURATION / $seg_dur))" 2>/dev/null)
    if [[ -z "$loops" || "$loops" -lt 1 ]]; then
        loops=60
    fi

    # Every repeat starts on the segment's first keyframe, so the join is a
    # clean cut and the copy needs no bitstream fix-up.
    local concat_list
    concat_list=$(mktemp /tmp/concat_cam${cam_id}_XXXXXX.txt)
    for ((i = 0; i < loops; i++)); do
        echo "file '$segment'" >> "$concat_list"
    done

    ffmpeg -y -hide_banner -loglevel warning \
        -f concat -safe 0 -i "$concat_list" \
        -t "$DURATION" \
        -c copy \
        -f mpegts \
        "$output"

    rm -f "$concat_list" "$segment"

    local t1 elapsed out_size
    t1=$(date +%s)
    elapsed=$((t1 - t0))
    out_size=$(du -h "$output" | cut -f1)

    log_info "cam${cam_id}: done in ${elapsed}s → $output ($out_size)"
}

# ── Main ──────────────────────────────────────────────────────────

main() {
    # Check ffmpeg
    if ! command -v ffmpeg &>/dev/null; then
        log_error "ffmpeg not found. Install: sudo apt install ffmpeg"
        exit 1
    fi

    echo "============================================"
    echo "  Telemetry PoC — Camera Stream Preparation"
    echo "============================================"
    echo "  Source:     $SOURCE_DIR/cam{N}.mp4"
    echo "  Output:     $MEDIA_DIR/cam{N}.ts"
    echo "  Duration:   ${DURATION}s ($(python3 -c "print(f'{$DURATION/3600:.1f}h')" 2>/dev/null || echo "${DURATION}s"))"
    echo "  Parallel:   ${PARALLEL} jobs"
    echo ""

    # Determine which cameras to generate
    local cam_list=()
    if [[ $# -gt 0 ]]; then
        cam_list=("$@")
    else
        cam_list=($(seq 1 20))
    fi

    # Create output directory
    mkdir -p "$MEDIA_DIR"

    # Count available sources
    local available=0
    for id in "${cam_list[@]}"; do
        [[ -f "$SOURCE_DIR/cam${id}.mp4" ]] && ((available++)) || true
    done
    log_info "Found $available/${#cam_list[@]} source MP4 files"
    echo ""

    # Run encoding jobs in parallel
    local running=0
    local pids=()
    local failed=0

    for cam_id in "${cam_list[@]}"; do
        if (( cam_id < 1 || cam_id > 20 )); then
            log_error "Invalid camera ID: $cam_id (must be 1..20)"
            continue
        fi

        # Find config for this camera
        local cfg="${CAM_CFG[$((cam_id - 1))]}"
        local c_id c_codec c_fps c_bitrate c_width c_height
        read -r c_id c_codec c_fps c_bitrate c_width c_height <<< "$cfg"
        [[ -n "$BITRATE" ]] && c_bitrate="$BITRATE"

        generate_camera "$c_id" "$c_codec" "$c_fps" "$c_bitrate" "$c_width" "$c_height" &
        pids+=($!)
        ((running++)) || true

        # Throttle parallel jobs
        if (( running >= PARALLEL )); then
            wait -n "${pids[@]}" 2>/dev/null || ((failed++)) || true
            local new_pids=()
            for pid in "${pids[@]}"; do
                if kill -0 "$pid" 2>/dev/null; then
                    new_pids+=("$pid")
                fi
            done
            pids=("${new_pids[@]}")
            running=${#pids[@]}
        fi
    done

    # Wait for remaining
    for pid in "${pids[@]}"; do
        wait "$pid" || ((failed++)) || true
    done

    echo ""
    echo "============================================"
    if (( failed > 0 )); then
        log_error "$failed camera(s) failed"
    fi

    log_info "Results in $MEDIA_DIR/:"
    echo ""
    ls -lh "$MEDIA_DIR"/cam*.ts 2>/dev/null | awk '{printf "  %-12s %s\n", $5, $9}'
    echo ""

    local total
    total=$(du -sh "$MEDIA_DIR" 2>/dev/null | cut -f1)
    log_info "Total: $total"
}

main "$@"
