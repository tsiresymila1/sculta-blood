# AGENTS.md — sculta-blood

## Projet
Moteur 3D paramétrique (style Sculta) en **Blood**.
- Cœur pur Blood : `src/` (math/mesh/geom/export/pipe/scene/render/gpu) + `main.blood` (CLI unique).
- Realtime : `shim.c` + `wgpu_shim.c` (SDL3 + wgpu-native), intégré au CLI `view`.

## Commandes (valider avant commit)
```bash
export PATH="$HOME/.local/blood:$PATH"
blood check
blood lint
blood test
blood build --release
```

## Tester le CLI
```bash
./sculta_blood help
./sculta_blood eval "box(2,2,2) | cut(box(1,1,4))"
./sculta_blood inspect "sphere(1,16,12)"
./sculta_blood export "box(4,2,0.4)" /tmp/demo.obj
./sculta_blood render "box(2,1,1) | rotatez(25) | rotatex(20)" /tmp/demo.ppm
```

## Tester le realtime (GPU)
```bash
./realtime/scripts/fetch_wgpu.sh
mkdir -p vendor && cp -R realtime/vendor/wgpu-macos-aarch64 vendor/   # macOS arm64
blood build --release
./sculta_blood view "box(2,1,1) | rotatez(25)"
# ou avec un OBJ arbitraire (core -> realtime)
./sculta_blood export "sphere(1,16,12)" /tmp/demo.obj
./sculta_blood view /tmp/demo.obj
```
Contrôles : flèches = rotation, espace = pause auto-spin, ESC = quitter.

## Conventions
- Blood pré-alpha (v0.0.26). Pas de `let mut`, utiliser `let` mutable + `push/mut` selon règles Blood.
- Garder le cœur (`src/`) pur Blood/testé ; FFI uniquement dans `shim.c/wgpu_shim.c` + `src/gpu.blood`.
- Ne pas committer `vendor/` ni binaires (`sculta_blood`, `.ppm`, `.obj` générés).
- Après modification : `blood check && blood lint && blood test && blood build --release`.

## Layout
- `src/math|mesh|geom|export|pipe|scene|render|gpu.blood` — modules.
- `main.blood` — CLI unique.
- `shim.c` / `wgpu_shim.c` — FFI SDL3/wgpu-native.
- `realtime/scripts/fetch_wgpu.sh` — téléchargement libs wgpu.
