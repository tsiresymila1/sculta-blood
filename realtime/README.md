# sculta-realtime (SDL3 + wgpu-native)

Spike temps réel multi-OS : fenêtre/input SDL3 + rendu GPU via **wgpu-native** (Metal/Vulkan/DX).

## Validé (macOS arm64)

- `wgpu-native` v29.0.1.1 vendorisé (`vendor/wgpu-macos-aarch64/`).
- FFI Blood (`extern service Sdl`) + shim C (`shim.c`, `wgpu_shim.c`).
- Probe GPU réel : `wgpuCreateInstance` OK.
- Surface/swapchain wgpu depuis fenêtre SDL3 (Metal layer) : adapter/device/queue/configure OK.
- Pipeline GPU mesh : WGSL vertex/fragment + vertex buffer (cube) + uniform MVP + draw + present (240 frames, exit 0).
- Fallback automatique : rendu logiciel mesh (SDL renderer/texture) si wgpu indisponible.

## Build / run

```bash
export PATH="$HOME/.local/blood:$PATH"
cd realtime
blood build --release
./sculta_realtime
```

Sortie attendue :
```
wgpu-native probe: ok
wgpu surface: ok (GPU mesh pipeline)
```

## Cross-platform

- macOS : SDL3 + wgpu-native (Metal) — validé.
- Linux : SDL3 + wgpu-native (Vulkan) — câblage manifest prévu.
- Windows : SDL3 + wgpu-native (DX12/Vulkan) — câblage manifest prévu.
