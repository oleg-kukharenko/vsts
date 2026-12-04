#!/bin/bash

# Install system dependencies for OpenCV (optional)

echo "Installing system dependencies for OpenCV..."

if [ "$EUID" -ne 0 ]; then
    echo "This script requires root privileges"
    echo "Run: sudo ./scripts/install_system_deps.sh"
    exit 1
fi

apt update
apt install -y \
    python3-dev \
    build-essential \
    pkg-config \
    libatlas-base-dev \
    libjpeg-dev \
    libpng-dev \
    libtiff-dev

echo "System dependencies installed"
echo "You can now install the full OpenCV version:"
echo "   pip install opencv-python"
