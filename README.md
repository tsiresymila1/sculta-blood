# sculta-blood

Modeleur 3D paramétrique piloté par script, écrit en [Blood](https://blood-lang.org/) : noyau de solides, rendu CPU/GPU, serveur MCP et module WASM. Le langage suit **Sculta-Pipe**, celui de [Sculta](https://github.com/wrong-nebula/sculta). Projet indépendant.

![Galerie](docs/gallery.png)

> Blood 0.0.26 est pré-alpha : attendez-vous à des changements.

## Exemple

```text
units("mm")
plaque = extrude2d(rect2d(120, 80, r=10), 0, 8)
  | cut(cyl(4.5, 40), at=[(x, y, 0) for x in [-45, 45] for y in [-26, 26]])
  | bevel(between(top, sides), 1, segs=3)
  | mat("anodisé", color=(0.16, 0.42, 0.62), metallic=0.75, roughness=0.32)
assert section_loops(plaque, 4) == 5, "contour et quatre trous"
```

```bash
./sculta_blood inspect plaque.sculta                       # topologie, volume, dimensions
./sculta_blood render plaque.sculta plaque.png             # aperçu CPU
./sculta_blood render plaque.sculta final.png --samples 256  # path tracing
./sculta_blood view plaque.sculta                          # fenêtre temps réel
./sculta_blood export plaque.sculta plaque.step
```

L'entrée est un fichier `.sculta`, un maillage, `-` (stdin) ou un script en texte : `"box(2,1,1) | cut(cyl(0.3,2))"`. Comme dans Sculta, la **dernière pièce** est utilisée par défaut ; `--scene` les prend toutes. `./sculta_blood spec` affiche la référence du langage, `help` les options. D'autres scripts sont dans [`examples/`](examples).

## Textures

```text
mur = box(5, 0.5, 2.4)
  | uv_map("box", scale=0.8)
  | mat("briques", texture="bricks.jpg", normal_map="bricks_normal.png", rough_map="bricks_rough.png")
```

![Textures](docs/textured.png)

Modes de `uv_map` : `box`, `planar`, `fit` (image entière sur la pièce), `cylinder`, `sphere` ; `scale` est en répétitions par unité. Sans placement, `box` est utilisé. Les chemins sont relatifs au script et doivent y figurer en clair.

## Dialecte compact

```text
new plaque box 60 40 5 z0 0
bev plaque vertical 6 6
sub plaque cyl 2.5 12 @ 22 12 2 , -22 12 2
```

Une commande par ligne, sans parenthèses. Utilisez l'extension `.dsl` ou `--dialect compact` ; `sculta_blood spec --dialect compact` donne la liste.

## Dessins SVG et DXF

```text
units("mm")
plaque = load("plaque.dxf", segs=64) | extrude2d(0, 4)
```

Un contour fermé devient un profil, un contour intérieur un trou. L'échelle vient du fichier (taille de page SVG, `$INSUNITS` DXF) ; un DXF sans unité prend celle du script. Lignes et arcs DXF séparés sont raccordés bout à bout. Ce qui est ignoré est signalé. Exemple : `examples/drawings.sculta`.

## Fonctions

- **Modélisation** : 24 primitives (dont engrenages droits et coniques, vis sans fin, tôles, terrains), profils 2D (congés, offset, booléens), lofts, balayages, lathe, filetages, engrenages, texte, enveloppe convexe, Bézier/NURBS.
- **Opérations** : booléens francs ou lissés, `bevel` (chanfrein et congé), `shell`, `extrude`, `inset`, `deform`, `subsurf`, `mirror`, `array`, `radial`, `bisect`, `repair`, `remesh`, `decimate`.
- **Script** : variables, macros `def`, listes en compréhension, unités, `assert`, contrôles de jeu et de collision. Un script en échec laisse la session intacte et indique la ligne et la cause.
- **Textures** : images PNG et JPEG avec relief (`normal_map`) et rugosité (`rough_map`), placées par `uv_map` ou dépliées par `unwrap`. Elles suivent la pièce à travers les booléens et les déplacements.
- **Couleurs** : `vcolor` peint les sommets d'une couleur, d'un dégradé (`low=`, `high=`) ou de paliers de hauteur (`ramp=`) ; elles suivent la pièce à travers les booléens. `mat(emissive_map=)` fait briller une image.
- **Origines** : `pivot("base")`, `pivot("center")` ou `pivot((x, y, z))` fixe l'origine d'une pièce ou d'un groupe dans les exports GLB, USDZ, FBX et DAE.
- **Rendu CPU** : lancer de rayons multithread. Aperçu sans bruit, ou path tracing avec `--samples` : verre, métaux, émission, éclairage `.hdr` avec `--env`, fond transparent, vues normées et planche 4 vues.
- **Rendu GPU** : wgpu avec MSAA et ombres, même caméra et mêmes matériaux que le CPU ; fenêtre interactive (`view`) ou image (`gpu`).
- **Export** : FBX (Blender, Unity, Unreal ; textures incluses), DAE, GLB et USDZ (matériaux, textures, groupes, normales ; USDZ pour Quick Look sur iPhone et Mac), OBJ + MTL + textures, STL, 3MF (couleurs), STEP (surfaces exactes), PLY, OFF, plan coté SVG.
- **Pièces d'un assemblage** : `load_scene("robot.step")` crée une pièce nommée par solide, avec ses groupes (STEP, GLB, FBX, DAE). `load` réunit tout en une pièce. En ligne de commande, `--scene` fait de même sur un fichier.
- **Import** avec `load("…")` : GLB, FBX, DAE, OBJ, STL, 3MF, STEP, PLY, OFF, et les contours SVG ou DXF comme profils 2D.
- **Contrôle** : `lint` signale parois fines, chevauchements et pièces flottantes.

## Construire et tester

Prérequis : Blood 0.0.26, Clang 16+, SDL3 et wgpu-native.

```bash
./realtime/scripts/fetch_wgpu.sh
mkdir -p desktop/vendor
cp -R realtime/vendor/wgpu-macos-aarch64 desktop/vendor/   # exemple macOS arm64

blood check && blood lint && blood test && blood build --release
python3 scripts/test_exports.py ./sculta_blood
```

`scripts/validate_step_ocp.py` relit les STEP avec OpenCascade (demande `cadquery-ocp`).

## Agents : MCP

```json
{ "mcpServers": { "sculta": { "command": "/chemin/sculta_blood", "args": ["mcp", "--root", "/chemin/projet"] } } }
```

Outils : `eval`, `inspect`, `render` (renvoie l'image), `export`, `tx` (points de reprise). Les chemins hors de `--root` sont refusés ; les liens symboliques situés dans ce dossier sont suivis.

## JavaScript : WASM

```bash
bash scripts/build_wasm.sh && node scripts/test_wasm.mjs
```

```js
import { loadSculta } from "./wasm/sculta.mjs";
const sculta = await loadSculta(await fetch("sculta_blood.wasm"));
const glb = sculta.exportMesh("a = box(1) | cut(cyl(0.2, 2))", "glb");
const png = sculta.renderPng("a = box(1)", { width: 640, height: 480 });
```

Les fichiers lus par `load()` ou `texture=` se passent en option : `{ files: { "bois.jpg": octets } }`.

## Architecture

| Dossier | Rôle |
|---|---|
| `core/` | Bibliothèque en Blood pur : noyau (`solid`), géométrie, langage (`parse`, `eval`), rendu (`render`, `shading`), formats |
| `desktop/` | CLI, serveur MCP, et FFI SDL3/wgpu (`shim.c`, `wgpu_shim.c`) |
| `wasm/` | Entrée WASI et API JavaScript |

Les booléens créent chaque point d'intersection une seule fois et le partagent par index entre les triangles voisins : le résultat est fermé par construction. Les points plus proches que 10⁻⁸ de la taille du modèle sont confondus. Quand deux solides ne se touchent que par une arête ou un sommet, le second est décalé de quelques millionièmes pour obtenir un solide valide.

## STEP

L'export suit la surface exacte de chaque face à travers les booléens, `bevel`, `shell` et les déplacements, puis écrit de vraies faces et arêtes (cercles, droites, courbes) en millimètres. Un perçage de rayon 4 est donc un cylindre de rayon 4 dans votre logiciel de CAO, et non 32 facettes.

`load("piece.step", segs=48)` relit un fichier STEP (AP203, AP214, AP242) : assemblages, unités, couleurs, surfaces planes, coniques, sphériques, toriques, extrudées, de révolution et NURBS. `segs` règle la finesse.

## Limites

- Les pièces sont des maillages. À l'export STEP, cylindres, cônes, sphères, tores et congés redeviennent des surfaces exactes si `segs` vaut 16 ou plus. Filetages, engrenages, lofts, tubes et formes déformées restent à facettes planes. Une pièce trop complexe à reconstruire est écrite en facettes, avec un message ; augmenter `segs` aide souvent.
- Un congé dont le rayon dépasse les détails voisins est refusé. Sur `bevel(all)`, les coins sont l'intersection des congés d'arêtes, pas une sphère.
- Les booléens lissés et `remesh` passent par une grille de voxels : les arêtes vives s'adoucissent.
- Fenêtre `view` : macOS seulement. Sur GPU, le verre est une simple transparence.
- JPEG progressif et PNG entrelacé refusés. Les textures ne sont pas écrites en 3MF, PLY ni OFF.
- Dessins SVG et DXF : contours fermés seulement, sans `<text>`, `<use>` ni hachures. Des contours qui se croisent sont refusés.
- `decimate` rend des facettes planes : l'export STEP de la pièce n'a plus de surfaces exactes.
- L'USDZ s'exporte mais ne s'importe pas ; le verre y devient une transparence.
- Import STEP : les solides deviennent des maillages, souvent réécrits en facettes à l'export STEP. Quelques types rares (surfaces décalées, courbes composites) et des faces très tourmentées sont refusés, avec le numéro de la face.
- Couleurs par sommet : perdues en OBJ, STL, 3MF et STEP. Un `mat` ou `color` placé après `vcolor` les efface.
- Import FBX et DAE : géométrie, hiérarchie, matériaux et couleurs, sans animation ni squelette. Les images rangées à côté du fichier ne sont pas lues, avec un message.
- Absents par rapport à Sculta : `vcolor(fn=)` et occlusion ambiante cuite, `imprint`, `scatter`, déformations `curve`, `lattice` et `shear`, formats X3D, VRML, AMF et VOX.

## Licence

[MIT](LICENSE).
