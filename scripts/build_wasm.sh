#!/usr/bin/env bash
set -euo pipefail
export PATH="$HOME/.local/blood:$PATH"
mkdir -p dist
blood build sculta_blood.main --target wasm32-wasip1 -o dist/sculta_blood.wasm
echo "ok: dist/sculta_blood.wasm"
