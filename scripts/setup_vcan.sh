#!/bin/bash
# Setup virtual CAN interface (vcan0) for telemetry emitter
# Run this script with sudo after each reboot: sudo ./setup_vcan.sh

set -e

IFACE="vcan0"

echo "Setting up virtual CAN interface: $IFACE"

# Load vcan kernel module
if ! lsmod | grep -q "^vcan"; then
    echo "Loading vcan module..."
    modprobe vcan
fi

# Create vcan0 if not exists
if ! ip link show "$IFACE" >/dev/null 2>&1; then
    echo "Creating $IFACE..."
    ip link add dev "$IFACE" type vcan
fi

# Bring it up
echo "Bringing $IFACE up..."
ip link set "$IFACE" up

# Verify
if ip link show "$IFACE" | grep -q "UP"; then
    echo "✓ $IFACE is ready"
    ip link show "$IFACE"
else
    echo "✗ Failed to bring $IFACE up"
    exit 1
fi
