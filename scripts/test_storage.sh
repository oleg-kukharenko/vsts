#!/bin/bash
set -e
# scripts/test_storage.sh

echo "=== Testing data storage system ==="

cd "${TELEMETRY_POC_HOME:-$HOME/telemetry_poc}"

# Build project
echo "Building project..."
mkdir -p build
cd build
cmake ..
make

if [ $? -ne 0 ]; then
    echo "Project build failed!"
    exit 1
fi

# Create data directory
echo "Preparing directories..."
mkdir -p ../data/raw_storage

# Test 1: Storage initialization
echo ""
echo "Test 1: Storage initialization"
./telemetry_poc --init-storage

if [ $? -eq 0 ]; then
    echo "OK: Initialization succeeded"
else
    echo "FAIL: Initialization error"
    exit 1
fi

# Test 2: Verify storage file creation
echo ""
echo "Test 2: Verify storage file"
if [ -f "../data/raw_storage/storage.bin" ]; then
    FILE_SIZE=$(stat -c%s "../data/raw_storage/storage.bin")
    EXPECTED_SIZE=$((40 * 1024 * 1024 * 1024))

    if [ $FILE_SIZE -eq $EXPECTED_SIZE ]; then
        echo "OK: File created with correct size: $FILE_SIZE bytes"
    else
        echo "FAIL: Wrong file size: $FILE_SIZE bytes (expected: $EXPECTED_SIZE)"
        exit 1
    fi
else
    echo "FAIL: Storage file not created"
    exit 1
fi

# Test 3: Test write
echo ""
echo "Test 3: Test data write"
./telemetry_poc --test-write

if [ $? -eq 0 ]; then
    echo "OK: Test write succeeded"
else
    echo "FAIL: Test write error"
    exit 1
fi

# Test 4: Verify system journal
echo ""
echo "Test 4: Verify system journal"
./telemetry_poc --init-storage  # Restart to read journal

if [ $? -eq 0 ]; then
    echo "OK: System journal works correctly"
else
    echo "FAIL: System journal error"
    exit 1
fi

# Test 5: Format storage
echo ""
echo "Test 5: Format storage"
./telemetry_poc --format-storage

if [ $? -eq 0 ]; then
    echo "OK: Formatting succeeded"
else
    echo "FAIL: Formatting error"
    exit 1
fi

echo ""
echo "=== All tests passed! ==="
echo "Data storage system is ready"
