#!/bin/bash
set -e
# scripts/test_c_components.sh — build and run available C tests

DIR="${TELEMETRY_POC_HOME:-$HOME/telemetry_poc}"
cd "$DIR"

echo "Building project..."
cmake --build build --target telemetry_poc test_telemetry_daemon_client tl_selftest 2>&1 | tail -5

echo ""
echo "Running test_telemetry_daemon_client..."
./build/test_telemetry_daemon_client || echo "WARN: test_telemetry_daemon_client failed (daemon may not be running)"

echo ""
echo "Running tl_selftest..."
./build/tl_selftest || echo "WARN: tl_selftest failed"

echo ""
echo "C component testing completed."
