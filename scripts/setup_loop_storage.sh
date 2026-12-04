#!/usr/bin/env bash
# scripts/setup_loop_storage.sh — file-backed stand-in for the RAW storage USB.
#
# The daemon stores everything on an unformatted block device at
# /dev/telemetry-storage (config/system.yaml -> storage.device), normally the
# SanDisk Cruzer Blade stick that 99-telemetry-storage.rules symlinks. With no
# stick plugged in, telemetry_poc aborts during init:
#
#   ERROR: Failed to open storage device: Permission denied
#   ERROR: Failed to initialize integrated raw storage: -200
#   ERROR: Failed to initialize daemon subsystems
#
# and the dashboard loses every storage-backed feature (events, video export,
# disk status) plus the whole daemon, since the other processes depend on it.
#
# This script attaches a sparse image as a loop device and points the symlink
# at it, so a stand with no USB attached still runs end to end. It is a
# DEVELOPMENT stand-in, not a production substitute: a loop file on the rootfs
# has none of the write-endurance or power-loss behaviour the raw layout was
# designed around, and it competes with the OS for the same spindle.
#
# The real USB always wins: if /dev/telemetry-storage already exists and is not
# one of our loop devices, this exits untouched. So plugging the stick back in
# and rebooting needs no cleanup here.
#
# Usage:
#   sudo ./scripts/setup_loop_storage.sh           # attach (idempotent)
#   sudo ./scripts/setup_loop_storage.sh --detach  # release loop + remove symlink
#
# Install as a boot-time unit (so telemetry.service finds the device):
#   sudo cp scripts/telemetry-loop-storage.service /etc/systemd/system/
#   sudo systemctl daemon-reload && sudo systemctl enable --now telemetry-loop-storage

set -euo pipefail

SYMLINK="/dev/telemetry-storage"
IMAGE="${TELEMETRY_STORAGE_IMAGE:-/var/lib/telemetry/raw_storage.img}"
# 28.65 GiB, rounded down to a 512-byte multiple. Matches what the config
# auto-sizer already assumes when it cannot probe the disk ("using 28.65 GiB
# fallback"), which is what a 32 GB Cruzer Blade reports — so the computed
# area layout is identical to the production stick's.
SIZE_BYTES=30763270656

[ "$(id -u)" -eq 0 ] || { echo "must run as root (loop devices and /dev symlink)" >&2; exit 1; }

# Resolve the loop device currently backed by our image, if any.
backing_loop() { losetup -j "$IMAGE" -O NAME --noheadings 2>/dev/null | tr -d ' ' | head -1; }

if [ "${1:-}" = "--detach" ]; then
    loop="$(backing_loop)"
    # Only drop the symlink if it points at our loop device — never unlink a
    # real USB's udev symlink.
    if [ -n "$loop" ] && [ "$(readlink -f "$SYMLINK" 2>/dev/null)" = "$loop" ]; then
        rm -f "$SYMLINK"
    fi
    [ -n "$loop" ] && losetup -d "$loop" && echo "detached $loop ($IMAGE)"
    echo "image kept at $IMAGE — delete it by hand to reclaim the space"
    exit 0
fi

# The real stick, or anything else already providing the device, takes priority.
if [ -e "$SYMLINK" ]; then
    target="$(readlink -f "$SYMLINK")"
    if [ "$target" != "$(backing_loop)" ]; then
        echo "$SYMLINK already provided by $target — leaving it alone"
        exit 0
    fi
fi

mkdir -p "$(dirname "$IMAGE")"
if [ ! -f "$IMAGE" ]; then
    # Sparse: consumes only what the daemon actually writes, so the ring
    # buffers do not claim 28.65 GiB up front.
    truncate -s "$SIZE_BYTES" "$IMAGE"
    chmod 600 "$IMAGE"
    echo "created sparse image $IMAGE ($SIZE_BYTES bytes)"
fi

loop="$(backing_loop)"
if [ -z "$loop" ]; then
    loop="$(losetup --find --show "$IMAGE")"
    echo "attached $loop -> $IMAGE"
fi

# The daemon runs as an ordinary user, so the device node must be group-writable to it.
# The udev rule gives the real USB the same treatment via its disk group.
chgrp disk "$loop" 2>/dev/null || true
chmod 660 "$loop"

ln -sfn "$loop" "$SYMLINK"
echo "$SYMLINK -> $loop"
ls -lL "$SYMLINK"
