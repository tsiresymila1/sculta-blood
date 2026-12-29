#!/usr/bin/env bash
set -euo pipefail
VER="${1:-v29.0.1.1}"
BASE="https://github.com/gfx-rs/wgpu-native/releases/download/${VER}"
cd "$(dirname "$0")/.."
mkdir -p vendor
for name in wgpu-macos-aarch64-release wgpu-linux-x86_64-release wgpu-windows-x86_64-msvc-release; do
  dir="vendor/${name%-release}"
  if [ -d "$dir" ]; then echo "exists: $dir"; continue; fi
  echo "downloading $name..."
  curl -L -o "/tmp/$name.zip" "$BASE/$name.zip"
  mkdir -p "$dir"
  unzip -q "/tmp/$name.zip" -d "$dir"
done
echo "ok"
