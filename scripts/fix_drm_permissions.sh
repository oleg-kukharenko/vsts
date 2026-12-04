#!/bin/bash
set -e
# Fix DRM permissions: GPU access + cgroup delegation
# Run with: sudo bash scripts/fix_drm_permissions.sh

echo "=== DRM Permissions Fix ==="

# User that runs the recorder: the one who called sudo, or $VSTS_USER
U="${VSTS_USER:-${SUDO_USER:-}}"
[ -n "$U" ] || { echo "run with sudo from the recorder user, or set VSTS_USER" >&2; exit 1; }

# 1. Add user to GPU groups (render + video)
echo "Adding $U to render,video groups..."
usermod -aG render,video "$U"

# 2. Add cgroup delegation to systemd service
echo "Updating telemetry.service with cgroup delegation..."
SERVICE_FILE="/etc/systemd/system/telemetry.service"

if ! grep -q 'Delegate=' "$SERVICE_FILE"; then
    # Add Delegate= line after Group= line
    sed -i "/^Group=${U}\$/a Delegate=cpu memory pids" "$SERVICE_FILE"
    echo "  Added Delegate=cpu memory pids"
else
    echo "  Delegate= already present"
fi

# 3. Reload systemd
echo "Reloading systemd daemon..."
systemctl daemon-reload

echo ""
echo "=== Done ==="
echo ""
echo "Next steps:"
echo "  1. Reboot (or re-login + systemctl restart telemetry)"
echo "     Reboot is needed for group changes to take effect"
echo "  2. After reboot, verify:"
echo "     - groups $U | grep -o 'render\\|video'"
echo "     - cat <repo>/logs/drm_manager.log | grep -v ERROR | head -20"
echo "     - No more 'libEGL warning' in emitter_depth.log"
