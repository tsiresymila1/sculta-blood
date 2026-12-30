---
name: sculta-blood
description: Work on the sculta-blood project (Blood parametric 3D modeler), or model and render 3D parts with its CLI. Use when editing, testing, or running sculta-blood.
---

# sculta-blood

Read `AGENTS.md` first: layout, validation commands and conventions.

## Model something
1. `./sculta_blood spec` prints the script language.
2. Write a `.sculta` file; name the parts, prefix helpers with `_`.
3. `./sculta_blood inspect file.sculta`, then `lint file.sculta`.
4. `./sculta_blood render file.sculta out.png --scene` and look at the image.
5. `./sculta_blood export file.sculta out.glb --scene` (or stl, 3mf, step, obj, ply, off, svg).

Without `--scene` only the last part is used.
