#!/usr/bin/env bash
set -euo pipefail
VER="${1:-v29.0.1.1}"
BASE="https://github.com/gfx-rs/wgpu-native/releases/download/${VER}"
cd "$(dirname "$0")/.."
mkdir -p vendor
tmp="${TMPDIR:-/tmp}"
for name in wgpu-macos-aarch64-release wgpu-linux-x86_64-release wgpu-windows-x86_64-msvc-release; do
  dir="vendor/${name%-release}"
  if [ -d "$dir" ]; then echo "exists: $dir"; continue; fi
  echo "downloading $name..."
  zip="$tmp/$name.zip"
  curl -L -o "$zip" "$BASE/$name.zip"
  mkdir -p "$dir"
  if command -v unzip >/dev/null 2>&1; then
    unzip -q "$zip" -d "$dir"
  elif command -v python3 >/dev/null 2>&1; then
    python3 -c "import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$zip" "$dir"
  else
    python -c "import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$zip" "$dir"
  fi
done
echo "ok"
