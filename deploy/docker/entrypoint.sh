#!/usr/bin/env bash
# deploy/docker/entrypoint.sh — prepare the container, run the demo, stay up.
#
# cgroups v2 does not allow enabling controllers in a cgroup that has
# processes of its own ("no internal processes" rule). In a container the
# root cgroup holds every process, so drm_manager could not enable the cpu
# and memory controllers for telemetry.slice. Move all processes into a leaf
# cgroup first; this needs a writable /sys/fs/cgroup (docker run --privileged).
set -euo pipefail

CG=/sys/fs/cgroup
if [ -w "$CG/cgroup.subtree_control" ] || sudo -n test -w "$CG/cgroup.subtree_control"; then
    sudo sh -c "
        mkdir -p $CG/init
        for p in \$(cat $CG/cgroup.procs); do echo \$p > $CG/init/cgroup.procs 2>/dev/null || true; done
        echo '+cpu +memory' > $CG/cgroup.subtree_control
    " && echo "cgroups: processes moved to $CG/init, cpu and memory controllers enabled"
else
    echo "warning: $CG is read-only; run with --privileged or the resource manager cannot limit processes" >&2
fi

# Control requests from the host arrive from the Docker gateway address,
# not from loopback; treat that address as the owner.
if [ -z "${OWNER_IP:-}" ]; then
    OWNER_IP="$(ip route | awk '/^default/{print $3; exit}')"
    export OWNER_IP
fi

# Anything other than the demo (a test, a shell) runs and exits with its status.
if [ "${1:-}" != "./scripts/demo.sh" ]; then
    exec "$@"
fi

stop() { ./scripts/demo_stop.sh; exit 0; }
trap stop TERM INT

if ! "$@"; then
    echo "demo failed; logs are in $DEMO_DIR. The container stays up for inspection." >&2
fi
echo "Container running; docker stop stops the demo."
sleep infinity &
wait $!
