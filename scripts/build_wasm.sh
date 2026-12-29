#!/usr/bin/env bash
set -euo pipefail
export PATH="$HOME/.local/blood:$PATH"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$ROOT/.tmp/wasm-build"
rm -rf "$TMP"
mkdir -p "$TMP/src"
cp "$ROOT/package_wasm.blood" "$TMP/package.blood" 2>/dev/null || true
# copy pure modules
for f in math.blood mesh.blood geom.blood export.blood pipe.blood scene.blood render.blood png.blood; do
  sed 's/namespace sculta_blood\./namespace sculta_blood_wasm./g; s/sculta_blood\./sculta_blood_wasm./g' "$ROOT/src/$f" > "$TMP/src/$f"
done
cat > "$TMP/main.blood" << 'B'
namespace sculta_blood_wasm
pub fn main() -> u8 fails { std.sys.IoError, std.Malformed } {
    provide { std.sys.Host } {
        let m = sculta_blood_wasm.pipe.eval("box(2,1,1)")?
        let s = sculta_blood_wasm.export.mesh_to_obj(m)
        std.sys.Stdio.write_out(s)?
        0
    }
}
B
cat > "$TMP/package.blood" << 'P'
Package {
    name: "sculta_blood_wasm"
    version: "0.1.0"
    entry: "sculta_blood_wasm.main"
}
P
mkdir -p "$ROOT/dist"
cd "$TMP"
blood build sculta_blood_wasm.main --target wasm32-wasip1 -o "$ROOT/dist/sculta_blood.wasm"
echo "ok: $ROOT/dist/sculta_blood.wasm"
