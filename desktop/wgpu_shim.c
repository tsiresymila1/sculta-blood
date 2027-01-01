#include "webgpu/webgpu.h"
#include "sdl_load.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <time.h>
#endif

static void pause_ms(int ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000};
    nanosleep(&t, NULL);
#endif
}

#define SAMPLES 4
#define SHADOW_SIZE 2048

/* 25 floats: position, normal, linear color, roughness, metallic, pattern
   scale (> 0 checker, < 0 wood), emission (red -1 marks the floor), unused,
   texture coordinate (v down), and the layers of the color, normal,
   roughness and emission pictures (-1 for none), share of light that passes
   through, refraction index, size of the part. */
typedef struct { float v[25]; } Vertex;

/* Triangles of one see-through part. */
typedef struct { uint32_t first, count; float center[3], away; } Glass;
#define GLASS_LAYERS 32

/* Scene parameters from Blood, see gpu.blood. */
enum { P_EYE = 0, P_TARGET = 3, P_FOV = 6, P_SUN = 7, P_SUN_COLOR = 10, P_CENTER = 13, P_RADIUS = 16, P_FLOOR = 17, P_EXPOSURE = 18, P_WIRE = 19, P_CLEAR = 20, P_COUNT = 21 };

typedef struct {
    float mvp[16];
    float light_mvp[16];
    float eye[4];     /* w: scene radius */
    float sun[4];     /* w: unused */
    float sun_color[4]; /* w: floor visible */
    float right[4];   /* w: tan(fov/2) * aspect */
    float up[4];      /* w: tan(fov/2) */
    float back[4];    /* w: 1 with an environment picture */
    float more[4];    /* exposure, wire, depth terms of the projection */
} Uniforms;

typedef struct {
    WGPUInstance instance;
    SDL_MetalView metal;
    WGPUSurface surface;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPUTextureFormat format;
    WGPURenderPipeline pipeline, sky, shadow_pipeline, glass_pipeline, depth_pipeline, back_pipeline, near_pipeline, tint_pipeline;
    WGPUBindGroup group, sky_group, shadow_group, depth_group, back_group, near_group, tint_group, glass_group[2];
    WGPUTexture shadow_texture, color_texture, depth_texture, msaa_texture, capture_texture, tint_texture, tints_texture, env_texture, behind_texture[2], back_texture, near_texture, back_depth_texture, scene_depth_texture;
    WGPUTextureView shadow_view, color_view, data_view, depth_view, msaa_view, tint_view, tints_view, env_view, behind_view[2], back_view, near_view, back_depth_view, scene_depth_view;
    WGPUSampler shadow_sampler, color_sampler;
    WGPUBuffer vertices, uniforms;
    uint32_t vertex_count, solid_count, glass_count, width, height;
    Glass *glass;
    WGPULimits limits;
} Ctx;

/* The lighting mirrors core/src/render.blood (preview) and shading.blood. */
static const char *WGSL =
"struct U { mvp: mat4x4f, light_mvp: mat4x4f, eye: vec4f, sun: vec4f, sun_color: vec4f, right: vec4f, up: vec4f, back: vec4f, more: vec4f };\n"
"@group(0) @binding(0) var<uniform> u: U;\n"
"@group(0) @binding(1) var shadow_tex: texture_depth_2d;\n"
"@group(0) @binding(2) var shadow_smp: sampler_comparison;\n"
"@group(0) @binding(3) var pics: texture_2d_array<f32>;\n"
"@group(0) @binding(4) var pic_smp: sampler;\n"
"@group(0) @binding(5) var data: texture_2d_array<f32>;\n"
"@group(0) @binding(6) var tint_tex: texture_depth_2d;\n"
"@group(0) @binding(7) var env_tex: texture_2d<f32>;\n"
"@group(0) @binding(8) var behind: texture_2d<f32>;\n"
"@group(0) @binding(9) var exits: texture_2d<f32>;\n"
"@group(0) @binding(11) var entries: texture_2d<f32>;\n"
"@group(0) @binding(10) var depths: texture_depth_2d;\n"
"@group(0) @binding(12) var tints: texture_2d<f32>;\n"
"struct In { @location(0) pos: vec3f, @location(1) nor: vec3f, @location(2) col: vec3f, @location(3) mat: vec3f, @location(4) glow: vec4f, @location(5) uv: vec2f, @location(6) layer: vec4f, @location(7) glass: vec3f };\n"
"struct Out { @builtin(position) p: vec4f, @location(0) w: vec3f, @location(1) n: vec3f, @location(2) col: vec3f, @location(3) mat: vec3f, @location(4) glow: vec4f, @location(5) uv: vec2f, @location(6) @interpolate(flat) layer: vec4f, @location(7) @interpolate(flat) glass: vec3f, @location(8) side: vec3f };\n"
"@vertex fn vs(i: In, @builtin(vertex_index) k: u32) -> Out { return Out(u.mvp * vec4f(i.pos, 1.0), i.pos, i.nor, i.col, i.mat, i.glow, i.uv, i.layer, i.glass, vec3f(vec3u(k % 3u) == vec3u(0u, 1u, 2u))); }\n"
"@vertex fn vs_shadow(i: In) -> @builtin(position) vec4f { return u.light_mvp * vec4f(i.pos, 1.0); }\n"
"@vertex fn vs_tint(i: In) -> Out { return Out(u.light_mvp * vec4f(i.pos, 1.0), i.pos, i.nor, i.col, i.mat, i.glow, i.uv, i.layer, i.glass, vec3f(1.0)); }\n"
/* Sunlight crosses two sides of a glass part. */
"@fragment fn fs_tint(i: Out) -> @location(0) vec4f { return vec4f(i.glass.x * i.glass.x * 0.81); }\n"
"@vertex fn vs_depth(i: In) -> @builtin(position) vec4f { return u.mvp * vec4f(i.pos, 1.0); }\n"
"struct Sky { @builtin(position) p: vec4f, @location(0) d: vec3f };\n"
"@vertex fn vs_sky(@builtin(vertex_index) i: u32) -> Sky {\n"
"  let q = vec2f(f32((i << 1u) & 2u), f32(i & 2u)) * 2.0 - 1.0;\n"
"  return Sky(vec4f(q, 1.0, 1.0), u.right.xyz * q.x * u.right.w + u.up.xyz * q.y * u.up.w - u.back.xyz); }\n"
"fn soft_box(d: vec3f, c: vec3f, size: f32, blur: f32) -> f32 { return smoothstep(0.0, 1.0, (dot(d, normalize(c)) - (1.0 - size)) / blur); }\n"
"fn picture(d: vec3f) -> vec3f { let s = vec2f(textureDimensions(env_tex)) - vec2f(0.0, 17.0);\n"
"  let q = vec2f(fract(atan2(d.y, d.x + 1e-9) / 6.2831853 + 0.5), acos(clamp(d.z, -1.0, 1.0)) / 3.14159265);\n"
"  return textureLoad(env_tex, vec2i(min(q * s, s - 1.0)), 0).rgb; }\n"
"fn env(d: vec3f) -> vec3f { if (u.back.w > 0.0) { return picture(normalize(d)); }\n"
"  return mix(vec3f(0.13, 0.13, 0.14), vec3f(0.34, 0.37, 0.43), d.z * 0.5 + 0.5)\n"
"    + vec3f(1.0, 0.97, 0.92) * soft_box(d, vec3f(-0.6, -0.5, 0.7), 0.10, 0.06) * 3.2\n"
"    + vec3f(0.85, 0.92, 1.0) * soft_box(d, vec3f(0.8, 0.5, 0.35), 0.06, 0.04) * 2.2\n"
"    + vec3f(1.0) * soft_box(d, vec3f(0.1, 0.0, 1.0), 0.05, 0.04) * 1.6; }\n"
"fn seen(d: vec3f) -> vec3f { return mix(env(d), vec3f(0.44, 0.44, 0.45), clamp(-d.z * 4.0, 0.0, 1.0) * u.sun_color.w); }\n"
"fn backdrop(d: vec3f) -> vec3f { if (u.back.w > 0.0) { return picture(normalize(d)); } return mix(vec3f(0.26, 0.27, 0.29), vec3f(0.50, 0.53, 0.58), clamp(d.z * 1.4 + 0.35, 0.0, 1.0)); }\n"
"fn film(c: vec3f) -> vec3f { let v = max(c * u.more.x, vec3f(0.0));\n"
"  let t = clamp(v * (2.51 * v + 0.03) / (v * (2.43 * v + 0.59) + 0.14), vec3f(0.0), vec3f(1.0));\n"
"  return select(1.055 * pow(t, vec3f(1.0 / 2.4)) - 0.055, t * 12.92, t <= vec3f(0.0031308)); }\n"
"fn unfilm(c: vec3f) -> vec3f { let t = min(select(pow((c + 0.055) / 1.055, vec3f(2.4)), c / 12.92, c <= vec3f(0.04045)), vec3f(0.995));\n"
"  let a = 2.51 - 2.43 * t; let b = 0.03 - 0.59 * t; return (sqrt(b * b + 0.56 * a * t) - b) / (2.0 * a * u.more.x); }\n"
"fn perp(a: vec3f) -> vec3f { return normalize(cross(a, select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(a.x) < 0.6))); }\n"
"fn glow(i: i32, j: i32) -> vec3f { return textureLoad(env_tex, vec2i(i % 32, j + i32(textureDimensions(env_tex).y) - 17), 0).rgb; }\n"
"fn ambient(n: vec3f) -> vec3f { if (u.back.w > 0.0) { let t = perp(vec3f(0.0, 0.0, 1.0)); let a = fract(atan2(dot(n, cross(vec3f(0.0, 0.0, 1.0), t)), dot(n, t) + 1e-9) / 6.2831853) * 32.0;\n"
"    let h = clamp((n.z + 1.0) * 8.0, 0.0, 15.9999); let i = min(i32(a), 31); let j = i32(h); let k = a - f32(i);\n"
"    return mix(mix(glow(i, j), glow(i + 1, j), k), mix(glow(i, j + 1), glow(i + 1, j + 1), k), h - f32(j)); }\n"
"  let x = perp(n); let y = cross(n, x); var s = seen(n) * 0.28;\n"
"  for (var i = 0; i < 8; i++) { let a = f32(i) * 0.7853982; s += seen(n * 0.6 + x * cos(a) * 0.8 + y * sin(a) * 0.8) * 0.09; } return s; }\n"
"fn glossy(d: vec3f, rough: f32) -> vec3f { if (rough < 0.08) { return seen(d); }\n"
"  let x = perp(d); let y = cross(d, x); let r = rough * 0.8; var s = seen(d);\n"
"  for (var i = 0; i < 6; i++) { let a = f32(i) * 1.0471976; s += seen(normalize(d + x * cos(a) * r + y * sin(a) * r)); } return s / 7.0; }\n"
"fn lit(w: vec3f, n: vec3f) -> f32 { let q4 = u.light_mvp * vec4f(w + n * u.eye.w * 0.004, 1.0); let q = q4.xyz;\n"
"  let uv = q.xy * vec2f(0.5, -0.5) + 0.5;\n"
"  if (any(uv < vec2f(0.0)) || any(uv > vec2f(1.0)) || q.z < 0.0 || q.z > 1.0) { return 1.0; }\n"
"  var s = 0.0; var g = 0.0; for (var y = -1; y <= 1; y++) { for (var x = -1; x <= 1; x++) {\n"
"    let at = uv + vec2f(f32(x), f32(y)) / 2048.0; s += textureSampleCompareLevel(shadow_tex, shadow_smp, at, q.z - 0.0008);\n"
"    g += textureSampleCompareLevel(tint_tex, shadow_smp, at, q.z - 0.0008); } } return s / 9.0 * mix(textureLoad(tints, vec2i(clamp(uv * 2048.0, vec2f(0.0), vec2f(2047.0))), 0).x, 1.0, g / 9.0); }\n"
"fn wood(p: vec3f) -> f32 { let v = p.y / 1.65; let plank = floor(v); let e = abs(v - plank - 0.5);\n"
"  let seam = select(clamp((e - 0.470) / 0.018, 0.0, 1.0) * 0.32, 0.42, e > 0.488); let off = sin(plank * 12.9898) * 3.1;\n"
"  let g1 = sin((p.y + off) * 17.0 + sin(p.x * 1.3 + plank * 2.1) * 1.6); let g2 = sin(p.x * 0.9 + p.y * 4.3 + off);\n"
"  let g3 = sin((p.x * 0.35 + p.y * 1.1 + off * 0.2) * 6.0);\n"
"  return (0.84 + 0.14 * g1 + 0.06 * g2 * g3 - seam) * (1.0 + 0.055 * sin(plank * 2.7 + 0.6)); }\n"
"fn checker(p: vec3f) -> f32 { let k = floor(p.x + 1e-4) + floor(p.y + 1e-4) + floor(p.z + 1e-4); return select(1.0, 0.55, fract(k * 0.5) > 0.25); }\n"
"@fragment fn fs_sky(i: Sky) -> @location(0) vec4f { return vec4f(film(backdrop(normalize(i.d))), 1.0); }\n"
"fn datum(i: Out, k: f32, dx: vec2f, dy: vec2f) -> vec3f { return textureSampleGrad(data, pic_smp, i.uv, i32(k), dx, dy).rgb; }\n"
/* What a surface shows by itself, and how much of what is behind it. */
"struct Look { c: vec3f, n: vec3f, base: vec3f, pass_on: f32, edge: f32 };\n"
"fn shade(i: Out, front: bool) -> Look {\n"
"  let e = i.side / max(fwidth(i.side), vec3f(1e-9)); let edge = select(1.0, mix(0.25, 1.0, smoothstep(0.3, 1.1, min(e.x, min(e.y, e.z)))), u.more.y > 0.0 && i.glow.x >= 0.0);\n"
"  let tx = dpdx(i.uv); let ty = dpdy(i.uv); let px = dpdx(i.w); let py = dpdy(i.w);\n"
"  let away = i.w - u.eye.xyz; let d = normalize(away); let v = -d; var n = normalize(i.n); if (!front) { n = -n; }\n"
"  if (dot(n, d) > -0.01) { n = normalize(n - d * (dot(n, d) + 0.01)); }\n"
"  let floor_hit = i.glow.x < 0.0; var rough = i.mat.x; var metal = i.mat.y; var base = i.col;\n"
"  if (i.mat.z < 0.0) { base *= wood(i.w * -i.mat.z); } else if (i.mat.z > 0.0) { base *= checker((i.w - n * 1e-4) * i.mat.z); }\n"
"  if (i.layer.x >= 0.0) { base *= textureSampleGrad(pics, pic_smp, i.uv, i32(i.layer.x), tx, ty).rgb; }\n"
"  if (i.layer.z >= 0.0) { let q = datum(i, i.layer.z, tx, ty); rough *= q.y; metal *= q.z; }\n"
"  rough = max(rough, 0.03);\n"
"  if (i.layer.y >= 0.0) { let q = datum(i, i.layer.y, tx, ty) * 2.0 - 1.0; let a = cross(py, n); let b = cross(n, px);\n"
"    let t = a * tx.x + b * ty.x; let o = a * tx.y + b * ty.y; let m = min(dot(t, t), dot(o, o)); let g = sign(dot(px, a));\n"
"    if (m > 0.0) { n = normalize(normalize(t) * g * q.x - normalize(o) * g * q.y + n * max(q.z, 0.05)); } }\n"
"  let k0 = (i.glass.y - 1.0) / (i.glass.y + 1.0); let f0 = mix(vec3f(k0 * k0), base, metal); let own = 1.0 - i.glass.x; let l = u.sun.xyz; let nl = dot(n, l); let nv = max(dot(n, v), 1e-4); var c = max(i.glow.xyz, vec3f(0.0));\n"
"  if (i.layer.w >= 0.0) { c *= textureSampleGrad(pics, pic_smp, i.uv, i32(i.layer.w), tx, ty).rgb; }\n"
"  if (nl > 0.0) { let h = normalize(v + l); let nh = max(dot(n, h), 0.0); let a2 = max(rough * rough * rough * rough, 1e-6);\n"
"    let q = nh * nh * (a2 - 1.0) + 1.0; let f = f0 + (1.0 - f0) * pow(1.0 - clamp(dot(v, h), 0.0, 1.0), 5.0);\n"
"    let vis = 0.5 / (nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2));\n"
"    c += ((1.0 - f) * base * (1.0 - metal) * own / 3.14159265 + f * (a2 / (3.14159265 * q * q) * vis)) * nl * u.sun_color.rgb * lit(i.w, n); }\n"
"  let f = f0 + (1.0 - f0) * pow(1.0 - nv, 5.0); let lf = dot(f, vec3f(0.2126, 0.7152, 0.0722));\n"
"  c += glossy(normalize(reflect(d, n)), rough) * f * (1.0 - rough * 0.55) + ambient(n) * base * (1.0 - metal) * (1.0 - lf) * own;\n"
"  if (floor_hit) { c = mix(c, backdrop(d), smoothstep(0.0, 1.0, (length(away) / (2.0 * u.eye.w) - 2.0) / 7.0)); }\n"
"  return Look(c, n, base, i.glass.x * (1.0 - metal) * (1.0 - lf), edge); }\n"
"@fragment fn fs(i: Out, @builtin(front_facing) front: bool) -> @location(0) vec4f { let k = shade(i, front); return vec4f(film(k.c * k.edge), 1.0); }\n"
"@fragment fn fs_back(i: Out) -> @location(0) vec4f { return vec4f(normalize(i.n), length(i.w - u.eye.xyz)); }\n"
"fn on_screen(p: vec3f) -> vec4f { let q = u.mvp * vec4f(p, 1.0); return vec4f(q.xy / q.w * vec2f(0.5, -0.5) + 0.5, q.z / q.w, q.w); }\n"
"fn cell(uv: vec2f) -> vec2i { let s = vec2f(textureDimensions(depths)); return vec2i(clamp(uv * s, vec2f(0.0), s - 1.0)); }\n"
"fn reach(z: f32) -> f32 { return u.more.w / (z + u.more.z); }\n"
"fn outside(p: vec3f) -> bool { let c = cell(on_screen(p).xy); let q = length(p - u.eye.xyz); let e = textureLoad(entries, c, 0).w;\n"
"  return e == 0.0 || q < e || q > textureLoad(exits, c, 0).w; }\n"
/* Follow a ray over the picture of what is already drawn. */
"fn follow(o: vec3f, d: vec3f) -> vec3f { var a = 0.0; var b = u.eye.w * 0.01;\n"
"  for (var i = 0; i < 72; i++) { let q = on_screen(o + d * b);\n"
"    if (q.w <= 0.0 || any(q.xy < vec2f(0.0)) || any(q.xy > vec2f(1.0))) { break; }\n"
"    let z = textureLoad(depths, cell(q.xy), 0);\n"
"    if (z < 1.0 && q.z > z && q.w - reach(z) < (b - a) * 5.0 + u.eye.w * 0.02) { var e = a; var h = b;\n"
"      for (var j = 0; j < 7; j++) { let m = (e + h) * 0.5; let k = on_screen(o + d * m); if (k.z > textureLoad(depths, cell(k.xy), 0)) { h = m; } else { e = m; } }\n"
/* On a real hit the ray ends on the surface; otherwise it went behind. */
"      let k = on_screen(o + d * h); if (k.w - reach(textureLoad(depths, cell(k.xy), 0)) < (h - e) * 6.0 + u.eye.w * 0.004) {\n"
"        return unfilm(textureSampleLevel(behind, pic_smp, clamp(k.xy, vec2f(0.001), vec2f(0.999)), 0.0).rgb); } }\n"
"    a = b; b = b * 1.1; }\n"
"  return seen(d); }\n"
"@fragment fn fs_glass(i: Out, @builtin(front_facing) front: bool) -> @location(0) vec4f { let k = shade(i, front);\n"
"  let away = i.w - u.eye.xyz; let d = normalize(away); var tint = k.base; var o = i.w;\n"
"  var r = refract(d, k.n, select(i.glass.y, 1.0 / i.glass.y, front)); if (dot(r, r) < 0.5) { r = reflect(d, k.n); }\n"
"  if (front) { let s = i.glass.z / 48.0;\n"
/* Walk inside the part, between its near and far sides, and turn at each. */
"    for (var b = 0; b < 5; b++) { var a = s * 0.2; var e = a; var out = false;\n"
"      for (var j = 0; j < 50 && !out; j++) { e += s; out = outside(o + r * e); if (!out) { a = e; } }\n"
"      for (var j = 0; j < 6; j++) { let m = (a + e) * 0.5; if (outside(o + r * m)) { e = m; } else { a = m; } }\n"
"      o += r * a; let at = cell(on_screen(o).xy); let near = textureLoad(entries, at, 0); let far = textureLoad(exits, at, 0);\n"
"      let q = length(o - u.eye.xyz); var m = select(near.xyz, far.xyz, far.w - q < q - near.w || dot(near.xyz, r) <= 0.02);\n"
"      if (dot(m, r) <= 0.02) { m = r; } m = normalize(m);\n"
"      tint *= k.base; let x = refract(r, -m, i.glass.y); if (dot(x, x) > 0.5) { r = x; break; } r = reflect(r, m); } }\n"
"  return vec4f(film((k.c + follow(o, r) * tint * k.pass_on) * k.edge), 1.0); }\n";

static WGPUStringView sv(const char *s) { return (WGPUStringView){s, strlen(s)}; }

static void on_adapter(WGPURequestAdapterStatus status, WGPUAdapter a, WGPUStringView m, void *out, void *done) {
    (void)m;
    if (status == WGPURequestAdapterStatus_Success) *(WGPUAdapter *)out = a;
    *(int *)done = 1;
}

static void on_device(WGPURequestDeviceStatus status, WGPUDevice d, WGPUStringView m, void *out, void *done) {
    (void)m;
    if (status == WGPURequestDeviceStatus_Success) *(WGPUDevice *)out = d;
    *(int *)done = 1;
}

static void on_map(WGPUMapAsyncStatus status, WGPUStringView m, void *ok, void *done) {
    (void)m;
    *(int *)ok = status == WGPUMapAsyncStatus_Success;
    *(int *)done = 1;
}

static void mat_mul(float *out, const float *a, const float *b) {
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) {
        out[c * 4 + r] = 0;
        for (int k = 0; k < 4; k++) out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
    }
}

static void norm3(float *v) {
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0) for (int i = 0; i < 3; i++) v[i] /= l;
}

static void cross3(float *o, const float *a, const float *b) {
    o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0];
}

/* View matrix; also returns the camera basis. */
static void look_at(float *m, const float *eye, const float *target, float *right, float *up, float *back) {
    for (int i = 0; i < 3; i++) back[i] = eye[i] - target[i];
    norm3(back);
    float z[3] = {0, 0, 1}, y[3] = {0, 1, 0};
    cross3(right, fabsf(back[2]) > 0.99999f ? y : z, back);
    norm3(right);
    cross3(up, back, right);
    const float *rows[3] = {right, up, back};
    memset(m, 0, 16 * sizeof(float));
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) m[c * 4 + r] = rows[r][c];
        m[12 + r] = -(rows[r][0] * eye[0] + rows[r][1] * eye[1] + rows[r][2] * eye[2]);
    }
    m[15] = 1;
}

static void fill_uniforms(const Ctx *ctx, Uniforms *u, const float *p) {
    float view[16], proj[16] = {0}, aspect = (float)ctx->width / (float)ctx->height;
    float radius = p[P_RADIUS], t = tanf(p[P_FOV] * 0.00872664626f);
    memset(u, 0, sizeof *u);
    look_at(view, p + P_EYE, p + P_TARGET, u->right, u->up, u->back);
    float dist = 0;
    for (int i = 0; i < 3; i++) dist += (p[P_EYE + i] - p[P_CENTER + i]) * (p[P_EYE + i] - p[P_CENTER + i]);
    dist = sqrtf(dist);
    float zn = fmaxf(dist - radius * 1.5f, radius * 0.01f), zf = dist + radius * 60.0f;
    proj[0] = 1 / (t * aspect); proj[5] = 1 / t;
    proj[10] = zf / (zn - zf); proj[11] = -1; proj[14] = zf * zn / (zn - zf);
    mat_mul(u->mvp, proj, view);
    /* Orthographic light box around the scene. */
    float leye[3], a[3], b[3], c[3], lview[16], lproj[16] = {0}, e = radius * 1.6f;
    for (int i = 0; i < 3; i++) leye[i] = p[P_CENTER + i] + p[P_SUN + i] * radius * 3.0f;
    look_at(lview, leye, p + P_CENTER, a, b, c);
    lproj[0] = lproj[5] = 1 / e; lproj[10] = -1 / (6 * radius); lproj[15] = 1;
    mat_mul(u->light_mvp, lproj, lview);
    memcpy(u->eye, p + P_EYE, 12); u->eye[3] = radius;
    memcpy(u->sun, p + P_SUN, 12); u->sun[3] = 0;
    memcpy(u->sun_color, p + P_SUN_COLOR, 12); u->sun_color[3] = p[P_FLOOR];
    u->right[3] = t * aspect; u->up[3] = t; u->back[3] = wgpuTextureGetWidth(ctx->env_texture) > 1;
    u->more[0] = p[P_EXPOSURE]; u->more[1] = p[P_WIRE]; u->more[2] = proj[10]; u->more[3] = proj[14];
}

static WGPUTexture make_texture(Ctx *ctx, uint32_t w, uint32_t h, WGPUTextureFormat f, WGPUTextureUsage usage, uint32_t samples) {
    WGPUTextureDescriptor d = {0};
    d.size = (WGPUExtent3D){w, h, 1};
    d.format = f; d.usage = usage; d.dimension = WGPUTextureDimension_2D;
    d.mipLevelCount = 1; d.sampleCount = samples;
    return wgpuDeviceCreateTexture(ctx->device, &d);
}

static WGPUBindGroup bind_pipeline(Ctx *ctx, WGPURenderPipeline p, uint32_t n, int k) {
    WGPUBindGroupLayout l = wgpuRenderPipelineGetBindGroupLayout(p, 0);
    WGPUBindGroupEntry e[13] = {0};
    for (uint32_t i = 0; i < 13; i++) e[i].binding = i;
    e[0].buffer = ctx->uniforms; e[0].size = sizeof(Uniforms);
    e[1].textureView = ctx->shadow_view; e[2].sampler = ctx->shadow_sampler;
    e[3].textureView = ctx->color_view; e[4].sampler = ctx->color_sampler;
    e[5].textureView = ctx->data_view; e[6].textureView = ctx->tint_view; e[7].textureView = ctx->env_view;
    e[8].textureView = ctx->behind_view[k]; e[9].textureView = ctx->back_view; e[10].textureView = ctx->scene_depth_view; e[11].textureView = ctx->near_view; e[12].textureView = ctx->tints_view;
    /* The entries a pipeline uses come first, but for the last one. */
    if (n == 8) { e[8] = e[12]; n = 9; }
    WGPUBindGroupDescriptor d = {0};
    d.layout = l; d.entryCount = n; d.entries = e;
    WGPUBindGroup g = wgpuDeviceCreateBindGroup(ctx->device, &d);
    wgpuBindGroupLayoutRelease(l);
    return g;
}

static void bind_scene(Ctx *ctx) {
    if (ctx->group) wgpuBindGroupRelease(ctx->group);
    ctx->group = bind_pipeline(ctx, ctx->pipeline, 8, 0);
    if (ctx->sky_group) wgpuBindGroupRelease(ctx->sky_group);
    WGPUBindGroupLayout l = wgpuRenderPipelineGetBindGroupLayout(ctx->sky, 0);
    WGPUBindGroupEntry e[2] = {0};
    e[0].buffer = ctx->uniforms; e[0].size = sizeof(Uniforms);
    e[1].binding = 7; e[1].textureView = ctx->env_view;
    WGPUBindGroupDescriptor d = {0};
    d.layout = l; d.entryCount = 2; d.entries = e;
    ctx->sky_group = wgpuDeviceCreateBindGroup(ctx->device, &d);
    wgpuBindGroupLayoutRelease(l);
    for (int k = 0; k < 2 && ctx->glass_count; k++) {
        if (ctx->glass_group[k]) wgpuBindGroupRelease(ctx->glass_group[k]);
        ctx->glass_group[k] = bind_pipeline(ctx, ctx->glass_pipeline, 13, k);
    }
}

static float to_light(uint8_t v) { float c = v / 255.0f; return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
static uint8_t from_light(float c) { return (uint8_t)((c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f) * 255.0f + 0.5f); }

/* Square RGBA pictures of `size` pixels, one after another. Byte n of `colors`
   tells that picture n holds sRGB colors rather than plain numbers; the same
   texture is bound through one view for each reading. */
int32_t sculta_wgpu_set_images(uint64_t ptr, uint32_t size, const uint8_t *colors, size_t count, const uint8_t *px, size_t len) {
    Ctx *ctx = (Ctx *)(uintptr_t)ptr;
    size_t one = (size_t)size * size * 4;
    if (!ctx || !size || size > ctx->limits.maxTextureDimension2D || !len || len % one || len / one != count || count > ctx->limits.maxTextureArrayLayers) return -1;
    uint32_t layers = (uint32_t)(len / one), levels = 1;
    for (uint32_t w = size; w > 1; w /= 2) levels++;
    WGPUTextureDescriptor d = {0};
    d.size = (WGPUExtent3D){size, size, layers};
    d.format = WGPUTextureFormat_RGBA8Unorm;
    static const WGPUTextureFormat srgb = WGPUTextureFormat_RGBA8UnormSrgb;
    d.viewFormatCount = 1; d.viewFormats = &srgb;
    d.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    d.dimension = WGPUTextureDimension_2D; d.mipLevelCount = levels; d.sampleCount = 1;
    WGPUTexture tex = wgpuDeviceCreateTexture(ctx->device, &d);
    uint8_t *tmp = (uint8_t *)malloc(one);
    if (!tex || !tmp) { free(tmp); if (tex) wgpuTextureRelease(tex); return -1; }
    float light[256];
    for (int i = 0; i < 256; i++) light[i] = to_light((uint8_t)i);
    for (uint32_t l = 0; l < layers; l++) {
        uint32_t w = size;
        int color = colors[l];
        memcpy(tmp, px + l * one, one);
        for (uint32_t m = 0; m < levels; m++) {
            WGPUTexelCopyTextureInfo dst = {0};
            dst.texture = tex; dst.mipLevel = m; dst.origin.z = l;
            WGPUTexelCopyBufferLayout lay = {0};
            lay.bytesPerRow = w * 4; lay.rowsPerImage = w;
            WGPUExtent3D ext = {w, w, 1};
            wgpuQueueWriteTexture(ctx->queue, &dst, tmp, (size_t)w * w * 4, &lay, &ext);
            /* Halve in place: each write lands before unread input. */
            for (uint32_t y = 0; y + 1 < w; y += 2) for (uint32_t x = 0; x + 1 < w; x += 2) for (int c = 0; c < 4; c++) {
                const uint8_t *s = tmp + ((size_t)y * w + x) * 4 + c;
                tmp[((size_t)(y / 2) * (w / 2) + x / 2) * 4 + c] = color
                    ? from_light((light[s[0]] + light[s[4]] + light[s[w * 4]] + light[s[w * 4 + 4]]) / 4)
                    : (uint8_t)((s[0] + s[4] + s[w * 4] + s[w * 4 + 4] + 2) / 4);
            }
            w /= 2;
        }
    }
    free(tmp);
    if (ctx->color_view) wgpuTextureViewRelease(ctx->color_view);
    if (ctx->data_view) wgpuTextureViewRelease(ctx->data_view);
    if (ctx->color_texture) wgpuTextureRelease(ctx->color_texture);
    ctx->color_texture = tex;
    WGPUTextureViewDescriptor vd = {0};
    vd.format = d.format; vd.dimension = WGPUTextureViewDimension_2DArray;
    vd.mipLevelCount = levels; vd.arrayLayerCount = layers; vd.aspect = WGPUTextureAspect_All;
    ctx->data_view = wgpuTextureCreateView(tex, &vd);
    vd.format = srgb;
    ctx->color_view = wgpuTextureCreateView(tex, &vd);
    if (!ctx->color_view || !ctx->data_view) return -1;
    bind_scene(ctx);
    return 0;
}

static int set_env(Ctx *ctx, uint32_t w, uint32_t h, const float *px) {
    WGPUTextureDescriptor d = {0};
    d.size = (WGPUExtent3D){w, h, 1}; d.format = WGPUTextureFormat_RGBA32Float;
    d.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    d.dimension = WGPUTextureDimension_2D; d.mipLevelCount = d.sampleCount = 1;
    WGPUTexture tex = wgpuDeviceCreateTexture(ctx->device, &d);
    if (!tex) return -1;
    WGPUTexelCopyTextureInfo dst = {0};
    dst.texture = tex;
    WGPUTexelCopyBufferLayout lay = {0};
    lay.bytesPerRow = w * 16; lay.rowsPerImage = h;
    wgpuQueueWriteTexture(ctx->queue, &dst, px, (size_t)w * h * 16, &lay, &d.size);
    if (ctx->env_view) wgpuTextureViewRelease(ctx->env_view);
    if (ctx->env_texture) wgpuTextureRelease(ctx->env_texture);
    ctx->env_texture = tex; ctx->env_view = wgpuTextureCreateView(tex, NULL);
    return ctx->env_view ? 0 : -1;
}

/* Surroundings as four floats per pixel, sky at the top, and below them 17
   rows of light by direction, see Environment.light in render.blood. */
int32_t sculta_wgpu_set_env(uint64_t ptr, uint32_t w, uint32_t h, const float *px, size_t n) {
    Ctx *ctx = (Ctx *)(uintptr_t)ptr;
    if (!ctx || w < 32 || h < 18 || n != (size_t)w * h * 4 || w > ctx->limits.maxTextureDimension2D || h > ctx->limits.maxTextureDimension2D) return -1;
    if (set_env(ctx, w, h, px) != 0) return -1;
    bind_scene(ctx);
    return 0;
}

/* See-through parts, stored after the solid triangles: number of
   vertices in each, and three floats of center. */
int32_t sculta_wgpu_set_glass(uint64_t ptr, const uint32_t *counts, size_t n, const float *centers, size_t floats) {
    Ctx *ctx = (Ctx *)(uintptr_t)ptr;
    if (!ctx || !n || floats != n * 3 || ctx->glass) return -1;
    uint64_t all = 0;
    for (size_t i = 0; i < n; i++) all += counts[i];
    if (all > ctx->vertex_count || !(ctx->glass = (Glass *)calloc(n, sizeof(Glass)))) return -1;
    ctx->glass_count = (uint32_t)n;
    uint32_t at = ctx->solid_count = ctx->vertex_count - (uint32_t)all;
    for (size_t i = 0; i < n; i++) {
        ctx->glass[i].first = at; ctx->glass[i].count = counts[i]; at += counts[i];
        memcpy(ctx->glass[i].center, centers + i * 3, 12);
    }
    WGPUTextureUsage both = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    for (int k = 0; k < 2; k++) {
        ctx->behind_texture[k] = make_texture(ctx, ctx->width, ctx->height, ctx->format, both, 1);
        if (!ctx->behind_texture[k]) return -1;
        ctx->behind_view[k] = wgpuTextureCreateView(ctx->behind_texture[k], NULL);
    }
    ctx->back_texture = make_texture(ctx, ctx->width, ctx->height, WGPUTextureFormat_RGBA32Float, both, 1);
    ctx->near_texture = make_texture(ctx, ctx->width, ctx->height, WGPUTextureFormat_RGBA32Float, both, 1);
    ctx->back_depth_texture = make_texture(ctx, ctx->width, ctx->height, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment, 1);
    ctx->scene_depth_texture = make_texture(ctx, ctx->width, ctx->height, WGPUTextureFormat_Depth32Float, both, 1);
    if (!ctx->back_texture || !ctx->near_texture || !ctx->back_depth_texture || !ctx->scene_depth_texture) return -1;
    ctx->back_view = wgpuTextureCreateView(ctx->back_texture, NULL);
    ctx->near_view = wgpuTextureCreateView(ctx->near_texture, NULL);
    ctx->back_depth_view = wgpuTextureCreateView(ctx->back_depth_texture, NULL);
    ctx->scene_depth_view = wgpuTextureCreateView(ctx->scene_depth_texture, NULL);
    bind_scene(ctx);
    return 0;
}

/* `screen` 1 draws the antialiased picture, 0 a plain texture without the
   `hide` faces. */
static WGPURenderPipeline make_pipeline(Ctx *ctx, WGPUShaderModule sh, const char *vs, const char *fs, int vertices, int screen, WGPUCullMode hide, int bias) {
    static const struct { WGPUVertexFormat f; uint64_t o; } layout[8] = {
        {WGPUVertexFormat_Float32x3, 0}, {WGPUVertexFormat_Float32x3, 12}, {WGPUVertexFormat_Float32x3, 24},
        {WGPUVertexFormat_Float32x3, 36}, {WGPUVertexFormat_Float32x4, 48},
        {WGPUVertexFormat_Float32x2, 64}, {WGPUVertexFormat_Float32x4, 72}, {WGPUVertexFormat_Float32x3, 88}};
    WGPUVertexAttribute at[8] = {0};
    for (uint32_t i = 0; i < 8; i++) { at[i].format = layout[i].f; at[i].offset = layout[i].o; at[i].shaderLocation = i; }
    WGPUVertexBufferLayout vb = {0};
    vb.arrayStride = sizeof(Vertex); vb.stepMode = WGPUVertexStepMode_Vertex; vb.attributeCount = 8; vb.attributes = at;
    WGPUColorTargetState target = {0};
    target.format = screen ? ctx->format : WGPUTextureFormat_RGBA32Float; target.writeMask = WGPUColorWriteMask_All;
    WGPUFragmentState frag = {0};
    WGPUDepthStencilState ds = {0};
    ds.format = WGPUTextureFormat_Depth32Float;
    ds.depthWriteEnabled = vertices ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    ds.depthCompare = vertices ? WGPUCompareFunction_Less : WGPUCompareFunction_Always;
    WGPURenderPipelineDescriptor d = {0};
    d.vertex.module = sh; d.vertex.entryPoint = sv(vs);
    if (vertices) { d.vertex.bufferCount = 1; d.vertex.buffers = &vb; }
    if (fs) {
        frag.module = sh; frag.entryPoint = sv(fs); frag.targetCount = 1; frag.targets = &target;
        d.fragment = &frag;
    }
    if (bias) { ds.depthBias = 2; ds.depthBiasSlopeScale = 2.0f; }
    d.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    d.primitive.frontFace = WGPUFrontFace_CCW;
    d.primitive.cullMode = hide;
    d.multisample.count = screen ? SAMPLES : 1; d.multisample.mask = 0xFFFFFFFF;
    d.depthStencil = &ds;
    return wgpuDeviceCreateRenderPipeline(ctx->device, &d);
}

void sculta_wgpu_shutdown(uint64_t ptr) {
    Ctx *c = (Ctx *)(uintptr_t)ptr;
    if (!c) return;
#define FREE(kind, x) do { if (x) wgpu##kind##Release(x); } while (0)
    FREE(BindGroup, c->depth_group); FREE(BindGroup, c->back_group); FREE(BindGroup, c->near_group); FREE(BindGroup, c->tint_group); FREE(RenderPipeline, c->tint_pipeline); FREE(RenderPipeline, c->near_pipeline); FREE(RenderPipeline, c->glass_pipeline); FREE(RenderPipeline, c->depth_pipeline); FREE(RenderPipeline, c->back_pipeline);
    for (int k = 0; k < 2; k++) { FREE(BindGroup, c->glass_group[k]); FREE(TextureView, c->behind_view[k]); FREE(Texture, c->behind_texture[k]); }
    FREE(TextureView, c->tint_view); FREE(TextureView, c->tints_view); FREE(TextureView, c->env_view); FREE(TextureView, c->back_view); FREE(TextureView, c->near_view); FREE(TextureView, c->back_depth_view); FREE(TextureView, c->scene_depth_view);
    FREE(Texture, c->tint_texture); FREE(Texture, c->tints_texture); FREE(Texture, c->env_texture); FREE(Texture, c->back_texture); FREE(Texture, c->near_texture); FREE(Texture, c->back_depth_texture); FREE(Texture, c->scene_depth_texture);
    free(c->glass);
    FREE(BindGroup, c->group); FREE(BindGroup, c->sky_group); FREE(BindGroup, c->shadow_group);
    FREE(RenderPipeline, c->pipeline); FREE(RenderPipeline, c->sky); FREE(RenderPipeline, c->shadow_pipeline);
    FREE(TextureView, c->shadow_view); FREE(TextureView, c->color_view); FREE(TextureView, c->data_view); FREE(TextureView, c->depth_view); FREE(TextureView, c->msaa_view);
    FREE(Texture, c->shadow_texture); FREE(Texture, c->color_texture); FREE(Texture, c->depth_texture); FREE(Texture, c->msaa_texture); FREE(Texture, c->capture_texture);
    FREE(Sampler, c->shadow_sampler); FREE(Sampler, c->color_sampler);
    FREE(Buffer, c->vertices); FREE(Buffer, c->uniforms);
    FREE(Queue, c->queue); FREE(Device, c->device); FREE(Adapter, c->adapter); FREE(Surface, c->surface); FREE(Instance, c->instance);
#undef FREE
    if (c->metal) SDL_Metal_DestroyView(c->metal);
    free(c);
}

/* window 0 renders off screen. Returns 0 on failure. */
uint64_t sculta_wgpu_init(uint64_t window, uint32_t width, uint32_t height, const float *verts, size_t floats) {
    Ctx *ctx = (Ctx *)calloc(1, sizeof(Ctx));
    if (!ctx) return 0;
    uint64_t self = (uint64_t)(uintptr_t)ctx;
    ctx->width = width; ctx->height = height;
    ctx->instance = wgpuCreateInstance(NULL);
    if (!ctx->instance) goto fail;
    if (window) {
        SDL_Window *win = (SDL_Window *)(uintptr_t)window;
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(win, &pw, &ph);
        if (pw > 0 && ph > 0) { ctx->width = (uint32_t)pw; ctx->height = (uint32_t)ph; }
        WGPUSurfaceDescriptor sd = {0};
#if defined(__APPLE__)
        ctx->metal = SDL_Metal_CreateView(win);
        WGPUSurfaceSourceMetalLayer src = {0};
        src.chain.sType = WGPUSType_SurfaceSourceMetalLayer;
        src.layer = ctx->metal ? SDL_Metal_GetLayer(ctx->metal) : NULL;
        if (!src.layer) goto fail;
        sd.nextInChain = &src.chain;
#else
        SDL_PropertiesID props = SDL_GetWindowProperties(win);
#if defined(_WIN32)
        WGPUSurfaceSourceWindowsHWND src = {0};
        src.chain.sType = WGPUSType_SurfaceSourceWindowsHWND;
        src.hinstance = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER, NULL);
        src.hwnd = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
        if (!src.hwnd) goto fail;
        sd.nextInChain = &src.chain;
#else
        WGPUSurfaceSourceWaylandSurface way = {0};
        way.chain.sType = WGPUSType_SurfaceSourceWaylandSurface;
        way.display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, NULL);
        way.surface = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);
        WGPUSurfaceSourceXlibWindow x11 = {0};
        x11.chain.sType = WGPUSType_SurfaceSourceXlibWindow;
        x11.display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
        x11.window = (uint64_t)SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        if (way.display && way.surface) sd.nextInChain = &way.chain;
        else if (x11.display && x11.window) sd.nextInChain = &x11.chain;
        else goto fail;
#endif
#endif
        ctx->surface = wgpuInstanceCreateSurface(ctx->instance, &sd);
        if (!ctx->surface) goto fail;
    }
    {
        int done = 0;
        WGPURequestAdapterOptions opts = {0};
        opts.compatibleSurface = ctx->surface;
        WGPURequestAdapterCallbackInfo cb = {0};
        cb.mode = WGPUCallbackMode_AllowProcessEvents; cb.callback = on_adapter; cb.userdata1 = &ctx->adapter; cb.userdata2 = &done;
        wgpuInstanceRequestAdapter(ctx->instance, &opts, cb);
        for (int i = 0; i < 5000 && !done; i++) { wgpuInstanceProcessEvents(ctx->instance); if (!done) pause_ms(1); }
        if (!ctx->adapter) goto fail;
        done = 0;
        WGPURequestDeviceCallbackInfo dcb = {0};
        dcb.mode = WGPUCallbackMode_AllowProcessEvents; dcb.callback = on_device; dcb.userdata1 = &ctx->device; dcb.userdata2 = &done;
        /* Ask for all the card offers: the defaults stop at 256 MB of triangles. */
        WGPUDeviceDescriptor dd = {0};
        if (wgpuAdapterGetLimits(ctx->adapter, &ctx->limits) != WGPUStatus_Success) goto fail;
        dd.requiredLimits = &ctx->limits;
        wgpuAdapterRequestDevice(ctx->adapter, &dd, dcb);
        for (int i = 0; i < 5000 && !done; i++) { wgpuInstanceProcessEvents(ctx->instance); if (!done) pause_ms(1); }
        if (!ctx->device) goto fail;
    }
    ctx->queue = wgpuDeviceGetQueue(ctx->device);
    if (ctx->width > ctx->limits.maxTextureDimension2D || ctx->height > ctx->limits.maxTextureDimension2D || (uint64_t)floats * 4 > ctx->limits.maxBufferSize) goto fail;
    ctx->format = WGPUTextureFormat_BGRA8Unorm;
    if (ctx->surface) {
        WGPUSurfaceConfiguration c = {0};
        c.device = ctx->device; c.format = ctx->format; c.usage = WGPUTextureUsage_RenderAttachment;
        c.width = ctx->width; c.height = ctx->height;
        /* Pick a format of the window that keeps the bytes as written. */
        WGPUSurfaceCapabilities caps = {0};
        wgpuSurfaceGetCapabilities(ctx->surface, ctx->adapter, &caps);
        for (size_t i = 0; i < caps.formatCount; i++) {
            if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm) { ctx->format = caps.formats[i]; break; }
            if (caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) ctx->format = caps.formats[i];
        }
        wgpuSurfaceCapabilitiesFreeMembers(caps);
        c.format = ctx->format;
        c.presentMode = WGPUPresentMode_Fifo; c.alphaMode = WGPUCompositeAlphaMode_Auto;
        wgpuSurfaceConfigure(ctx->surface, &c);
    } else {
        ctx->capture_texture = make_texture(ctx, width, height, ctx->format, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc, 1);
        if (!ctx->capture_texture) goto fail;
    }
    ctx->vertex_count = ctx->solid_count = (uint32_t)(floats / 25);
    {
        WGPUBufferDescriptor b = {0};
        b.size = (uint64_t)ctx->vertex_count * sizeof(Vertex);
        b.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
        ctx->vertices = wgpuDeviceCreateBuffer(ctx->device, &b);
        if (!ctx->vertices) goto fail;
        wgpuQueueWriteBuffer(ctx->queue, ctx->vertices, 0, verts, b.size);
        b.size = sizeof(Uniforms); b.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
        ctx->uniforms = wgpuDeviceCreateBuffer(ctx->device, &b);
    }
    ctx->depth_texture = make_texture(ctx, ctx->width, ctx->height, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment, SAMPLES);
    ctx->msaa_texture = make_texture(ctx, ctx->width, ctx->height, ctx->format, WGPUTextureUsage_RenderAttachment, SAMPLES);
    ctx->shadow_texture = make_texture(ctx, SHADOW_SIZE, SHADOW_SIZE, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1);
    ctx->tint_texture = make_texture(ctx, SHADOW_SIZE, SHADOW_SIZE, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1);
    ctx->tints_texture = make_texture(ctx, SHADOW_SIZE, SHADOW_SIZE, WGPUTextureFormat_RGBA32Float, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1);
    if (!ctx->tints_texture || !ctx->depth_texture || !ctx->msaa_texture || !ctx->shadow_texture || !ctx->tint_texture) goto fail;
    ctx->depth_view = wgpuTextureCreateView(ctx->depth_texture, NULL);
    ctx->msaa_view = wgpuTextureCreateView(ctx->msaa_texture, NULL);
    ctx->shadow_view = wgpuTextureCreateView(ctx->shadow_texture, NULL);
    ctx->tints_view = wgpuTextureCreateView(ctx->tints_texture, NULL);
    ctx->tint_view = wgpuTextureCreateView(ctx->tint_texture, NULL);
    {
        WGPUSamplerDescriptor s = {0};
        s.addressModeU = s.addressModeV = s.addressModeW = WGPUAddressMode_ClampToEdge;
        s.magFilter = s.minFilter = WGPUFilterMode_Linear; s.mipmapFilter = WGPUMipmapFilterMode_Linear; s.lodMaxClamp = 32;
        s.compare = WGPUCompareFunction_LessEqual; s.maxAnisotropy = 1;
        ctx->shadow_sampler = wgpuDeviceCreateSampler(ctx->device, &s);
        s.compare = WGPUCompareFunction_Undefined;
        s.addressModeU = s.addressModeV = WGPUAddressMode_Repeat;
        s.maxAnisotropy = 8;
        ctx->color_sampler = wgpuDeviceCreateSampler(ctx->device, &s);
        WGPUShaderSourceWGSL w = {0};
        w.chain.sType = WGPUSType_ShaderSourceWGSL; w.code = sv(WGSL);
        WGPUShaderModuleDescriptor md = {0};
        md.nextInChain = (WGPUChainedStruct *)&w;
        WGPUShaderModule sh = wgpuDeviceCreateShaderModule(ctx->device, &md);
        if (!sh) goto fail;
        ctx->pipeline = make_pipeline(ctx, sh, "vs", "fs", 1, 1, WGPUCullMode_None, 0);
        ctx->glass_pipeline = make_pipeline(ctx, sh, "vs", "fs_glass", 1, 1, WGPUCullMode_None, 0);
        ctx->back_pipeline = make_pipeline(ctx, sh, "vs", "fs_back", 1, 0, WGPUCullMode_Front, 0);
        ctx->tint_pipeline = make_pipeline(ctx, sh, "vs_tint", "fs_tint", 1, 0, WGPUCullMode_None, 1);
        ctx->near_pipeline = make_pipeline(ctx, sh, "vs", "fs_back", 1, 0, WGPUCullMode_Back, 0);
        ctx->sky = make_pipeline(ctx, sh, "vs_sky", "fs_sky", 0, 1, WGPUCullMode_None, 0);
        ctx->shadow_pipeline = make_pipeline(ctx, sh, "vs_shadow", NULL, 1, 0, WGPUCullMode_None, 1);
        ctx->depth_pipeline = make_pipeline(ctx, sh, "vs_depth", NULL, 1, 0, WGPUCullMode_None, 0);
        wgpuShaderModuleRelease(sh);
    }
    if (!ctx->pipeline || !ctx->sky || !ctx->shadow_pipeline || !ctx->glass_pipeline || !ctx->back_pipeline || !ctx->near_pipeline || !ctx->tint_pipeline || !ctx->depth_pipeline) goto fail;
    {
        const uint8_t white[4] = {255, 255, 255, 255}, color = 1;
        const float dark[4] = {0};
        if (set_env(ctx, 1, 1, dark) != 0 || sculta_wgpu_set_images(self, 1, &color, 1, white, 4) != 0) goto fail;
    }
    ctx->shadow_group = bind_pipeline(ctx, ctx->shadow_pipeline, 1, 0);
    ctx->depth_group = bind_pipeline(ctx, ctx->depth_pipeline, 1, 0);
    ctx->back_group = bind_pipeline(ctx, ctx->back_pipeline, 1, 0);
    ctx->tint_group = bind_pipeline(ctx, ctx->tint_pipeline, 1, 0);
    ctx->near_group = bind_pipeline(ctx, ctx->near_pipeline, 1, 0);
    return self;
fail:
    sculta_wgpu_shutdown(self);
    return 0;
}

static int farther(const void *a, const void *b) {
    float x = ((const Glass *)a)->away, y = ((const Glass *)b)->away;
    return (x < y) - (x > y);
}

/* One pass over a depth picture, with an optional color picture. */
static WGPURenderPassEncoder begin(WGPUCommandEncoder enc, WGPUTextureView depth_view, WGPURenderPassColorAttachment *color, int keep) {
    WGPURenderPassDepthStencilAttachment depth = {0};
    depth.view = depth_view; depth.depthStoreOp = WGPUStoreOp_Store; depth.depthClearValue = 1;
    depth.depthLoadOp = keep ? WGPULoadOp_Load : WGPULoadOp_Clear;
    WGPURenderPassDescriptor rp = {0};
    rp.depthStencilAttachment = &depth;
    if (color) { color->depthSlice = WGPU_DEPTH_SLICE_UNDEFINED; color->storeOp = WGPUStoreOp_Store; color->loadOp = keep ? WGPULoadOp_Load : WGPULoadOp_Clear; rp.colorAttachmentCount = 1; rp.colorAttachments = color; }
    return wgpuCommandEncoderBeginRenderPass(enc, &rp);
}

static void draw(Ctx *ctx, WGPURenderPassEncoder pass, WGPURenderPipeline p, WGPUBindGroup g, uint32_t first, uint32_t count) {
    wgpuRenderPassEncoderSetPipeline(pass, p);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, g, 0, NULL);
    if (p != ctx->sky) wgpuRenderPassEncoderSetVertexBuffer(pass, 0, ctx->vertices, 0, (uint64_t)ctx->vertex_count * sizeof(Vertex));
    if (count) wgpuRenderPassEncoderDraw(pass, count, 1, first, 0);
}

static void end(WGPURenderPassEncoder pass) { wgpuRenderPassEncoderEnd(pass); wgpuRenderPassEncoderRelease(pass); }

int32_t sculta_wgpu_render_frame(uint64_t ptr, const float *params, size_t n) {
    Ctx *ctx = (Ctx *)(uintptr_t)ptr;
    if (!ctx || n < P_COUNT) return -1;
    Uniforms u;
    fill_uniforms(ctx, &u, params);
    wgpuQueueWriteBuffer(ctx->queue, ctx->uniforms, 0, &u, sizeof u);
    if (!ctx->sky_group) return -1;
    WGPUTexture target = ctx->capture_texture;
    if (ctx->surface) {
        WGPUSurfaceTexture st = {0};
        wgpuSurfaceGetCurrentTexture(ctx->surface, &st);
        if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal && st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) return -2;
        target = st.texture;
    }
    WGPUTextureView view = wgpuTextureCreateView(target, NULL);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(ctx->device, NULL);
    uint32_t solid = ctx->solid_count, rest = ctx->vertex_count - solid;

    WGPURenderPassEncoder pass = begin(enc, ctx->shadow_view, NULL, 0);
    draw(ctx, pass, ctx->shadow_pipeline, ctx->shadow_group, 0, solid);
    end(pass);
    WGPURenderPassColorAttachment tints = {0};
    tints.view = ctx->tints_view;
    pass = begin(enc, ctx->tint_view, &tints, 0);
    draw(ctx, pass, ctx->tint_pipeline, ctx->tint_group, solid, rest);
    end(pass);

    /* Glass is drawn from the farthest part to the nearest. Each layer sees
       the picture of all that was drawn before it. */
    uint32_t parts = ctx->glass_count, layers = parts < GLASS_LAYERS ? parts : GLASS_LAYERS;
    WGPURenderPassColorAttachment color = {0};
    color.view = ctx->msaa_view; color.resolveTarget = layers ? ctx->behind_view[0] : view;
    color.clearValue = (WGPUColor){0, 0, 0, params[P_CLEAR] > 0 ? 0 : 1};
    pass = begin(enc, ctx->depth_view, &color, 0);
    if (params[P_CLEAR] <= 0) draw(ctx, pass, ctx->sky, ctx->sky_group, 0, 3);
    draw(ctx, pass, ctx->pipeline, ctx->group, 0, solid);
    end(pass);
    if (layers) {
        pass = begin(enc, ctx->scene_depth_view, NULL, 0);
        draw(ctx, pass, ctx->depth_pipeline, ctx->depth_group, 0, solid);
        end(pass);
        for (uint32_t i = 0; i < parts; i++) {
            float s = 0;
            for (int k = 0; k < 3; k++) s += (ctx->glass[i].center[k] - params[P_EYE + k]) * (ctx->glass[i].center[k] - params[P_EYE + k]);
            ctx->glass[i].away = s;
        }
        qsort(ctx->glass, parts, sizeof(Glass), farther);
    }
    for (uint32_t l = 0; l < layers; l++) {
        uint32_t from = (uint32_t)((uint64_t)l * parts / layers), to = (uint32_t)((uint64_t)(l + 1) * parts / layers);
        for (int k = 0; k < 2; k++) {
            WGPURenderPassColorAttachment side = {0};
            side.view = k ? ctx->near_view : ctx->back_view;
            pass = begin(enc, ctx->back_depth_view, &side, 0);
            for (uint32_t i = from; i < to; i++) draw(ctx, pass, k ? ctx->near_pipeline : ctx->back_pipeline, k ? ctx->near_group : ctx->back_group, ctx->glass[i].first, ctx->glass[i].count);
            end(pass);
        }
        color.resolveTarget = l + 1 < layers ? ctx->behind_view[(l + 1) % 2] : view;
        pass = begin(enc, ctx->depth_view, &color, 1);
        for (uint32_t i = from; i < to; i++) draw(ctx, pass, ctx->glass_pipeline, ctx->glass_group[l % 2], ctx->glass[i].first, ctx->glass[i].count);
        end(pass);
    }

    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(ctx->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    wgpuTextureViewRelease(view);
    if (ctx->surface) { wgpuSurfacePresent(ctx->surface); wgpuTextureRelease(target); }
    return 0;
}

/* Renders one frame off screen into RGBA bytes (width * height * 4). */
int32_t sculta_wgpu_capture(uint64_t ptr, const float *params, size_t n, uint8_t *out, size_t out_len) {
    Ctx *ctx = (Ctx *)(uintptr_t)ptr;
    if (!ctx || !ctx->capture_texture || out_len != (size_t)ctx->width * ctx->height * 4) return -1;
    if (sculta_wgpu_render_frame(ptr, params, n) != 0) return -2;
    uint32_t row = (ctx->width * 4 + 255) / 256 * 256;
    WGPUBufferDescriptor bd = {0};
    bd.size = (uint64_t)row * ctx->height; bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    WGPUBuffer buf = wgpuDeviceCreateBuffer(ctx->device, &bd);
    if (!buf) return -3;
    WGPUTexelCopyTextureInfo src = {0};
    src.texture = ctx->capture_texture; src.aspect = WGPUTextureAspect_All;
    WGPUTexelCopyBufferInfo dst = {0};
    dst.buffer = buf; dst.layout.bytesPerRow = row; dst.layout.rowsPerImage = ctx->height;
    WGPUExtent3D size = {ctx->width, ctx->height, 1};
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(ctx->device, NULL);
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &size);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(ctx->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    int ok = 0, done = 0;
    WGPUBufferMapCallbackInfo cb = {0};
    cb.mode = WGPUCallbackMode_AllowProcessEvents; cb.callback = on_map; cb.userdata1 = &ok; cb.userdata2 = &done;
    wgpuBufferMapAsync(buf, WGPUMapMode_Read, 0, bd.size, cb);
    for (int i = 0; i < 10000 && !done; i++) { wgpuInstanceProcessEvents(ctx->instance); if (!done) pause_ms(1); }
    const uint8_t *px = ok ? (const uint8_t *)wgpuBufferGetConstMappedRange(buf, 0, bd.size) : NULL;
    if (px) {
        for (uint32_t y = 0; y < ctx->height; y++) for (uint32_t x = 0; x < ctx->width; x++) {
            const uint8_t *s = px + (size_t)y * row + x * 4;
            uint8_t *d = out + ((size_t)y * ctx->width + x) * 4;
            /* Edges over nothing were mixed with black. */
            for (int c = 0; c < 3; c++) { uint32_t v = s[3] ? (s[2 - c] * 255u + s[3] / 2) / s[3] : 0; d[c] = v > 255 ? 255 : (uint8_t)v; }
            d[3] = s[3];
        }
        wgpuBufferUnmap(buf);
    }
    wgpuBufferRelease(buf);
    return px ? 0 : -4;
}
