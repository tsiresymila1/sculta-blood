# wgpu-native

`scripts/fetch_wgpu.sh` télécharge les bibliothèques wgpu-native dans `realtime/vendor/`. Copier ensuite le dossier de la plateforme dans `desktop/vendor/` (voir le [README](../README.md)).

- macOS (Metal) : fenêtre et image hors écran validées.
- Linux, Windows : édition de liens prévue ; la fenêtre `view` n'a pas encore de surface sur ces systèmes.
