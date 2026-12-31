# AGENTS.md — sculta-blood

## Projet
Modeleur 3D paramétrique (langage Sculta-Pipe) en **Blood**.
- `core/` : bibliothèque Blood pure, un seul namespace `sculta_core`, sans FFI ni accès fichier.
- `desktop/` : CLI (`src/main.blood`), MCP (`src/mcp.blood`), GPU (`src/gpu.blood` + `shim.c`, `wgpu_shim.c`).
- `wasm/` : entrée WASI + `sculta.mjs`.
- `examples/*.sculta` et `*.dsl` (dialecte compact) : exécutés par `scripts/test_exports.py`.

## Valider avant commit
```bash
export PATH="$HOME/.local/blood:$PATH"
blood check && blood lint && blood test && blood build --release
python3 scripts/test_exports.py ./sculta_blood
bash scripts/build_wasm.sh && node scripts/test_wasm.mjs   # si core/ ou wasm/ change
```

## Essayer
```bash
./sculta_blood help
./sculta_blood spec
./sculta_blood inspect "box(2,2,2) | cut(box(1,1,4))"
./sculta_blood render examples/bracket.sculta /tmp/a.png --scene
./sculta_blood gpu examples/bracket.sculta /tmp/b.png --scene
./sculta_blood view examples/gears.sculta --scene
```

## Conventions
- Erreurs utilisateur : `fail Bad { msg }`, avec la cause et si possible le remède. Jamais d'opération ignorée en silence.
- Toute opération sur solide renvoie un maillage qui passe `is_closed_oriented`, ou échoue.
- Une opération qui déplace des sommets doit mettre à jour ou effacer les surfaces exactes (`Mesh.surfs`, `Tri.surf`) : voir `surface.blood`.
- Une opération qui coupe une face crée ses morceaux avec `Tri.piece`, qui garde matériau, texture, couleur et surface.
- Tolérances relatives à la taille du modèle (`Mesh.diag()`), jamais absolues.
- Nouvelle fonction du langage : l'ajouter dans `eval.blood`, dans `FUNCTIONS` (suggestions) et dans `language_help()` (`report.blood`).
- L'éclairage existe en double : `shading.blood`/`render.blood` et le WGSL de `wgpu_shim.c`. Modifier les deux.
- `font.blood` est généré par `scripts/gen_font.py`.
- Nouveau format : lecture dans `import_file`, écriture dans `export_scene`, noms dans `IMPORT_FORMATS`/`EXPORT_FORMATS`, fichiers liés dans `linked_files` (`links.blood`), et ajout aux tests « every mesh format reads back » et « broken files are rejected ».
- Sculta est sous GPL : s'en servir comme référence de comportement, ne pas copier son code ni ses textes.
- Blood : `let` est mutable, pas d'imports, `v[i]` emprunte, `blood guide traps` en cas de refus.
- Ne pas committer `vendor/`, `dist/` ni les binaires.
