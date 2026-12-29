#include "webgpu/webgpu.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#ifdef __APPLE__
#include <QuartzCore/CAMetalLayer.h>
#endif

typedef struct { float px,py,pz,nx,ny,nz,r,g,b,roughness,metallic,texture_scale; } Vertex;
typedef struct { float m[16]; float model[16]; float light[4]; float light_mvp[16]; } Uniforms;

typedef struct {
    WGPUInstance instance;
    WGPUSurface surface;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPUTextureFormat format;
    WGPURenderPipeline pipeline;
    WGPURenderPipeline shadow_pipeline;
    WGPUBindGroup shadow_group;
    WGPUTexture shadow_texture;
    WGPUTextureView shadow_view;
    WGPUSampler shadow_sampler;
    WGPUTexture color_texture;
    WGPUTextureView color_view;
    WGPUSampler color_sampler;
    float radius;
    WGPUBuffer vertex_buf;
    WGPUBuffer uniform_buf;
    WGPUBindGroup bind_group;
    WGPUTexture depth_texture;
    WGPUTextureView depth_view;
    uint32_t vertex_count;
    uint32_t width;
    uint32_t height;
    int ok;
    int offscreen;
    WGPUTexture capture_texture;
    WGPUTextureView capture_view;
} WgpuCtx;

static const char *WGSL =
"struct U { mvp: mat4x4f, model: mat4x4f, light: vec4f, light_mvp: mat4x4f };\n"
"@group(0) @binding(0) var<uniform> u: U;\n"
"@group(0) @binding(1) var shadow_tex: texture_depth_2d;\n"
"@group(0) @binding(2) var shadow_sampler: sampler_comparison;\n"
"@group(0) @binding(3) var color_tex: texture_2d<f32>;\n"
"@group(0) @binding(4) var color_sampler: sampler;\n"
"struct VSIn { @location(0) pos: vec3f, @location(1) nor: vec3f, @location(2) col: vec3f, @location(3) material: vec2f, @location(4) tex_scale: f32 };\n"
"struct VSOut { @builtin(position) p: vec4f, @location(0) n: vec3f, @location(1) col: vec3f, @location(2) world: vec3f, @location(3) material: vec2f, @location(4) shadow: vec4f, @location(5) tex_scale: f32 };\n"
"@vertex fn vs_main(vin: VSIn) -> VSOut { var o: VSOut; o.p = u.mvp * vec4f(vin.pos, 1.0); o.world = (u.model * vec4f(vin.pos, 1.0)).xyz; o.n = (u.model * vec4f(vin.nor, 0.0)).xyz; o.col = vin.col; o.material = vin.material; o.tex_scale = vin.tex_scale; o.shadow = u.light_mvp * vec4f(vin.pos, 1.0); return o; }\n"
"@vertex fn vs_shadow(vin: VSIn) -> @builtin(position) vec4f { return u.light_mvp * vec4f(vin.pos, 1.0); }\n"
"fn visibility(pos: vec4f) -> f32 { let q = pos.xyz / pos.w; let uv = q.xy * vec2f(0.5, -0.5) + vec2f(0.5);\n"
" if any(uv < vec2f(0.0)) || any(uv > vec2f(1.0)) || q.z < 0.0 || q.z > 1.0 { return 1.0; }\n"
" var sum = 0.0; for (var y: i32 = -1; y <= 1; y++) { for (var x: i32 = -1; x <= 1; x++) {\n"
" sum += textureSampleCompareLevel(shadow_tex, shadow_sampler, uv + vec2f(f32(x), f32(y))/1024.0, q.z - 0.0015); }} return sum / 9.0; }\n"
"@fragment fn fs_main(frag: VSOut) -> @location(0) vec4f {\n"
" let n = normalize(frag.n); let l = normalize(u.light.xyz); let v = normalize(vec3f(0.0, -4.0, 2.5) - frag.world);\n"
" let h = normalize(v + l); let nl = max(dot(n,l), 0.0); let nv = max(dot(n,v), 0.001);\n"
" let nh = max(dot(n,h), 0.0); let vh = max(dot(v,h), 0.0);\n"
" let rough = clamp(frag.material.x, 0.08, 1.0); let a2 = pow(rough, 4.0);\n"
" let d0 = nh*nh*(a2-1.0)+1.0; let d = a2 / max(3.14159265*d0*d0, 0.00001);\n"
" let k = (rough+1.0)*(rough+1.0)/8.0; let g = (nv/(nv*(1.0-k)+k)) * (nl/(nl*(1.0-k)+k));\n"
" let phase = frag.world * frag.tex_scale * 3.14159265; let waves = sin(phase);\n"
" let w = abs(frag.n); let weights = w / max(w.x+w.y+w.z, 0.001);\n"
" let xy = waves.x*waves.y; let yz = waves.y*waves.z; let zx = waves.z*waves.x;\n"
" let cxy = smoothstep(-max(fwidth(xy),0.001), max(fwidth(xy),0.001), xy);\n"
" let cyz = smoothstep(-max(fwidth(yz),0.001), max(fwidth(yz),0.001), yz);\n"
" let czx = smoothstep(-max(fwidth(zx),0.001), max(fwidth(zx),0.001), zx);\n"
" let checker = dot(weights, vec3f(cyz, czx, cxy));\n"
" let pattern = select(1.0, mix(0.65, 1.0, checker), frag.tex_scale > 0.0);\n"
" let uvw = frag.world * select(1.0, frag.tex_scale, frag.tex_scale > 0.0);\n"
" let tex = textureSample(color_tex, color_sampler, uvw.yz).rgb*weights.x + textureSample(color_tex, color_sampler, uvw.zx).rgb*weights.y + textureSample(color_tex, color_sampler, uvw.xy).rgb*weights.z;\n"
" let base = pow(max(frag.col, vec3f(0.0)), vec3f(2.2)) * pattern * tex; let metal = clamp(frag.material.y, 0.0, 1.0);\n"
" let f0 = mix(vec3f(0.04), base, metal); let f = f0 + (vec3f(1.0)-f0)*pow(1.0-vh, 5.0);\n"
" let spec = d*g*f / max(4.0*nv*nl, 0.001); let diffuse = (vec3f(1.0)-f)*(1.0-metal)*base/3.14159265;\n"
" let sky = vec3f(0.42, 0.55, 0.75); let ground = vec3f(0.24, 0.19, 0.15);\n"
" let irradiance = mix(ground, sky, n.z*0.5+0.5); let reflected = reflect(-v, n);\n"
" let env = mix(ground, sky, reflected.z*0.5+0.5);\n"
" let ambient = (1.0-metal)*base*irradiance*0.45 + f*env*(1.0-rough*0.65)*0.3;\n"
" let radiance = (diffuse+spec)*nl*3.0*visibility(frag.shadow) + ambient; let mapped = radiance/(radiance+vec3f(1.0));\n"
" return vec4f(pow(mapped, vec3f(1.0/2.2)), 1.0);\n"
"}\n";

static int set_color_pixels(WgpuCtx *ctx, const void *pixels, uint32_t width, uint32_t height, uint32_t pitch) {
    if (!pixels || !width || !height || width > 8192 || height > 8192 || pitch < width * 4) return 0;
    uint32_t levels = 1;
    for (uint32_t w = width, h = height; w > 1 || h > 1; ) {
        w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1; levels++;
    }
    WGPUTextureDescriptor desc = {0};
    desc.size = (WGPUExtent3D){width, height, 1};
    desc.format = WGPUTextureFormat_RGBA8UnormSrgb;
    desc.dimension = WGPUTextureDimension_2D;
    desc.mipLevelCount = levels; desc.sampleCount = 1;
    desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    WGPUTexture texture = wgpuDeviceCreateTexture(ctx->device, &desc);
    if (!texture) return 0;
    const uint8_t *src = (const uint8_t*)pixels;
    uint8_t *owned = NULL;
    uint32_t w = width, h = height, row = pitch;
    for (uint32_t level = 0; level < levels; level++) {
        WGPUTexelCopyTextureInfo dst = {0}; dst.texture = texture; dst.mipLevel = level;
        WGPUTexelCopyBufferLayout layout = {0}; layout.bytesPerRow = row; layout.rowsPerImage = h;
        WGPUExtent3D size = {w, h, 1};
        wgpuQueueWriteTexture(ctx->queue, &dst, src, (size_t)row * h, &layout, &size);
        if (level + 1 == levels) break;
        uint32_t nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        uint8_t *next = (uint8_t*)malloc((size_t)nw * nh * 4);
        if (!next) { free(owned); wgpuTextureRelease(texture); return 0; }
        for (uint32_t y = 0; y < nh; y++) for (uint32_t x = 0; x < nw; x++) {
            for (uint32_t c = 0; c < 4; c++) {
                uint32_t sum = 0, count = 0;
                for (uint32_t dy = 0; dy < 2; dy++) for (uint32_t dx = 0; dx < 2; dx++) {
                    uint32_t sx = x * 2 + dx, sy = y * 2 + dy;
                    if (sx < w && sy < h) { sum += src[(size_t)sy * row + sx * 4 + c]; count++; }
                }
                next[((size_t)y * nw + x) * 4 + c] = (uint8_t)(sum / count);
            }
        }
        free(owned); owned = next; src = owned; w = nw; h = nh; row = nw * 4;
    }
    free(owned);
    WGPUTextureView view = wgpuTextureCreateView(texture, NULL);
    if (!view) { wgpuTextureRelease(texture); return 0; }
    if (ctx->capture_view) wgpuTextureViewRelease(ctx->capture_view);
    if (ctx->capture_texture) wgpuTextureRelease(ctx->capture_texture);
    if (ctx->color_view) wgpuTextureViewRelease(ctx->color_view);
    if (ctx->color_texture) wgpuTextureRelease(ctx->color_texture);
    ctx->color_texture = texture; ctx->color_view = view;
    return 1;
}

static void bind_scene_resources(WgpuCtx *ctx) {
    WGPUBindGroupLayout bgl = wgpuRenderPipelineGetBindGroupLayout(ctx->pipeline, 0);
    WGPUBindGroupEntry entries[5] = {0};
    entries[0].binding = 0; entries[0].buffer = ctx->uniform_buf; entries[0].size = sizeof(Uniforms);
    entries[1].binding = 1; entries[1].textureView = ctx->shadow_view;
    entries[2].binding = 2; entries[2].sampler = ctx->shadow_sampler;
    entries[3].binding = 3; entries[3].textureView = ctx->color_view;
    entries[4].binding = 4; entries[4].sampler = ctx->color_sampler;
    WGPUBindGroupDescriptor desc = {0};
    desc.layout = bgl; desc.entryCount = 5; desc.entries = entries;
    if (ctx->bind_group) wgpuBindGroupRelease(ctx->bind_group);
    ctx->bind_group = wgpuDeviceCreateBindGroup(ctx->device, &desc);
    wgpuBindGroupLayoutRelease(bgl);
}

static void on_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata1, void* userdata2) {
    (void)message; (void)userdata2;
    WGPUAdapter *out = (WGPUAdapter*)userdata1;
    if (status == WGPURequestAdapterStatus_Success) *out = adapter;
    else *out = (WGPUAdapter)(uintptr_t)1;
}
static void on_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata1, void* userdata2) {
    (void)message; (void)userdata2;
    WGPUDevice *out = (WGPUDevice*)userdata1;
    if (status == WGPURequestDeviceStatus_Success) *out = device;
    else *out = (WGPUDevice)(uintptr_t)1;
}

static void mat_identity(float *m) { memset(m,0,16*sizeof(float)); m[0]=m[5]=m[10]=m[15]=1.0f; }
static void mat_mul(float *out, const float *a, const float *b) {
    for(int c=0;c<4;c++) for(int r=0;r<4;r++) out[c*4+r] = a[0*4+r]*b[c*4+0] + a[1*4+r]*b[c*4+1] + a[2*4+r]*b[c*4+2] + a[3*4+r]*b[c*4+3];
}
static void mat_perspective(float *m, float fovy, float aspect, float znear, float zfar) {
    memset(m,0,16*sizeof(float));
    float f = 1.0f / tanf(fovy*0.5f);
    m[0]=f/aspect; m[5]=f; m[10]=zfar/(znear-zfar); m[11]=-1.0f; m[14]=(zfar*znear)/(znear-zfar);
}
static void mat_lookat(float *m, float ex,float ey,float ez, float tx,float ty,float tz, float ux,float uy,float uz) {
    float fx=tx-ex, fy=ty-ey, fz=tz-ez; float fl=sqrtf(fx*fx+fy*fy+fz*fz); fx/=fl; fy/=fl; fz/=fl;
    float sx=fy*uz-fz*uy, sy=fz*ux-fx*uz, sz=fx*uy-fy*ux; float sl=sqrtf(sx*sx+sy*sy+sz*sz); sx/=sl; sy/=sl; sz/=sl;
    float ux2=sy*fz-sz*fy, uy2=sz*fx-sx*fz, uz2=sx*fy-sy*fx;
    mat_identity(m);
    m[0]=sx; m[4]=sy; m[8]=sz;
    m[1]=ux2; m[5]=uy2; m[9]=uz2;
    m[2]=-fx; m[6]=-fy; m[10]=-fz;
    m[12]=-(sx*ex+sy*ey+sz*ez);
    m[13]=-(ux2*ex+uy2*ey+uz2*ez);
    m[14]=(fx*ex+fy*ey+fz*ez);
}
static void mat_rot_y(float *m, float a) { mat_identity(m); float c=cosf(a), s=sinf(a); m[0]=c; m[8]=s; m[2]=-s; m[10]=c; }
static void mat_rot_x(float *m, float a) { mat_identity(m); float c=cosf(a), s=sinf(a); m[5]=c; m[9]=-s; m[6]=s; m[10]=c; }

static void push_tri(Vertex *v, int *n, float ax,float ay,float az,float bx,float by,float bz,float cx,float cy,float cz) {
    float ux=bx-ax, uy=by-ay, uz=bz-az, wx=cx-ax, wy=cy-ay, wz=cz-az;
    float nx=uy*wz-uz*wy, ny=uz*wx-ux*wz, nz=ux*wy-uy*wx;
    float l=sqrtf(nx*nx+ny*ny+nz*nz); if(l>0){nx/=l;ny/=l;nz/=l;}
    v[*n]=(Vertex){ax,ay,az,nx,ny,nz,0.88f,0.43f,0.27f,0.42f,0.15f,0.0f}; (*n)++;
    v[*n]=(Vertex){bx,by,bz,nx,ny,nz,0.88f,0.43f,0.27f,0.42f,0.15f,0.0f}; (*n)++;
    v[*n]=(Vertex){cx,cy,cz,nx,ny,nz,0.88f,0.43f,0.27f,0.42f,0.15f,0.0f}; (*n)++;
}

static Vertex *make_cube_mesh(uint32_t *count) {
    Vertex *v = (Vertex*)malloc(sizeof(Vertex)*36);
    int n=0;
    push_tri(v,&n,-1,-1,-1, 1,-1,-1, 1,1,-1); push_tri(v,&n,-1,-1,-1, 1,1,-1, -1,1,-1);
    push_tri(v,&n,-1,-1,1, 1,1,1, 1,-1,1); push_tri(v,&n,-1,-1,1, -1,1,1, 1,1,1);
    push_tri(v,&n,-1,-1,-1, -1,-1,1, 1,-1,1); push_tri(v,&n,-1,-1,-1, 1,-1,1, 1,-1,-1);
    push_tri(v,&n,-1,1,-1, 1,1,1, -1,1,1); push_tri(v,&n,-1,1,-1, 1,1,-1, 1,1,1);
    push_tri(v,&n,-1,-1,-1, -1,1,-1, -1,1,1); push_tri(v,&n,-1,-1,-1, -1,1,1, -1,-1,1);
    push_tri(v,&n,1,-1,-1, 1,-1,1, 1,1,1); push_tri(v,&n,1,-1,-1, 1,1,1, 1,1,-1);
    *count = (uint32_t)n;
    return v;
}

typedef struct { float x,y,z; } P3;

static Vertex *load_obj_mesh(const char *path, uint32_t *count) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    size_t capP=256, capF=256, nP=0, nV=0;
    P3 *ps = (P3*)malloc(sizeof(P3)*capP);
    Vertex *vs = (Vertex*)malloc(sizeof(Vertex)*capF);
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (line[0]=='v' && line[1]==' ') {
            P3 p; if (sscanf(line+2, "%f %f %f", &p.x,&p.y,&p.z)==3) {
                if (nP>=capP){capP*=2; ps=(P3*)realloc(ps,sizeof(P3)*capP);} ps[nP++]=p;
            }
        } else if (line[0]=='f' && line[1]==' ') {
            int idx[64]; int nidx=0; char *p=line+2;
            while(*p && nidx<64) { while(*p==' ')p++; if(!*p||*p=='\n')break; int vtx=atoi(p); if(vtx<0) vtx=(int)nP+vtx+1; idx[nidx++]=vtx; while(*p && *p!=' ' && *p!='\n') p++; }
            for(int i=1;i+1<nidx;i++) {
                int i0=idx[0]-1, i1=idx[i]-1, i2=idx[i+1]-1;
                if(i0<0||i1<0||i2<0||(size_t)i0>=nP||(size_t)i1>=nP||(size_t)i2>=nP) continue;
                if(nV+3>capF){capF*=2; vs=(Vertex*)realloc(vs,sizeof(Vertex)*capF);}
                push_tri(vs,(int*)&nV, ps[i0].x,ps[i0].y,ps[i0].z, ps[i1].x,ps[i1].y,ps[i1].z, ps[i2].x,ps[i2].y,ps[i2].z);
            }
        }
    }
    fclose(f); free(ps);
    if (nV==0){ free(vs); return NULL; }
    *count = (uint32_t)nV; return vs;
}

static void build_mvp(float *out, float *model_out, float *light_out, float radius, float aspect, float angle) {
    float proj[16], view[16], ry[16], rx[16], model[16], tmp[16], tmp2[16];
    mat_perspective(proj, 0.9f, aspect, 0.1f, 100.0f);
    mat_lookat(view, 0.0f, -4.0f, 2.5f, 0.0f,0.0f,0.0f, 0.0f,0.0f,1.0f);
    mat_rot_y(ry, angle);
    mat_rot_x(rx, 0.5f);
    mat_mul(model, rx, ry);
    memcpy(model_out, model, sizeof(model));
    float light_view[16], light_proj[16], light_vp[16];
    float extent = radius * 1.2f;
    mat_lookat(light_view, 1.27f*radius, -0.95f*radius, 2.54f*radius, 0,0,0, 0,0,1);
    mat_identity(light_proj);
    light_proj[0] = light_proj[5] = 1.0f / extent;
    light_proj[10] = 1.0f / (0.1f*radius - 6.0f*radius);
    light_proj[14] = (0.1f*radius) / (0.1f*radius - 6.0f*radius);
    mat_mul(light_vp, light_proj, light_view);
    mat_mul(light_out, light_vp, model);
    mat_mul(tmp, view, model);
    mat_mul(out, proj, tmp);
}

static uint64_t sculta_wgpu_init_with_verts(uint64_t window_ptr, uint32_t width, uint32_t height, const Vertex *vertices, uint32_t vertex_count) {
    WgpuCtx *ctx = (WgpuCtx*)calloc(1, sizeof(WgpuCtx));
    if (!ctx) return 0;
    ctx->width = width; ctx->height = height;

    ctx->instance = wgpuCreateInstance(NULL);
    if (!ctx->instance) { free(ctx); return 0; }

    if (window_ptr == 0) {
        ctx->offscreen = 1;
        ctx->surface = NULL;
    } else {
#ifdef __APPLE__
        SDL_Window *window = (SDL_Window *)(uintptr_t)window_ptr;
        SDL_MetalView view = SDL_Metal_CreateView(window);
        if (!view) { wgpuInstanceRelease(ctx->instance); free(ctx); return 0; }
        void *layer = SDL_Metal_GetLayer(view);
        if (!layer) { SDL_Metal_DestroyView(view); wgpuInstanceRelease(ctx->instance); free(ctx); return 0; }
        WGPUSurfaceSourceMetalLayer metal_desc = {0};
        metal_desc.chain.sType = WGPUSType_SurfaceSourceMetalLayer;
        metal_desc.layer = layer;
        WGPUSurfaceDescriptor surf_desc = {0};
        surf_desc.nextInChain = (WGPUChainedStruct*)&metal_desc;
        ctx->surface = wgpuInstanceCreateSurface(ctx->instance, &surf_desc);
#else
        (void)window_ptr;
        ctx->surface = NULL;
#endif
        if (!ctx->surface) { wgpuInstanceRelease(ctx->instance); free(ctx); return 0; }
    }

    WGPURequestAdapterOptions opts = {0};
    opts.compatibleSurface = ctx->surface;
    WGPURequestAdapterCallbackInfo cb = {0};
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.callback = on_adapter;
    cb.userdata1 = &ctx->adapter;
    (void)wgpuInstanceRequestAdapter(ctx->instance, &opts, cb);
    for (int i = 0; i < 1000 && ctx->adapter == NULL; i++) { wgpuInstanceProcessEvents(ctx->instance); SDL_Delay(1); }
    if (!ctx->adapter || ctx->adapter == (WGPUAdapter)(uintptr_t)1) { if (ctx->surface) wgpuSurfaceRelease(ctx->surface); wgpuInstanceRelease(ctx->instance); free(ctx); return 0; }

    WGPURequestDeviceCallbackInfo dcb = {0};
    dcb.mode = WGPUCallbackMode_AllowProcessEvents;
    dcb.callback = on_device;
    dcb.userdata1 = &ctx->device;
    (void)wgpuAdapterRequestDevice(ctx->adapter, NULL, dcb);
    for (int i = 0; i < 1000 && ctx->device == NULL; i++) { wgpuInstanceProcessEvents(ctx->instance); SDL_Delay(1); }
    if (!ctx->device || ctx->device == (WGPUDevice)(uintptr_t)1) { wgpuAdapterRelease(ctx->adapter); if (ctx->surface) wgpuSurfaceRelease(ctx->surface); wgpuInstanceRelease(ctx->instance); free(ctx); return 0; }

    ctx->queue = wgpuDeviceGetQueue(ctx->device);
    ctx->format = WGPUTextureFormat_BGRA8Unorm;

    if (!ctx->offscreen) {
        WGPUSurfaceConfiguration config = {0};
        config.device = ctx->device;
        config.format = ctx->format;
        config.usage = WGPUTextureUsage_RenderAttachment;
        config.width = width; config.height = height;
        config.presentMode = WGPUPresentMode_Fifo;
        config.alphaMode = WGPUCompositeAlphaMode_Auto;
        wgpuSurfaceConfigure(ctx->surface, &config);
    }

    // Mesh
    ctx->vertex_count = vertex_count;
    ctx->radius = 1.0f;
    for (uint32_t i = 0; i < vertex_count; i++) {
        float r = sqrtf(vertices[i].px*vertices[i].px + vertices[i].py*vertices[i].py + vertices[i].pz*vertices[i].pz);
        if (r > ctx->radius) ctx->radius = r;
    }
    WGPUBufferDescriptor vb = {0};
    vb.size = (uint64_t)vertex_count * sizeof(Vertex);
    vb.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
    ctx->vertex_buf = wgpuDeviceCreateBuffer(ctx->device, &vb);
    wgpuQueueWriteBuffer(ctx->queue, ctx->vertex_buf, 0, vertices, vb.size);

    // Uniform
    WGPUBufferDescriptor ub = {0};
    ub.size = sizeof(Uniforms);
    ub.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    ctx->uniform_buf = wgpuDeviceCreateBuffer(ctx->device, &ub);

    // Depth buffer
    WGPUTextureDescriptor dd = {0};
    dd.size = (WGPUExtent3D){width, height, 1};
    dd.format = WGPUTextureFormat_Depth24Plus;
    dd.usage = WGPUTextureUsage_RenderAttachment;
    dd.dimension = WGPUTextureDimension_2D;
    dd.mipLevelCount = 1;
    dd.sampleCount = 1;
    ctx->depth_texture = wgpuDeviceCreateTexture(ctx->device, &dd);
    ctx->depth_view = wgpuTextureCreateView(ctx->depth_texture, NULL);

    // Shader
    WGPUShaderSourceWGSL wgsl = {0};
    wgsl.chain.sType = WGPUSType_ShaderSourceWGSL;
    wgsl.code.data = WGSL;
    wgsl.code.length = strlen(WGSL);
    WGPUShaderModuleDescriptor smd = {0};
    smd.nextInChain = (WGPUChainedStruct*)&wgsl;
    WGPUShaderModule shader = wgpuDeviceCreateShaderModule(ctx->device, &smd);

    // Pipeline
    WGPUVertexAttribute attrs[5] = {0};
    attrs[0].format = WGPUVertexFormat_Float32x3; attrs[0].offset = 0; attrs[0].shaderLocation = 0;
    attrs[1].format = WGPUVertexFormat_Float32x3; attrs[1].offset = 12; attrs[1].shaderLocation = 1;
    attrs[2].format = WGPUVertexFormat_Float32x3; attrs[2].offset = 24; attrs[2].shaderLocation = 2;
    attrs[3].format = WGPUVertexFormat_Float32x2; attrs[3].offset = 36; attrs[3].shaderLocation = 3;
    attrs[4].format = WGPUVertexFormat_Float32; attrs[4].offset = 44; attrs[4].shaderLocation = 4;
    WGPUVertexBufferLayout vbl = {0};
    vbl.arrayStride = sizeof(Vertex);
    vbl.stepMode = WGPUVertexStepMode_Vertex;
    vbl.attributeCount = 5;
    vbl.attributes = attrs;

    WGPUBlendState blend = {0};
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_One;
    blend.color.dstFactor = WGPUBlendFactor_Zero;
    blend.alpha.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_Zero;
    WGPUColorTargetState colorTarget = {0};
    colorTarget.format = ctx->format;
    colorTarget.writeMask = WGPUColorWriteMask_All;
    colorTarget.blend = &blend;

    WGPUFragmentState frag = {0};
    frag.module = shader;
    frag.entryPoint.data = "fs_main"; frag.entryPoint.length = 7;
    frag.targetCount = 1;
    frag.targets = &colorTarget;

    WGPURenderPipelineDescriptor pd = {0};
    pd.vertex.module = shader;
    pd.vertex.entryPoint.data = "vs_main"; pd.vertex.entryPoint.length = 7;
    pd.vertex.bufferCount = 1;
    pd.vertex.buffers = &vbl;
    pd.fragment = &frag;
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.primitive.frontFace = WGPUFrontFace_CCW;
    pd.primitive.cullMode = WGPUCullMode_Back;
    pd.multisample.count = 1;
    pd.multisample.mask = 0xFFFFFFFF;
    WGPUDepthStencilState ds = {0};
    ds.format = WGPUTextureFormat_Depth24Plus;
    ds.depthWriteEnabled = WGPUOptionalBool_True;
    ds.depthCompare = WGPUCompareFunction_Less;
    pd.depthStencil = &ds;

    ctx->pipeline = wgpuDeviceCreateRenderPipeline(ctx->device, &pd);

    // Directional shadow map and depth-only pipeline.
    WGPUTextureDescriptor sd = {0};
    sd.size = (WGPUExtent3D){1024, 1024, 1};
    sd.format = WGPUTextureFormat_Depth32Float;
    sd.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    sd.dimension = WGPUTextureDimension_2D;
    sd.mipLevelCount = 1;
    sd.sampleCount = 1;
    ctx->shadow_texture = wgpuDeviceCreateTexture(ctx->device, &sd);
    ctx->shadow_view = wgpuTextureCreateView(ctx->shadow_texture, NULL);
    WGPUSamplerDescriptor samp = {0};
    samp.addressModeU = samp.addressModeV = samp.addressModeW = WGPUAddressMode_ClampToEdge;
    samp.magFilter = samp.minFilter = WGPUFilterMode_Linear;
    samp.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    samp.compare = WGPUCompareFunction_LessEqual;
    samp.maxAnisotropy = 1;
    ctx->shadow_sampler = wgpuDeviceCreateSampler(ctx->device, &samp);
    WGPUDepthStencilState shadow_ds = {0};
    shadow_ds.format = WGPUTextureFormat_Depth32Float;
    shadow_ds.depthWriteEnabled = WGPUOptionalBool_True;
    shadow_ds.depthCompare = WGPUCompareFunction_Less;
    shadow_ds.depthBias = 2;
    shadow_ds.depthBiasSlopeScale = 2.0f;
    WGPURenderPipelineDescriptor sp = {0};
    sp.vertex.module = shader;
    sp.vertex.entryPoint.data = "vs_shadow"; sp.vertex.entryPoint.length = 9;
    sp.vertex.bufferCount = 1; sp.vertex.buffers = &vbl;
    sp.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    sp.primitive.frontFace = WGPUFrontFace_CCW;
    sp.primitive.cullMode = WGPUCullMode_Back;
    sp.depthStencil = &shadow_ds;
    sp.multisample.count = 1; sp.multisample.mask = 0xFFFFFFFF;
    ctx->shadow_pipeline = wgpuDeviceCreateRenderPipeline(ctx->device, &sp);
    WGPUBindGroupLayout sbgl = wgpuRenderPipelineGetBindGroupLayout(ctx->shadow_pipeline, 0);
    WGPUBindGroupEntry uniform_entry = {0};
    uniform_entry.binding = 0; uniform_entry.buffer = ctx->uniform_buf; uniform_entry.size = sizeof(Uniforms);
    WGPUBindGroupDescriptor sbgd = {0};
    sbgd.layout = sbgl; sbgd.entryCount = 1; sbgd.entries = &uniform_entry;
    ctx->shadow_group = wgpuDeviceCreateBindGroup(ctx->device, &sbgd);
    wgpuBindGroupLayoutRelease(sbgl);

    uint8_t white[4] = {255, 255, 255, 255};
    set_color_pixels(ctx, white, 1, 1, 4);
    WGPUSamplerDescriptor color_samp = {0};
    color_samp.addressModeU = color_samp.addressModeV = WGPUAddressMode_Repeat;
    color_samp.addressModeW = WGPUAddressMode_ClampToEdge;
    color_samp.magFilter = color_samp.minFilter = WGPUFilterMode_Linear;
    color_samp.mipmapFilter = WGPUMipmapFilterMode_Linear;
    color_samp.lodMaxClamp = 32.0f;
    color_samp.maxAnisotropy = 1;
    ctx->color_sampler = wgpuDeviceCreateSampler(ctx->device, &color_samp);
    bind_scene_resources(ctx);
    wgpuShaderModuleRelease(shader);

    if (ctx->offscreen) {
        WGPUTextureDescriptor cd = {0};
        cd.size = (WGPUExtent3D){width, height, 1};
        cd.format = ctx->format;
        cd.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
        cd.dimension = WGPUTextureDimension_2D;
        cd.mipLevelCount = 1;
        cd.sampleCount = 1;
        ctx->capture_texture = wgpuDeviceCreateTexture(ctx->device, &cd);
        if (!ctx->capture_texture) { free(ctx); return 0; }
        ctx->capture_view = wgpuTextureCreateView(ctx->capture_texture, NULL);
        if (!ctx->capture_view) { wgpuTextureRelease(ctx->capture_texture); free(ctx); return 0; }
    }

    ctx->ok = 1;
    return (uint64_t)(uintptr_t)ctx;
}

int32_t sculta_wgpu_set_texture(uint64_t ctx_ptr, const uint8_t *path, size_t path_len) {
    WgpuCtx *ctx = (WgpuCtx *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->ok || !path || path_len == 0) return -1;
    char *name = (char*)malloc(path_len + 1);
    if (!name) return -1;
    memcpy(name, path, path_len); name[path_len] = 0;
    SDL_Surface *loaded = SDL_LoadBMP(name);
    free(name);
    if (!loaded) return -1;
    SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(loaded);
    if (!rgba) return -1;
    int ok = set_color_pixels(ctx, rgba->pixels, (uint32_t)rgba->w, (uint32_t)rgba->h, (uint32_t)rgba->pitch);
    SDL_DestroySurface(rgba);
    if (!ok) return -1;
    bind_scene_resources(ctx);
    return 0;
}

int32_t sculta_wgpu_render_frame(uint64_t ctx_ptr, float angle) {
    WgpuCtx *ctx = (WgpuCtx *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->ok) return -1;

    Uniforms u;
    build_mvp(u.m, u.model, u.light_mvp, ctx->radius, (float)ctx->width/(float)ctx->height, angle);
    u.light[0]=0.4f; u.light[1]=-0.3f; u.light[2]=0.8f; u.light[3]=0.42f;
    wgpuQueueWriteBuffer(ctx->queue, ctx->uniform_buf, 0, &u, sizeof(u));

    WGPUTextureView view = NULL;
    WGPUTexture st_texture = NULL;
    if (ctx->offscreen) {
        view = wgpuTextureCreateView(ctx->capture_texture, NULL);
        if (!view) return -2;
    } else {
        WGPUSurfaceTexture st = {0};
        wgpuSurfaceGetCurrentTexture(ctx->surface, &st);
        if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
            st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
            return -2;
        }
        view = wgpuTextureCreateView(st.texture, NULL);
        st_texture = st.texture;
    }

    WGPURenderPassColorAttachment color = {0};
    color.view = view;
    color.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    color.loadOp = WGPULoadOp_Clear;
    color.storeOp = WGPUStoreOp_Store;
    color.clearValue = (WGPUColor){0.08, 0.09, 0.12, 1.0};

    WGPURenderPassDepthStencilAttachment depthAtt = {0};
    depthAtt.view = ctx->depth_view;
    depthAtt.depthLoadOp = WGPULoadOp_Clear;
    depthAtt.depthStoreOp = WGPUStoreOp_Store;
    depthAtt.depthClearValue = 1.0f;

    WGPURenderPassDescriptor rp = {0};
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &color;
    rp.depthStencilAttachment = &depthAtt;

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(ctx->device, NULL);
    WGPURenderPassDepthStencilAttachment shadow_att = {0};
    shadow_att.view = ctx->shadow_view;
    shadow_att.depthLoadOp = WGPULoadOp_Clear;
    shadow_att.depthStoreOp = WGPUStoreOp_Store;
    shadow_att.depthClearValue = 1.0f;
    WGPURenderPassDescriptor shadow_rp = {0};
    shadow_rp.depthStencilAttachment = &shadow_att;
    WGPURenderPassEncoder shadow_pass = wgpuCommandEncoderBeginRenderPass(encoder, &shadow_rp);
    wgpuRenderPassEncoderSetPipeline(shadow_pass, ctx->shadow_pipeline);
    wgpuRenderPassEncoderSetBindGroup(shadow_pass, 0, ctx->shadow_group, 0, NULL);
    wgpuRenderPassEncoderSetVertexBuffer(shadow_pass, 0, ctx->vertex_buf, 0, (uint64_t)ctx->vertex_count * sizeof(Vertex));
    wgpuRenderPassEncoderDraw(shadow_pass, ctx->vertex_count, 1, 0, 0);
    wgpuRenderPassEncoderEnd(shadow_pass);
    wgpuRenderPassEncoderRelease(shadow_pass);
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &rp);
    wgpuRenderPassEncoderSetPipeline(pass, ctx->pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, ctx->bind_group, 0, NULL);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, ctx->vertex_buf, 0, (uint64_t)ctx->vertex_count * sizeof(Vertex));
    wgpuRenderPassEncoderDraw(pass, ctx->vertex_count, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(encoder, NULL);
    wgpuQueueSubmit(ctx->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(encoder);
    wgpuTextureViewRelease(view);
    if (!ctx->offscreen) {
        wgpuSurfacePresent(ctx->surface);
        wgpuTextureRelease(st_texture);
    }
    return 0;
}

uint64_t sculta_wgpu_init(uint64_t window_ptr, uint32_t width, uint32_t height, const float *vertices, size_t floats_count) {
    uint32_t vertex_count = (uint32_t)(floats_count / 12);
    return sculta_wgpu_init_with_verts(window_ptr, width, height, (const Vertex*)vertices, vertex_count);
}

uint64_t sculta_wgpu_init_obj(uint64_t window_ptr, uint32_t width, uint32_t height, const uint8_t *path, size_t path_len) {
    char buf[1024];
    size_t n = path_len < 1023 ? path_len : 1023;
    memcpy(buf, path, n); buf[n] = 0;
    uint32_t count = 0;
    Vertex *verts = load_obj_mesh(buf, &count);
    if (!verts) return 0;
    uint64_t ctx = sculta_wgpu_init_with_verts(window_ptr, width, height, verts, count);
    free(verts);
    return ctx;
}

uint64_t sculta_wgpu_offscreen_init(uint32_t width, uint32_t height, const float *vertices, size_t floats_count) {
    uint32_t vertex_count = (uint32_t)(floats_count / 12);
    return sculta_wgpu_init_with_verts(0, width, height, (const Vertex*)vertices, vertex_count);
}

typedef struct { int done; int ok; } MapState;
static void on_map(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata1, void* userdata2) {
    (void)message; (void)userdata2;
    MapState *s = (MapState*)userdata1;
    s->ok = (status == WGPUMapAsyncStatus_Success);
    s->done = 1;
}

int32_t sculta_wgpu_capture(uint64_t ctx_ptr, float angle, const uint8_t *path, size_t path_len) {
    WgpuCtx *ctx = (WgpuCtx *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->ok || !ctx->offscreen || !path || path_len == 0) return -1;
    if (sculta_wgpu_render_frame(ctx_ptr, angle) != 0) return -2;

    uint32_t width = ctx->width, height = ctx->height;
    uint32_t bytes_per_row = ((width * 4 + 255) / 256) * 256;
    uint64_t size = (uint64_t)bytes_per_row * height;
    WGPUBufferDescriptor bd = {0};
    bd.size = size;
    bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    WGPUBuffer readback = wgpuDeviceCreateBuffer(ctx->device, &bd);
    if (!readback) return -3;

    WGPUTexelCopyTextureInfo src = {0};
    src.texture = ctx->capture_texture;
    src.mipLevel = 0;
    src.origin = (WGPUOrigin3D){0, 0, 0};
    src.aspect = WGPUTextureAspect_All;
    WGPUTexelCopyBufferInfo dst = {0};
    dst.buffer = readback;
    dst.layout.offset = 0;
    dst.layout.bytesPerRow = bytes_per_row;
    dst.layout.rowsPerImage = height;
    WGPUExtent3D extent = {width, height, 1};
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(ctx->device, NULL);
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &extent);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(ctx->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);

    MapState ms = {0, 0};
    WGPUBufferMapCallbackInfo mcb = {0};
    mcb.mode = WGPUCallbackMode_AllowProcessEvents;
    mcb.callback = on_map;
    mcb.userdata1 = &ms;
    (void)wgpuBufferMapAsync(readback, WGPUMapMode_Read, 0, size, mcb);
    for (int i = 0; i < 2000 && !ms.done; i++) { wgpuInstanceProcessEvents(ctx->instance); SDL_Delay(1); }
    if (!ms.done || !ms.ok) { wgpuBufferRelease(readback); return -4; }

    const uint8_t *pixels = (const uint8_t*)wgpuBufferGetMappedRange(readback, 0, size);
    if (!pixels) { wgpuBufferUnmap(readback); wgpuBufferRelease(readback); return -5; }
    uint8_t *rgba = (uint8_t*)malloc((size_t)width * height * 4);
    if (!rgba) { wgpuBufferUnmap(readback); wgpuBufferRelease(readback); return -6; }
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t *row = pixels + (size_t)y * bytes_per_row;
        uint8_t *out = rgba + (size_t)y * width * 4;
        for (uint32_t x = 0; x < width; x++) {
            out[x * 4 + 0] = row[x * 4 + 2];
            out[x * 4 + 1] = row[x * 4 + 1];
            out[x * 4 + 2] = row[x * 4 + 0];
            out[x * 4 + 3] = 255;
        }
    }
    wgpuBufferUnmap(readback);
    wgpuBufferRelease(readback);

    char *name = (char*)malloc(path_len + 1);
    if (!name) { free(rgba); return -7; }
    memcpy(name, path, path_len); name[path_len] = 0;
    FILE *f = fopen(name, "wb");
    free(name);
    if (!f) { free(rgba); return -8; }
    size_t written = fwrite(rgba, 1, (size_t)width * height * 4, f);
    fclose(f);
    free(rgba);
    return written == (size_t)width * height * 4 ? 0 : -9;
}

int32_t sculta_wgpu_render_clear(uint64_t ctx_ptr, float r, float g, float b, float a) {
    WgpuCtx *ctx = (WgpuCtx *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->ok) return -1;
    WGPUSurfaceTexture st = {0};
    wgpuSurfaceGetCurrentTexture(ctx->surface, &st);
    if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal && st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) return -2;
    WGPUTextureView view = wgpuTextureCreateView(st.texture, NULL);
    WGPURenderPassColorAttachment color = {0};
    color.view = view; color.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    color.loadOp = WGPULoadOp_Clear; color.storeOp = WGPUStoreOp_Store;
    color.clearValue = (WGPUColor){r,g,b,a};
    WGPURenderPassDescriptor rp = {0}; rp.colorAttachmentCount = 1; rp.colorAttachments = &color;
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(ctx->device, NULL);
    WGPURenderPassDepthStencilAttachment shadow_att = {0};
    shadow_att.view = ctx->shadow_view;
    shadow_att.depthLoadOp = WGPULoadOp_Clear;
    shadow_att.depthStoreOp = WGPUStoreOp_Store;
    shadow_att.depthClearValue = 1.0f;
    WGPURenderPassDescriptor shadow_rp = {0};
    shadow_rp.depthStencilAttachment = &shadow_att;
    WGPURenderPassEncoder shadow_pass = wgpuCommandEncoderBeginRenderPass(encoder, &shadow_rp);
    wgpuRenderPassEncoderSetPipeline(shadow_pass, ctx->shadow_pipeline);
    wgpuRenderPassEncoderSetBindGroup(shadow_pass, 0, ctx->shadow_group, 0, NULL);
    wgpuRenderPassEncoderSetVertexBuffer(shadow_pass, 0, ctx->vertex_buf, 0, (uint64_t)ctx->vertex_count * sizeof(Vertex));
    wgpuRenderPassEncoderDraw(shadow_pass, ctx->vertex_count, 1, 0, 0);
    wgpuRenderPassEncoderEnd(shadow_pass);
    wgpuRenderPassEncoderRelease(shadow_pass);
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &rp);
    wgpuRenderPassEncoderEnd(pass); wgpuRenderPassEncoderRelease(pass);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(encoder, NULL);
    wgpuQueueSubmit(ctx->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd); wgpuCommandEncoderRelease(encoder); wgpuTextureViewRelease(view);
    wgpuSurfacePresent(ctx->surface); wgpuTextureRelease(st.texture);
    return 0;
}

void sculta_wgpu_shutdown(uint64_t ctx_ptr) {
    WgpuCtx *ctx = (WgpuCtx *)(uintptr_t)ctx_ptr;
    if (!ctx) return;
    if (ctx->capture_view) wgpuTextureViewRelease(ctx->capture_view);
    if (ctx->capture_texture) wgpuTextureRelease(ctx->capture_texture);
    if (ctx->color_view) wgpuTextureViewRelease(ctx->color_view);
    if (ctx->color_texture) wgpuTextureRelease(ctx->color_texture);
    if (ctx->color_sampler) wgpuSamplerRelease(ctx->color_sampler);
    if (ctx->shadow_group) wgpuBindGroupRelease(ctx->shadow_group);
    if (ctx->shadow_pipeline) wgpuRenderPipelineRelease(ctx->shadow_pipeline);
    if (ctx->shadow_view) wgpuTextureViewRelease(ctx->shadow_view);
    if (ctx->shadow_texture) wgpuTextureRelease(ctx->shadow_texture);
    if (ctx->shadow_sampler) wgpuSamplerRelease(ctx->shadow_sampler);
    if (ctx->bind_group) wgpuBindGroupRelease(ctx->bind_group);
    if (ctx->depth_view) wgpuTextureViewRelease(ctx->depth_view);
    if (ctx->depth_texture) wgpuTextureRelease(ctx->depth_texture);
    if (ctx->pipeline) wgpuRenderPipelineRelease(ctx->pipeline);
    if (ctx->uniform_buf) wgpuBufferRelease(ctx->uniform_buf);
    if (ctx->vertex_buf) wgpuBufferRelease(ctx->vertex_buf);
    if (ctx->queue) wgpuQueueRelease(ctx->queue);
    if (ctx->device) wgpuDeviceRelease(ctx->device);
    if (ctx->adapter) wgpuAdapterRelease(ctx->adapter);
    if (ctx->surface) wgpuSurfaceRelease(ctx->surface);
    if (ctx->instance) wgpuInstanceRelease(ctx->instance);
    free(ctx);
}

uint32_t sculta_wgpu_probe(void) {
    WGPUInstance instance = wgpuCreateInstance(NULL);
    if (!instance) return 0;
    wgpuInstanceRelease(instance);
    return 1;
}

const char *sculta_wgpu_backend_name(void) {
#if defined(__APPLE__)
    return "metal";
#elif defined(_WIN32)
    return "dx12/vulkan";
#else
    return "vulkan";
#endif
}
