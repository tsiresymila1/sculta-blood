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

L'entrée est un fichier `.sculta`, un modèle, un dessin SVG ou DXF, `-` (stdin) ou un script en texte : `"box(2,1,1) | cut(cyl(0.3,2))"`. Comme dans Sculta, la **dernière pièce** est utilisée par défaut ; `--scene` les prend toutes. `./sculta_blood spec` affiche la référence du langage, `help` les options. D'autres scripts sont dans [`examples/`](examples).

## Textures

```text
mur = box(5, 0.5, 2.4)
  | uv_map("box", scale=0.8)
  | mat("briques", texture="bricks.jpg", normal_map="bricks_normal.png", rough_map="bricks_rough.png")
```

![Textures](docs/textured.png)

Modes de `uv_map` : `box`, `planar`, `fit` (image entière sur la pièce), `cylinder`, `sphere` ; `scale` est en répétitions par unité. Sans placement, `box` est utilisé. Les chemins sont relatifs au script et doivent y figurer en clair.

## Détails et déformations

```text
corps = cyl(3.6, 9, segs=96, z0=0)
mot = text3d("BLOOD", height=1.6, depth=0.25) | map_surface(corps, mode="wrap", offset=-0.05)
tasse = corps | add(mot) | vcolor(fn=(p, n) -> (0.2, 0.4 + p[2] * 0.03, 0.6), ao=0.5)
```

Voir `examples/sculpting.sculta`.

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

- **Modélisation** : une trentaine de primitives (engrenages droits et coniques, vis sans fin, tôles, terrains, filetages), profils 2D (congés, offset, booléens), lofts lissés, balayages à taille variable, texte (police intégrée ou fichier `.ttf`), enveloppe convexe, Bézier/NURBS.
- **Opérations** : booléens francs ou lissés, `bevel` (chanfrein, congé, profil réglable), `shell`, `offset`, `extrude`, `inset`, `subsurf` (Catmull-Clark), `mirror`, `array`, `radial`, `inst`, `bisect`, `repair`, `remesh`, `decimate`.
- **Déformations et relief** : `deform` (torsion, courbure, fuselage, cisaillement, chemin, cage, bruit), `map_surface` (détails enroulés ou projetés sur une surface), `grid_on`, `imprint`, `conform`, `scatter`.
- **Script** : variables, macros `def` et `(p, n) -> …`, `include`, données `load_csv` et `load_json`, bibliothèque de pièces mécaniques (`spec --topic stdlib`), listes en compréhension, unités, `assert`, contrôles de jeu et de collision. Un script en échec laisse la session intacte et indique la ligne et la cause.
- **Textures** : images PNG, JPEG, WebP, BMP et TGA avec relief (`normal_map`) et rugosité (`rough_map`), placées par `uv_map` ou dépliées par `unwrap`. Elles suivent la pièce à travers les booléens et les déplacements.
- **Couleurs** : `vcolor` peint les sommets d'une couleur, d'un dégradé (`low=`, `high=`) de paliers de hauteur (`ramp=`) ou d'une formule (`fn=`), avec lumière et occlusion ambiante cuites (`sun=`, `ao=`) ; elles suivent la pièce à travers les booléens. `mat(emissive_map=)` fait briller une image.
- **Origines** : `pivot("base")`, `pivot("center")` ou `pivot((x, y, z))` fixe l'origine d'une pièce ou d'un groupe dans les exports GLB, glTF, USD, FBX, DAE, X3D et VRML.
- **Rendu CPU** : lancer de rayons multithread. Aperçu sans bruit, ou path tracing avec `--samples` : verre, métaux, émission, éclairage `.hdr` avec `--env`, fond transparent, vues normées, planche 4 vues, arêtes (`--mode wire`) et coupe (`--mode section`).
- **Rendu GPU** : wgpu avec MSAA, ombres et verre à réfraction ; même caméra, mêmes matériaux et mêmes options que le CPU (`--env`, `--mode`, `--transparent`, `--exposure`, 4 vues) ; fenêtre interactive (`view`) ou image (`gpu`).
- **Fichiers** : voir le tableau ci-dessous. `load` réunit un modèle en une pièce ; `load_scene("robot.step")` crée une pièce nommée par solide, avec ses groupes ; `frames=true` garde aussi la position et les axes des groupes glTF. En ligne de commande, `--scene` fait de même. Les fichiers liés (MTL, images, `.bin`) sont lus à côté du modèle. `load("renard.glb", time=1.2, animation="Walk")` fige un modèle glTF animé à un instant : squelette, cibles de déformation et mouvements.
- **Contrôle** : `lint` signale parois fines, chevauchements et pièces flottantes.

## Formats

| Format | Lecture | Écriture | Conserve |
|---|---|---|---|
| GLB, glTF | oui, aussi Draco et meshopt | oui | matériaux, textures, couleurs, groupes, tangentes |
| USDZ, USDA, USDC | oui | oui (texte) | matériaux, textures, couleurs, groupes |
| FBX, DAE | oui | oui | matériaux, textures, couleurs, groupes |
| X3D, VRML 1 et 2 | oui | oui (VRML 2) | matériaux, texture, couleurs, groupes |
| OBJ + MTL | oui | oui | matériaux, textures, couleurs par sommet |
| 3MF | oui | oui | matériaux, texture, couleurs, composants |
| AMF | oui | oui | matériaux, une couleur par face |
| STEP | oui | oui | surfaces exactes, couleurs, assemblages en lecture |
| VOX (MagicaVoxel) | oui | oui (`--voxels N`) | palette de 255 couleurs |
| PLY, OFF | oui | oui | couleurs (OFF : une par face) |
| STL | oui | oui | géométrie |
| DXF | contours 2D, `3DFACE` | `3DFACE`, coupe (`--section Z`) | calques en noms de pièces |
| SVG | contours 2D | plan coté, coupe (`--section Z`) | — |

`export` accepte plusieurs sorties : `./sculta_blood export piece.sculta a.glb b.step c.png`. `--ascii` écrit STL et PLY en texte.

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

`load("piece.step", segs=48)` relit un fichier STEP (AP203, AP214, AP242) : assemblages, unités, couleurs, surfaces planes, coniques, sphériques, toriques, extrudées, de révolution, NURBS et décalées, courbes composites. `segs` règle la finesse.

## Limites

Les plafonds sont des garde-fous contre la saturation de la mémoire : 50 millions de triangles par pièce, 268 mégapixels par image, 65 536 segments par cercle. Une plaque de 10 000 trous se calcule en quelques secondes.

- Les pièces sont des maillages. À l'export STEP, cylindres, cônes, sphères, tores et congés redeviennent des surfaces exactes si `segs` vaut 16 ou plus. Filetages, engrenages, lofts, balayages et formes déformées ou décimées restent à facettes. Une pièce trop complexe à reconstruire est écrite en facettes, avec un message.
- Un congé dont le rayon dépasse les détails voisins est refusé. Sur `bevel(all)`, les coins sont l'intersection des congés d'arêtes, pas une sphère.
- Les booléens lissés et `remesh` passent par une grille de voxels : les arêtes vives s'adoucissent.
- Sur GPU, un objet de verre montre ce qui est visible à l'écran derrière lui, pas ce qui est hors champ ; `render` n'a pas cette limite. La fenêtre `view` est testée sur macOS et sur Linux (X11) ; Wayland et Windows sont prévus mais non testés.
- Non lus : images KTX2 des glTF. Un message le dit. Les animations sont lues à un instant donné, pas exportées.
- Dessins : un texte SVG est écrit dans la police intégrée ; les hachures DXF servent de contour quand le dessin n'en a pas d'autre.
- Ce que le format ne prévoit pas se perd : couleurs en STL, couleurs par sommet en STEP, verre en USD (transparence).
- Import STEP : les solides deviennent des maillages, souvent réécrits en facettes. Des faces très tourmentées sont refusées, avec le numéro de la face.
- `noise` et `rand` : `rand` donne les mêmes nombres que Sculta, `noise` non.

## Licence

[MIT](LICENSE). Les lecteurs Draco, meshopt et WebP suivent les formats publiés ; les tables VP8 viennent de la norme (RFC 6386).
