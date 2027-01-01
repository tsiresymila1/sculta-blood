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

## Performances face à Sculta

**En natif, Sculta reste plus rapide et plus économe.** Il va 2 à 4 fois plus vite sur les petits modèles, où sculta-blood passe une dizaine de millisecondes à s'assurer que le fichier est sur le disque, et environ 2 fois sur les grands. L'écart est faible sur l'union lissée à `voxel_size=3/64`. Il prend de 1,7 à 4,1 fois moins de mémoire. **En WASM, sculta-blood est plus rapide** sur les cinq modèles mesurés. Il accepte aussi des modèles et des réglages que Sculta refuse ou plafonne : 2500 trous en un appel, sphères de plus de 96 segments, `subsurf` au-delà du niveau 4.

Sculta 0.5.1 (binaire officiel), Apple M1 Pro, 16 Go, macOS 26.4, le 1er janvier 2027. Le temps est celui de la commande entière, démarrage et écriture du fichier compris : le meilleur de 7 essais, car la machine faisait aussi autre chose. La mémoire est le maximum atteint, en médiane.

### Modèles, exportés en GLB

| Modèle | Réglage | Temps blood | Temps Sculta | Mémoire blood | Mémoire Sculta | Triangles blood | Triangles Sculta | Écart de volume |
|---|---|---|---|---|---|---|---|---|
| Démarrage | `box(1)` | 16 ms | 4 ms | 10 Mo | 3 Mo | 12 | 12 | 0,00 % |
| Plaque percée | 100 trous | 98 ms | 42 ms | 46 Mo | 25 Mo | 13 212 | 13 212 | 0,00 % |
| Plaque percée | 400 trous | 357 ms | 178 ms | 164 Mo | 65 Mo | 52 812 | 52 828 | 0,00 % |
| Plaque percée | 2500 trous | 2,8 s | refusé | 717 Mo | – | 330 012 | – | – |
| Sphère moins sphère | segs=48 | 24 ms | 8 ms | 18 Mo | 8 Mo | 3 064 | 3 064 | 0,00 % |
| Sphère moins sphère | segs=96 | 47 ms | 16 ms | 41 Mo | 19 Mo | 11 982 | 11 982 | 0,00 % |
| Sphère moins sphère | segs=256 (plafond Sculta) | 318 ms | 17 ms | 184 Mo | 19 Mo | 83 926 | 11 982 | 0,12 % |
| Congé sur toutes les arêtes | segs=1 | 19 ms | 5 ms | 11 Mo | 4 Mo | 60 | 44 | 0,08 % |
| Congé sur toutes les arêtes | segs=8 | 23 ms | 7 ms | 12 Mo | 7 Mo | 204 | 716 | 0,11 % |
| Congé sur toutes les arêtes | segs=32 (plafond Sculta) | 38 ms | 6 ms | 13 Mo | 7 Mo | 780 | 716 | 0,17 % |
| Subdivision `subsurf` | niveau 2 | 18 ms | 5 ms | 11 Mo | 3 Mo | 192 | 192 | 0,04 % |
| Subdivision `subsurf` | niveau 4 | 18 ms | 5 ms | 13 Mo | 5 Mo | 3 072 | 3 072 | 0,00 % |
| Subdivision `subsurf` | niveau 6 (plafond Sculta) | 43 ms | 6 ms | 59 Mo | 5 Mo | 49 152 | 3 072 | 0,39 % |
| Union lissée | voxel_size=3/32 | 75 ms | 55 ms | 33 Mo | 8 Mo | 27 620 | 9 060 | 0,38 % |
| Union lissée | voxel_size=3/64 | 230 ms | 220 ms | 96 Mo | 29 Mo | 115 948 | 35 688 | 0,07 % |
| Union lissée | voxel_size=3/96 (plafond Sculta) | 441 ms | 282 ms | 190 Mo | 32 Mo | 258 876 | 50 868 | 0,01 % |
| Engrenage percé | 24 dents | 36 ms | 10 ms | 14 Mo | 8 Mo | 1 664 | 1 280 | 0,60 % |
| Engrenage percé | 120 dents | 42 ms | 18 ms | 24 Mo | 13 Mo | 6 848 | 3 008 | 0,12 % |
| Copies `inst` | 500 sphères | 139 ms | 80 ms | 218 Mo | 94 Mo | 264 000 | 264 000 | 0,00 % |
| Copies `inst` | 2000 sphères | 496 ms | 340 ms | 841 Mo | 381 Mo | 1 056 000 | 1 056 000 | 0,00 % |

« Plafond Sculta » : il réduit le réglage demandé, donc calcule un modèle plus simple ; les temps ne se comparent pas. Les unions lissées et les engrenages n'ont pas le même maillage dans les deux programmes, d'où des nombres de triangles différents.

### Formats

Plaque de 100 trous, 13 212 triangles.

| Format | Temps blood | Temps Sculta | Fichier blood | Fichier Sculta |
|---|---|---|---|---|
| GLB | 123 ms | 43 ms | 467 ko | 462 ko |
| STL | 123 ms | 38 ms | 661 ko | 661 ko |
| 3MF | 106 ms | 36 ms | 1,0 Mo | 853 ko |
| OBJ | 110 ms | 40 ms | 537 ko | 548 ko |
| USDZ | 110 ms | 42 ms | 1,4 Mo | 486 ko |
| STEP | 114 ms | 39 ms | 300 ko | 159 ko |

### Images

Même plaque, vue `iso`. Les rendus ne sont pas équivalents : `render` lance des rayons (ombres, reflets, verre), Sculta dessine un aperçu par triangles.

| Image | Temps `render` | Temps `gpu` | Temps Sculta | Mémoire `render` | Mémoire `gpu` | Mémoire Sculta |
|---|---|---|---|---|---|---|
| 512 × 512 | 239 ms | 152 ms | 43 ms | 53 Mo | 69 Mo | 27 Mo |
| 1024 × 1024 | 579 ms | 180 ms | 46 ms | 55 Mo | 76 Mo | 35 Mo |
| 2048 × 2048 | 2,1 s | 225 ms | 61 ms | 84 Mo | 113 Mo | 54 Mo |

### WASM, dans Node 26

| Modèle (WASM, Node) | Réglage | Temps blood | Temps Sculta | Mémoire blood | Mémoire Sculta |
|---|---|---|---|---|---|
| Démarrage | `box(1)` | 58 ms | 85 ms | 66 Mo | 100 Mo |
| Plaque percée | 100 trous | 208 ms | 305 ms | 106 Mo | 199 Mo |
| Plaque percée | 400 trous | 671 ms | 878 ms | 206 Mo | 220 Mo |
| Sphère moins sphère | segs=48 | 97 ms | 122 ms | 84 Mo | 119 Mo |
| Union lissée | voxel_size=3/64 | 330 ms | 603 ms | 146 Mo | 166 Mo |

### Taille des programmes

| Taille | sculta-blood | Sculta |
|---|---|---|
| Binaire macOS arm64 | 9,4 Mo, plus SDL3 (2,5 Mo) | 5,5 Mo |
| Module WASM | 3,7 Mo | 3,0 Mo |

Pour refaire ces mesures : `python3 scripts/bench.py ./sculta_blood chemin/sculta chemin/node_modules/sculta-3d`.

## Limites

Les plafonds sont des garde-fous contre la saturation de la mémoire : 50 millions de triangles par pièce, 268 mégapixels par image, 65 536 segments par cercle. Une plaque de 10 000 trous se calcule en une vingtaine de secondes.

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
