# sculta-blood

Moteur 3D paramétrique (style [Sculta](https://sculta3d.com)) écrit en [Blood](https://blood-lang.org/) — noyau pur Blood (natif, sans GC) + viewer offline + rendu temps réel SDL3/wgpu-native.

> Expérimental / pré-alpha (Blood 0.0.26).

## Ce que fait le projet

- **Noyau géométrie (pur Blood)** : `Vec3/Aabb/Ray`, mesh (positions+indices), primitives `box/cyl/sphere`, transforms (`move/scale/rotate`), merge.
- **DSL pipe (Sculta-like)** : `box(4,2,0.4) | move(0,0,0) | rotatez(25) | cut(box(1,1,4))`.
- **Export** : OBJ, STL ASCII.
- **Scène** : objets nommés + merge.
- **Viewer offline** : rendu logiciel (z-buffer + Lambert) → PPM.
- **Temps réel (macOS validé)** : fenêtre/input SDL3 + **wgpu-native** (Metal) — surface/swapchain, pipeline WGSL, mesh uploadé depuis Blood/core (`.obj`), depth buffer, input (flèches/space), present.

## Structure

```text
src/                # cœur pur Blood (math/mesh/geom/export/pipe/scene/render)
main.blood          # CLI
realtime/           # spike temps réel SDL3 + wgpu-native (FFI C shim)
  main.blood        # boucle temps réel (GPU mesh + fallback logiciel)
  shim.c            # SDL3 window/input/texture
  wgpu_shim.c       # wgpu-native surface + pipeline + draw
  scripts/fetch_wgpu.sh
.github/workflows/ci.yml
```

## Prérequis

- [Blood](https://blood-lang.org/) `0.0.26` (`blood` dans le PATH)
- Clang 16+
- Pour le temps réel : SDL3 + libs wgpu-native

## Build / test (cœur)

```bash
blood check
blood lint
blood test
blood build
```

## CLI

```bash
./sculta_blood demo
./sculta_blood eval "box(2,2,2) | cut(box(1,1,4))"
./sculta_blood obj "sphere(1, 12, 8)"
./sculta_blood export "box(4,2,0.4)" out.obj
./sculta_blood render "box(2,1,1) | rotatez(25) | rotatex(20)" out.ppm
./sculta_blood scene
./sculta_blood info
```

## Temps réel (SDL3 + wgpu-native)

```bash
# télécharger les libs wgpu-native (mac/linux/windows)
./realtime/scripts/fetch_wgpu.sh

cd realtime
blood build --release
./sculta_realtime
# ou charger un maillage exporté par le core :
./sculta_blood export "box(2,1,1) | rotatez(25)" /tmp/demo.obj
cd realtime && ./sculta_realtime /tmp/demo.obj
```

Sortie attendue :
```text
wgpu-native probe: ok
wgpu surface: ok (GPU mesh pipeline, depth, input)
```

Contrôles : flèches gauche/droite (rotation), espace (stop auto-spin), ESC/quitter pour fermer.

## Architecture

- **Cœur pur Blood** (portable natif+WASM) : math/geom/mesh/scene/pipe/export.
- **Plateforme (FFI)** : SDL3 (fenêtre/input) + wgpu-native (Metal macOS, Vulkan Linux, DX12/Vulkan Windows).
- **Renderer** : pipeline WGSL, vertex buffer uploadé depuis Blood, depth, present ; fallback logiciel.

## Statut

- ✅ Cœur Sculta-like (géométrie/pipe/export) validé (`blood test` 35 pass).
- ✅ Viewer offline PPM.
- ✅ Temps réel SDL3 + wgpu-native : surface/swapchain/pipeline mesh/depth/input/present (macOS validé).
- ✅ Depth buffer, input caméra (flèches/space), chargement OBJ arbitraire (core → realtime).
- ✅ CI macOS/Linux/Windows (artefacts).

## Licence

À définir.
