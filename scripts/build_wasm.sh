#!/usr/bin/env bash
set -euo pipefail
export PATH="$HOME/.local/blood:$HOME/.blood/bin:$PATH"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$ROOT/dist"
cd "$ROOT"
blood build sculta_wasm.main --target wasm32-wasip1 -o "$ROOT/dist/sculta_blood.wasm"
