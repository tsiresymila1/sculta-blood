---
name: sculta-blood
description: Work on the sculta-blood project (Blood parametric 3D engine). Use when editing, testing, or running sculta-blood commands.
---

# sculta-blood

Single CLI Blood project (`sculta_blood`).

## Validate
```bash
export PATH="$HOME/.local/blood:$PATH"
blood check && blood lint && blood test && blood build --release
```

## Run
```bash
./sculta_blood help
./sculta_blood inspect "box(2,2,2) | cut(box(1,1,4))"
./sculta_blood export "box(1,2,3)" /tmp/out.obj
./sculta_blood render "box(2,1,1) | rotatez(25)" /tmp/out.ppm
./sculta_blood view /tmp/out.obj   # realtime GPU (needs SDL3+wgpu-native)
```

## Notes
- Core is pure Blood in `src/`; keep tested.
- FFI lives in `shim.c`, `wgpu_shim.c`, `src/gpu.blood`.
- Do not commit `vendor/` or generated binaries.
