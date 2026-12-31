#include "webgpu/webgpu.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SAMPLES 4
#define SHADOW_SIZE 2048

/* 22 floats: position, normal, linear color, roughness, metallic, pattern
   scale (> 0 checker, < 0 wood), emission (red -1 marks the floor), alpha,
   texture coordinate (v down), and the layers of the color, normal,
   roughness and emission pictures (-1 for none). */
typedef struct { float v[22]; } Vertex;

/* Scene parameters from Blood, see gpu.blood. */
enum { P_EYE = 0, P_TARGET = 3, P_FOV = 6, P_SUN = 7, P_SUN_COLOR = 10, P_CENTER = 13, P_RADIUS = 16, P_FLOOR = 17, P_COUNT = 18 };

typedef struct {
    float mvp[16];
    float light_mvp[16];
    float eye[4];     /* w: scene radius */
    float sun[4];     /* w: unused */
    float sun_color[4]; /* w: floor visible */
    float right[4];   /* w: tan(fov/2) * aspect */
    float up[4];      /* w: tan(fov/2) */
    float back[4];
} Uniforms;

typedef struct {
    WGPUInstance instance;
    SDL_MetalView metal;
    WGPUSurface surface;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPUTextureFormat format;
    WGPURenderPipeline pipeline, sky, shadow_pipeline;
    WGPUBindGroup group, sky_group, shadow_group;
    WGPUTexture shadow_texture, color_texture, depth_texture, msaa_texture, capture_texture;
    WGPUTextureView shadow_view, color_view, data_view, depth_view, msaa_view;
    WGPUSampler shadow_sampler, color_sampler;
    WGPUBuffer vertices, uniforms;
    uint32_t vertex_count, width, height;
} Ctx;

/* The lighting mirrors core/src/render.blood (preview) and shading.blood. */
static const char *WGSL =
"struct U { mvp: mat4x4f, light_mvp: mat4x4f, eye: vec4f, sun: vec4f, sun_color: vec4f, right: vec4f, up: vec4f, back: vec4f };\n"
"@group(0) @binding(0) var<uniform> u: U;\n"
"@group(0) @binding(1) var shadow_tex: texture_depth_2d;\n"
"@group(0) @binding(2) var shadow_smp: sampler_comparison;\n"
"@group(0) @binding(3) var pics: texture_2d_array<f32>;\n"
"@group(0) @binding(4) var pic_smp: sampler;\n"
"@group(0) @binding(5) var data: texture_2d_array<f32>;\n"
"struct In { @location(0) pos: vec3f, @location(1) nor: vec3f, @location(2) col: vec3f, @location(3) mat: vec3f, @location(4) glow: vec4f, @location(5) uv: vec2f, @location(6) layer: vec4f };\n"
"struct Out { @builtin(position) p: vec4f, @location(0) w: vec3f, @location(1) n: vec3f, @location(2) col: vec3f, @location(3) mat: vec3f, @location(4) glow: vec4f, @location(5) uv: vec2f, @location(6) @interpolate(flat) layer: vec4f };\n"
"@vertex fn vs(i: In) -> Out { return Out(u.mvp * vec4f(i.pos, 1.0), i.pos, i.nor, i.col, i.mat, i.glow, i.uv, i.layer); }\n"
"@vertex fn vs_shadow(i: In) -> @builtin(position) vec4f { return u.light_mvp * vec4f(i.pos, 1.0); }\n"
"struct Sky { @builtin(position) p: vec4f, @location(0) d: vec3f };\n"
"@vertex fn vs_sky(@builtin(vertex_index) i: u32) -> Sky {\n"
"  let q = vec2f(f32((i << 1u) & 2u), f32(i & 2u)) * 2.0 - 1.0;\n"
"  return Sky(vec4f(q, 1.0, 1.0), u.right.xyz * q.x * u.right.w + u.up.xyz * q.y * u.up.w - u.back.xyz); }\n"
"fn soft_box(d: vec3f, c: vec3f, size: f32, blur: f32) -> f32 { return smoothstep(0.0, 1.0, (dot(d, normalize(c)) - (1.0 - size)) / blur); }\n"
"fn env(d: vec3f) -> vec3f {\n"
"  return mix(vec3f(0.13, 0.13, 0.14), vec3f(0.34, 0.37, 0.43), d.z * 0.5 + 0.5)\n"
"    + vec3f(1.0, 0.97, 0.92) * soft_box(d, vec3f(-0.6, -0.5, 0.7), 0.10, 0.06) * 3.2\n"
"    + vec3f(0.85, 0.92, 1.0) * soft_box(d, vec3f(0.8, 0.5, 0.35), 0.06, 0.04) * 2.2\n"
"    + vec3f(1.0) * soft_box(d, vec3f(0.1, 0.0, 1.0), 0.05, 0.04) * 1.6; }\n"
"fn seen(d: vec3f) -> vec3f { return mix(env(d), vec3f(0.44, 0.44, 0.45), clamp(-d.z * 4.0, 0.0, 1.0) * u.sun_color.w); }\n"
"fn backdrop(d: vec3f) -> vec3f { return mix(vec3f(0.26, 0.27, 0.29), vec3f(0.50, 0.53, 0.58), clamp(d.z * 1.4 + 0.35, 0.0, 1.0)); }\n"
"fn film(c: vec3f) -> vec3f { let v = max(c, vec3f(0.0));\n"
"  let t = clamp(v * (2.51 * v + 0.03) / (v * (2.43 * v + 0.59) + 0.14), vec3f(0.0), vec3f(1.0));\n"
"  return select(1.055 * pow(t, vec3f(1.0 / 2.4)) - 0.055, t * 12.92, t <= vec3f(0.0031308)); }\n"
"fn perp(a: vec3f) -> vec3f { return normalize(cross(a, select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(a.x) < 0.6))); }\n"
"fn ambient(n: vec3f) -> vec3f { let x = perp(n); let y = cross(n, x); var s = seen(n) * 0.28;\n"
"  for (var i = 0; i < 8; i++) { let a = f32(i) * 0.7853982; s += seen(n * 0.6 + x * cos(a) * 0.8 + y * sin(a) * 0.8) * 0.09; } return s; }\n"
"fn glossy(d: vec3f, rough: f32) -> vec3f { if (rough < 0.08) { return seen(d); }\n"
"  let x = perp(d); let y = cross(d, x); let r = rough * 0.8; var s = seen(d);\n"
"  for (var i = 0; i < 6; i++) { let a = f32(i) * 1.0471976; s += seen(normalize(d + x * cos(a) * r + y * sin(a) * r)); } return s / 7.0; }\n"
"fn lit(w: vec3f, n: vec3f) -> f32 { let q4 = u.light_mvp * vec4f(w + n * u.eye.w * 0.004, 1.0); let q = q4.xyz;\n"
"  let uv = q.xy * vec2f(0.5, -0.5) + 0.5;\n"
"  if (any(uv < vec2f(0.0)) || any(uv > vec2f(1.0)) || q.z < 0.0 || q.z > 1.0) { return 1.0; }\n"
"  var s = 0.0; for (var y = -1; y <= 1; y++) { for (var x = -1; x <= 1; x++) {\n"
"    s += textureSampleCompareLevel(shadow_tex, shadow_smp, uv + vec2f(f32(x), f32(y)) / 2048.0, q.z - 0.0008); } } return s / 9.0; }\n"
"fn wood(p: vec3f) -> f32 { let v = p.y / 1.65; let plank = floor(v); let e = abs(v - plank - 0.5);\n"
"  let seam = select(clamp((e - 0.470) / 0.018, 0.0, 1.0) * 0.32, 0.42, e > 0.488); let off = sin(plank * 12.9898) * 3.1;\n"
"  let g1 = sin((p.y + off) * 17.0 + sin(p.x * 1.3 + plank * 2.1) * 1.6); let g2 = sin(p.x * 0.9 + p.y * 4.3 + off);\n"
"  let g3 = sin((p.x * 0.35 + p.y * 1.1 + off * 0.2) * 6.0);\n"
"  return (0.84 + 0.14 * g1 + 0.06 * g2 * g3 - seam) * (1.0 + 0.055 * sin(plank * 2.7 + 0.6)); }\n"
"fn checker(p: vec3f) -> f32 { let k = floor(p.x + 1e-4) + floor(p.y + 1e-4) + floor(p.z + 1e-4); return select(1.0, 0.55, fract(k * 0.5) > 0.25); }\n"
"@fragment fn fs_sky(i: Sky) -> @location(0) vec4f { return vec4f(film(backdrop(normalize(i.d))), 1.0); }\n"
"fn datum(i: Out, k: f32, dx: vec2f, dy: vec2f) -> vec3f { return textureSampleGrad(data, pic_smp, i.uv, i32(k), dx, dy).rgb; }\n"
"@fragment fn fs(i: Out, @builtin(front_facing) front: bool) -> @location(0) vec4f {\n"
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
"  let f0 = mix(vec3f(0.04), base, metal); let l = u.sun.xyz; let nl = dot(n, l); let nv = max(dot(n, v), 1e-4); var c = max(i.glow.xyz, vec3f(0.0));\n"
"  if (i.layer.w >= 0.0) { c *= textureSampleGrad(pics, pic_smp, i.uv, i32(i.layer.w), tx, ty).rgb; }\n"
"  if (nl > 0.0) { let h = normalize(v + l); let nh = max(dot(n, h), 0.0); let a2 = max(rough * rough * rough * rough, 1e-6);\n"
"    let q = nh * nh * (a2 - 1.0) + 1.0; let f = f0 + (1.0 - f0) * pow(1.0 - clamp(dot(v, h), 0.0, 1.0), 5.0);\n"
"    let vis = 0.5 / (nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2));\n"
"    c += ((1.0 - f) * base * (1.0 - metal) / 3.14159265 + f * (a2 / (3.14159265 * q * q) * vis)) * nl * u.sun_color.rgb * lit(i.w, n); }\n"
"  let f = f0 + (1.0 - f0) * pow(1.0 - nv, 5.0); let lf = dot(f, vec3f(0.2126, 0.7152, 0.0722));\n"
"  c += glossy(normalize(reflect(d, n)), rough) * f * (1.0 - rough * 0.55) + ambient(n) * base * (1.0 - metal) * (1.0 - lf);\n"
"  if (floor_hit) { c = mix(c, backdrop(d), smoothstep(0.0, 1.0, (length(away) / (2.0 * u.eye.w) - 2.0) / 7.0)); }\n"
"  return vec4f(film(c), max(i.glow.w, lf)); }\n";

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
    u->right[3] = t * aspect; u->up[3] = t;
}

static WGPUTexture make_texture(Ctx *ctx, uint32_t w, uint32_t h, WGPUTextureFormat f, WGPUTextureUsage usage, uint32_t samples) {
    WGPUTextureDescriptor d = {0};
    d.size = (WGPUExtent3D){w, h, 1};
    d.format = f; d.usage = usage; d.dimension = WGPUTextureDimension_2D;
    d.mipLevelCount = 1; d.sampleCount = samples;
    return wgpuDeviceCreateTexture(ctx->device, &d);
}

static void bind_scene(Ctx *ctx) {
    WGPUBindGroupLayout l = wgpuRenderPipelineGetBindGroupLayout(ctx->pipeline, 0);
    WGPUBindGroupEntry e[6] = {0};
    for (uint32_t i = 0; i < 6; i++) e[i].binding = i;
    e[0].buffer = ctx->uniforms; e[0].size = sizeof(Uniforms);
    e[1].textureView = ctx->shadow_view; e[2].sampler = ctx->shadow_sampler;
    e[3].textureView = ctx->color_view; e[4].sampler = ctx->color_sampler;
    e[5].textureView = ctx->data_view;
    WGPUBindGroupDescriptor d = {0};
    d.layout = l; d.entryCount = 6; d.entries = e;
    if (ctx->group) wgpuBindGroupRelease(ctx->group);
    ctx->group = wgpuDeviceCreateBindGroup(ctx->device, &d);
    wgpuBindGroupLayoutRelease(l);
}

static float to_light(uint8_t v) { float c = v / 255.0f; return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
static uint8_t from_light(float c) { return (uint8_t)((c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f) * 255.0f + 0.5f); }

/* Square RGBA pictures of `size` pixels, one after another. Bit n of `colors`
   tells that picture n holds sRGB colors rather than plain numbers; the same
   texture is bound through one view for each reading. */
int32_t sculta_wgpu_set_images(uint64_t ptr, uint32_t size, uint64_t colors, const uint8_t *px, size_t len) {
    Ctx *ctx = (Ctx *)(uintptr_t)ptr;
    size_t one = (size_t)size * size * 4;
    if (!ctx || !size || size > 4096 || !len || len % one) return -1;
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
        int color = l < 64 && (colors >> l) & 1;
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

static WGPUBindGroup bind_uniforms(Ctx *ctx, WGPURenderPipeline p) {
    WGPUBindGroupLayout l = wgpuRenderPipelineGetBindGroupLayout(p, 0);
    WGPUBindGroupEntry e = {0};
    e.buffer = ctx->uniforms; e.size = sizeof(Uniforms);
    WGPUBindGroupDescriptor d = {0};
    d.layout = l; d.entryCount = 1; d.entries = &e;
    WGPUBindGroup g = wgpuDeviceCreateBindGroup(ctx->device, &d);
    wgpuBindGroupLayoutRelease(l);
    return g;
}

static WGPURenderPipeline make_pipeline(Ctx *ctx, WGPUShaderModule sh, const char *vs, const char *fs, int vertices) {
    static const struct { WGPUVertexFormat f; uint64_t o; } layout[7] = {
        {WGPUVertexFormat_Float32x3, 0}, {WGPUVertexFormat_Float32x3, 12}, {WGPUVertexFormat_Float32x3, 24},
        {WGPUVertexFormat_Float32x3, 36}, {WGPUVertexFormat_Float32x4, 48},
        {WGPUVertexFormat_Float32x2, 64}, {WGPUVertexFormat_Float32x4, 72}};
    WGPUVertexAttribute at[7] = {0};
    for (uint32_t i = 0; i < 7; i++) { at[i].format = layout[i].f; at[i].offset = layout[i].o; at[i].shaderLocation = i; }
    WGPUVertexBufferLayout vb = {0};
    vb.arrayStride = sizeof(Vertex); vb.stepMode = WGPUVertexStepMode_Vertex; vb.attributeCount = 7; vb.attributes = at;
    WGPUBlendState blend = {0};
    blend.color.operation = blend.alpha.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_SrcAlpha; blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.srcFactor = WGPUBlendFactor_One; blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    WGPUColorTargetState target = {0};
    target.format = ctx->format; target.writeMask = WGPUColorWriteMask_All; target.blend = &blend;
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
    } else {
        ds.depthBias = 2; ds.depthBiasSlopeScale = 2.0f;
    }
    d.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    d.primitive.frontFace = WGPUFrontFace_CCW;
    d.primitive.cullMode = WGPUCullMode_None;
    d.multisample.count = fs ? SAMPLES : 1; d.multisample.mask = 0xFFFFFFFF;
    d.depthStencil = &ds;
    return wgpuDeviceCreateRenderPipeline(ctx->device, &d);
}

void sculta_wgpu_shutdown(uint64_t ptr) {
    Ctx *c = (Ctx *)(uintptr_t)ptr;
    if (!c) return;
#define FREE(kind, x) do { if (x) wgpu##kind##Release(x); } while (0)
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
#ifdef __APPLE__
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels((SDL_Window *)(uintptr_t)window, &pw, &ph);
        if (pw > 0 && ph > 0) { ctx->width = (uint32_t)pw; ctx->height = (uint32_t)ph; }
        ctx->metal = SDL_Metal_CreateView((SDL_Window *)(uintptr_t)window);
        void *layer = ctx->metal ? SDL_Metal_GetLayer(ctx->metal) : NULL;
        if (!layer) goto fail;
        WGPUSurfaceSourceMetalLayer src = {0};
        src.chain.sType = WGPUSType_SurfaceSourceMetalLayer; src.layer = layer;
        WGPUSurfaceDescriptor sd = {0};
        sd.nextInChain = (WGPUChainedStruct *)&src;
        ctx->surface = wgpuInstanceCreateSurface(ctx->instance, &sd);
#endif
        if (!ctx->surface) goto fail;
    }
    {
        int done = 0;
        WGPURequestAdapterOptions opts = {0};
        opts.compatibleSurface = ctx->surface;
        WGPURequestAdapterCallbackInfo cb = {0};
        cb.mode = WGPUCallbackMode_AllowProcessEvents; cb.callback = on_adapter; cb.userdata1 = &ctx->adapter; cb.userdata2 = &done;
        wgpuInstanceRequestAdapter(ctx->instance, &opts, cb);
        for (int i = 0; i < 5000 && !done; i++) { wgpuInstanceProcessEvents(ctx->instance); if (!done) SDL_Delay(1); }
        if (!ctx->adapter) goto fail;
        done = 0;
        WGPURequestDeviceCallbackInfo dcb = {0};
        dcb.mode = WGPUCallbackMode_AllowProcessEvents; dcb.callback = on_device; dcb.userdata1 = &ctx->device; dcb.userdata2 = &done;
        wgpuAdapterRequestDevice(ctx->adapter, NULL, dcb);
        for (int i = 0; i < 5000 && !done; i++) { wgpuInstanceProcessEvents(ctx->instance); if (!done) SDL_Delay(1); }
        if (!ctx->device) goto fail;
    }
    ctx->queue = wgpuDeviceGetQueue(ctx->device);
    ctx->format = WGPUTextureFormat_BGRA8Unorm;
    if (ctx->surface) {
        WGPUSurfaceConfiguration c = {0};
        c.device = ctx->device; c.format = ctx->format; c.usage = WGPUTextureUsage_RenderAttachment;
        c.width = ctx->width; c.height = ctx->height;
        c.presentMode = WGPUPresentMode_Fifo; c.alphaMode = WGPUCompositeAlphaMode_Auto;
        wgpuSurfaceConfigure(ctx->surface, &c);
    } else {
        ctx->capture_texture = make_texture(ctx, width, height, ctx->format, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc, 1);
        if (!ctx->capture_texture) goto fail;
    }
    ctx->vertex_count = (uint32_t)(floats / 22);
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
    if (!ctx->depth_texture || !ctx->msaa_texture || !ctx->shadow_texture) goto fail;
    ctx->depth_view = wgpuTextureCreateView(ctx->depth_texture, NULL);
    ctx->msaa_view = wgpuTextureCreateView(ctx->msaa_texture, NULL);
    ctx->shadow_view = wgpuTextureCreateView(ctx->shadow_texture, NULL);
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
        ctx->pipeline = make_pipeline(ctx, sh, "vs", "fs", 1);
        ctx->sky = make_pipeline(ctx, sh, "vs_sky", "fs_sky", 0);
        ctx->shadow_pipeline = make_pipeline(ctx, sh, "vs_shadow", NULL, 1);
        wgpuShaderModuleRelease(sh);
    }
    if (!ctx->pipeline || !ctx->sky || !ctx->shadow_pipeline) goto fail;
    {
        const uint8_t white[4] = {255, 255, 255, 255};
        if (sculta_wgpu_set_images(self, 1, 1, white, 4) != 0) goto fail;
    }
    ctx->sky_group = bind_uniforms(ctx, ctx->sky);
    ctx->shadow_group = bind_uniforms(ctx, ctx->shadow_pipeline);
    return self;
fail:
    sculta_wgpu_shutdown(self);
    return 0;
}

int32_t sculta_wgpu_render_frame(uint64_t ptr, const float *params, size_t n) {
    Ctx *ctx = (Ctx *)(uintptr_t)ptr;
    if (!ctx || n < P_COUNT) return -1;
    Uniforms u;
    fill_uniforms(ctx, &u, params);
    wgpuQueueWriteBuffer(ctx->queue, ctx->uniforms, 0, &u, sizeof u);
    WGPUTexture target = ctx->capture_texture;
    if (ctx->surface) {
        WGPUSurfaceTexture st = {0};
        wgpuSurfaceGetCurrentTexture(ctx->surface, &st);
        if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal && st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) return -2;
        target = st.texture;
    }
    WGPUTextureView view = wgpuTextureCreateView(target, NULL);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(ctx->device, NULL);
    uint64_t bytes = (uint64_t)ctx->vertex_count * sizeof(Vertex);

    WGPURenderPassDepthStencilAttachment depth = {0};
    depth.view = ctx->shadow_view; depth.depthLoadOp = WGPULoadOp_Clear; depth.depthStoreOp = WGPUStoreOp_Store; depth.depthClearValue = 1;
    WGPURenderPassDescriptor rp = {0};
    rp.depthStencilAttachment = &depth;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetPipeline(pass, ctx->shadow_pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, ctx->shadow_group, 0, NULL);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, ctx->vertices, 0, bytes);
    wgpuRenderPassEncoderDraw(pass, ctx->vertex_count, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

    WGPURenderPassColorAttachment color = {0};
    color.view = ctx->msaa_view; color.resolveTarget = view; color.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    color.loadOp = WGPULoadOp_Clear; color.storeOp = WGPUStoreOp_Discard;
    color.clearValue = (WGPUColor){0, 0, 0, 1};
    depth.view = ctx->depth_view;
    rp.colorAttachmentCount = 1; rp.colorAttachments = &color;
    pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetPipeline(pass, ctx->sky);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, ctx->sky_group, 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderSetPipeline(pass, ctx->pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, ctx->group, 0, NULL);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, ctx->vertices, 0, bytes);
    wgpuRenderPassEncoderDraw(pass, ctx->vertex_count, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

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
    for (int i = 0; i < 10000 && !done; i++) { wgpuInstanceProcessEvents(ctx->instance); if (!done) SDL_Delay(1); }
    const uint8_t *px = ok ? (const uint8_t *)wgpuBufferGetConstMappedRange(buf, 0, bd.size) : NULL;
    if (px) {
        for (uint32_t y = 0; y < ctx->height; y++) for (uint32_t x = 0; x < ctx->width; x++) {
            const uint8_t *s = px + (size_t)y * row + x * 4;
            uint8_t *d = out + ((size_t)y * ctx->width + x) * 4;
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
        }
        wgpuBufferUnmap(buf);
    }
    wgpuBufferRelease(buf);
    return px ? 0 : -4;
}
