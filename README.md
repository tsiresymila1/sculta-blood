# sculta-blood

Moteur 3D paramétrique (style [Sculta](https://sculta3d.com)) écrit en [Blood](https://blood-lang.org/) — noyau pur Blood (natif, sans GC) + viewer offline + rendu temps réel SDL3/wgpu-native.

> Expérimental / pré-alpha (Blood 0.0.26).

## Ce que fait le projet

- **Noyau géométrie (pur Blood, f64)** : `Vec3/Aabb/Ray`, mesh (positions+indices), primitives `box/cyl/sphere`, lathe/revolve, tube sweep, grilles planes, transforms (`move/scale/rotate`), merge. Tolérances explicites (plan/weld/ray/enveloppe de coordonnées) dans `core/src/bsp.blood` avec tests.
- **CSG / validation** : différence/union/intersection, prédicats d'orientation exacts, volume signé, coquille fermée/orientée, rejet des solides non-manifold/self-intersecting/cavité pour les exports solides.
- **DSL pipe (Sculta-like)** : `box(4,2,0.4) | move(0,0,0) | rotatez(25) | cut(box(1,1,4))`.
- **Export** : OBJ, STL, **GLB (glTF 2.0)**, **3MF**, **STEP faceted B-Rep** (enveloppe `CLOSED_SHELL`/`FACE_SURFACE`/`PLANE` unique; les cavités multi-coquilles sont rejetées explicitement).
- **Scène** : objets nommés + matériaux (couleur, rugosité, métal, texture procédurale).
- **Viewer offline / image** : rendu logiciel rasterizer (z-buffer, normales lisses, GGX/PBR, shadow map PCF, tonemap) → **PNG** (ou PPM), **4-vues**. `tea` rend une scène tasse/soucoupe/thé/table réaliste.
- **Temps réel (macOS validé)** : fenêtre/input SDL3 + **wgpu-native** (Metal) — surface/swapchain, pipeline WGSL PBR, mesh uploadé depuis Blood/core (`.obj`), depth buffer, input (flèches/space), present.
- **Capture GPU hors écran** : `sculta_blood gpu <expr|tea> [file.png]` rend une frame via wgpu (headless, sans fenêtre) pour validation visuelle.
- **MCP server** : `sculta_blood mcp` (stdio JSON-RPC).

## Structure

```text
core/              # bibliothèque Blood partagée
desktop/           # CLI natif et FFI SDL3/wgpu
wasm/              # entrée WASI
main.blood         # entrée de compatibilité
scripts/           # construction WASM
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
blood build --release
python3 scripts/test_exports.py ./sculta_blood
```

## CLI

```bash
./sculta_blood demo
./sculta_blood eval "box(2,2,2) | cut(box(1,1,4))"
./sculta_blood validate "box(2,2,2) | cut(box(1,1,4))"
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
mkdir -p desktop/vendor
# Exemple macOS arm64
cp -R realtime/vendor/wgpu-macos-aarch64 desktop/vendor/
blood build --release
./sculta_blood view "box(2,1,1) | rotatez(25)"
# ou charger un maillage exporté par le core :
./sculta_blood export "box(2,1,1) | rotatez(25)" /tmp/demo.obj
./sculta_blood view /tmp/demo.obj
```

Sortie attendue :
```text
wgpu-native probe: ok
wgpu surface: ok (GPU mesh pipeline, depth, input)
```

Contrôles : flèches gauche/droite (rotation), espace (stop auto-spin), ESC/quitter pour fermer.

## Architecture

Le fichier `workspace.blood` regroupe les packages suivants.

- `core/` contient la géométrie, les booléens, les exports et le rendu logiciel en Blood pur.
- `desktop/` contient le CLI, SDL3 et wgpu-native. Les sources FFI sont dans `desktop/shim.c` et `desktop/wgpu_shim.c`.
- `wasm/` fournit une entrée WASI utilisant le même cœur.
- La racine fournit un point d’entrée compatible avec le CLI historique.

Depuis la racine, `blood check`, `blood lint` et `blood test` couvrent le workspace. Construire le CLI avec `blood build --release`. Le script `scripts/build_wasm.sh` construit l’entrée WASI dans `dist/`.

Pour le GPU, copier les bibliothèques téléchargées dans `desktop/vendor/`, par exemple sur macOS arm64 après `./realtime/scripts/fetch_wgpu.sh` avec `mkdir -p desktop/vendor && cp -R realtime/vendor/wgpu-macos-aarch64 desktop/vendor/`.

## Géométrie et rendu

Les opérations `cut`, `union` et `intersect` découpent les surfaces de solides fermés, y compris non convexes. Le résultat est soudé et ses arêtes orientées sont contrôlées. Les cas que le moteur ne peut pas fermer produisent une erreur. Le prédicat d’orientation utilise un filtre numérique et des expansions flottantes en cas de cancellation. Les intersections restent construites en `f64` avec des tolérances. Les coordonnées sont limitées à ±10⁹ et le découpage refuse les faces dépassant 65 536 fragments. `merge` concatène les maillages sans effectuer d’union volumique.

`validate` contrôle la topologie, le volume orienté et les intersections de triangles non adjacents. Le contrôle géométrique utilise des tolérances et ignore les paires partageant un sommet. Le STEP exporte une représentation facettée avec une seule enveloppe fermée. Les cavités nécessitant plusieurs enveloppes sont refusées. Le 3MF utilise le mètre comme unité. Les tests Python vérifient les fichiers produits, notamment les références STEP, le ZIP 3MF et les bornes GLB.

Le renderer GPU utilise GGX, la couleur, la rugosité et la métallicité par objet via `Scene.add_material`. Une passe de profondeur directionnelle produit une carte d’ombres filtrée sur 3 × 3 échantillons. `Scene.add_checker` ajoute une texture procédurale. Un éclairage ambiant du ciel et du sol approxime l’éclairage indirect. La commande `viewtex "box(2,1,1)" texture.bmp` charge une image BMP en projection triplanaire avec mipmaps. `gpu <expr|tea> [file.png]` capture une frame hors écran (wgpu/Metal) en PNG pour validation visuelle sans fenêtre.

Le renderer logiciel (`render`/`tea`) utilise un rasterizer z-buffer, des normales lisses, GGX/PBR, une shadow map PCF bilinéaire, une texture bois procédurale et un tonemap ACES-like. Le rendu est produit au pixel près (pas de downscale SSAA) pour éviter le flou.

Validation STEP indépendante (optionnelle) : `python3 scripts/validate_step_ocp.py ./sculta_blood` (requiert `cadquery-ocp`) lit les STEP exportés avec OpenCascade et vérifie solidité/volume/bornes. Le writer STEP reste faceted B-Rep (pas de surfaces analytiques).

## Licence

À définir.
