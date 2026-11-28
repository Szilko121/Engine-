#!/bin/bash
set -e

echo "========================================"
echo "  MyEngine - Automatic Setup (Linux)"
echo "========================================"
echo

# Install dependencies
echo "[1/4] Installing system dependencies..."
sudo apt-get update -qq
sudo apt-get install -y -qq build-essential cmake git libvulkan-dev libx11-dev libxcursor-dev libxinerama-dev libxrandr-dev libxi-dev libgl1-mesa-dev

echo
echo "[2/4] Configuring..."
mkdir -p build && cd build
cmake ..

echo
echo "[3/4] Building..."
make -j$(nproc)

echo
echo "[4/4] Launching..."
./bin/MyEngine

echo
echo "Done."
