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

typedef struct { float px,py,pz,nx,ny,nz,r,g,b; } Vertex;
typedef struct { float m[16]; float light[4]; } Uniforms;

typedef struct {
    WGPUInstance instance;
    WGPUSurface surface;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPUTextureFormat format;
    WGPURenderPipeline pipeline;
    WGPUBuffer vertex_buf;
    WGPUBuffer uniform_buf;
    WGPUBindGroup bind_group;
    WGPUTexture depth_texture;
    WGPUTextureView depth_view;
    uint32_t vertex_count;
    uint32_t width;
    uint32_t height;
    int ok;
} WgpuCtx;

static const char *WGSL =
"struct U { mvp: mat4x4f, light: vec4f };\n"
"@group(0) @binding(0) var<uniform> u: U;\n"
"struct VSIn { @location(0) pos: vec3f, @location(1) nor: vec3f, @location(2) col: vec3f };\n"
"struct VSOut { @builtin(position) p: vec4f, @location(0) n: vec3f, @location(1) col: vec3f };\n"
"@vertex fn vs_main(in: VSIn) -> VSOut { var o: VSOut; o.p = u.mvp * vec4f(in.pos, 1.0); o.n = in.nor; o.col = in.col; return o; }\n"
"@fragment fn fs_main(in: VSOut) -> @location(0) vec4f { let l = normalize(u.light.xyz); let nn = normalize(in.n); let nd = max(dot(nn,l), -dot(nn,l)*0.4); let shade = 0.18 + 0.82*nd; return vec4f(in.col * shade, 1.0); }\n";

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
    m[0]=f/aspect; m[5]=f; m[10]=(zfar+znear)/(znear-zfar); m[11]=-1.0f; m[14]=(2.0f*zfar*znear)/(znear-zfar);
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
    v[*n]=(Vertex){ax,ay,az,nx,ny,nz,0.88f,0.43f,0.27f}; (*n)++;
    v[*n]=(Vertex){bx,by,bz,nx,ny,nz,0.88f,0.43f,0.27f}; (*n)++;
    v[*n]=(Vertex){cx,cy,cz,nx,ny,nz,0.88f,0.43f,0.27f}; (*n)++;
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

static void build_mvp(float *out, float aspect, float angle) {
    float proj[16], view[16], ry[16], rx[16], model[16], tmp[16], tmp2[16];
    mat_perspective(proj, 0.9f, aspect, 0.1f, 100.0f);
    mat_lookat(view, 0.0f, -4.0f, 2.5f, 0.0f,0.0f,0.0f, 0.0f,0.0f,1.0f);
    mat_rot_y(ry, angle);
    mat_rot_x(rx, 0.5f);
    mat_mul(model, rx, ry);
    mat_mul(tmp, view, model);
    mat_mul(out, proj, tmp);
}

static uint64_t sculta_wgpu_init_with_verts(uint64_t window_ptr, uint32_t width, uint32_t height, const Vertex *vertices, uint32_t vertex_count) {
    WgpuCtx *ctx = (WgpuCtx*)calloc(1, sizeof(WgpuCtx));
    if (!ctx) return 0;
    ctx->width = width; ctx->height = height;

    ctx->instance = wgpuCreateInstance(NULL);
    if (!ctx->instance) { free(ctx); return 0; }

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

    WGPURequestAdapterOptions opts = {0};
    opts.compatibleSurface = ctx->surface;
    WGPURequestAdapterCallbackInfo cb = {0};
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.callback = on_adapter;
    cb.userdata1 = &ctx->adapter;
    (void)wgpuInstanceRequestAdapter(ctx->instance, &opts, cb);
    for (int i = 0; i < 1000 && ctx->adapter == NULL; i++) { wgpuInstanceProcessEvents(ctx->instance); SDL_Delay(1); }
    if (!ctx->adapter || ctx->adapter == (WGPUAdapter)(uintptr_t)1) { wgpuSurfaceRelease(ctx->surface); wgpuInstanceRelease(ctx->instance); free(ctx); return 0; }

    WGPURequestDeviceCallbackInfo dcb = {0};
    dcb.mode = WGPUCallbackMode_AllowProcessEvents;
    dcb.callback = on_device;
    dcb.userdata1 = &ctx->device;
    (void)wgpuAdapterRequestDevice(ctx->adapter, NULL, dcb);
    for (int i = 0; i < 1000 && ctx->device == NULL; i++) { wgpuInstanceProcessEvents(ctx->instance); SDL_Delay(1); }
    if (!ctx->device || ctx->device == (WGPUDevice)(uintptr_t)1) { wgpuAdapterRelease(ctx->adapter); wgpuSurfaceRelease(ctx->surface); wgpuInstanceRelease(ctx->instance); free(ctx); return 0; }

    ctx->queue = wgpuDeviceGetQueue(ctx->device);
    ctx->format = WGPUTextureFormat_BGRA8Unorm;

    WGPUSurfaceConfiguration config = {0};
    config.device = ctx->device;
    config.format = ctx->format;
    config.usage = WGPUTextureUsage_RenderAttachment;
    config.width = width; config.height = height;
    config.presentMode = WGPUPresentMode_Fifo;
    config.alphaMode = WGPUCompositeAlphaMode_Auto;
    wgpuSurfaceConfigure(ctx->surface, &config);

    // Mesh
    ctx->vertex_count = vertex_count;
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
    WGPUVertexAttribute attrs[3] = {0};
    attrs[0].format = WGPUVertexFormat_Float32x3; attrs[0].offset = 0; attrs[0].shaderLocation = 0;
    attrs[1].format = WGPUVertexFormat_Float32x3; attrs[1].offset = 12; attrs[1].shaderLocation = 1;
    attrs[2].format = WGPUVertexFormat_Float32x3; attrs[2].offset = 24; attrs[2].shaderLocation = 2;
    WGPUVertexBufferLayout vbl = {0};
    vbl.arrayStride = sizeof(Vertex);
    vbl.stepMode = WGPUVertexStepMode_Vertex;
    vbl.attributeCount = 3;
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

    // Bind group
    WGPUBindGroupLayout bgl = wgpuRenderPipelineGetBindGroupLayout(ctx->pipeline, 0);
    WGPUBindGroupEntry entry = {0};
    entry.binding = 0;
    entry.buffer = ctx->uniform_buf;
    entry.size = sizeof(Uniforms);
    WGPUBindGroupDescriptor bgd = {0};
    bgd.layout = bgl;
    bgd.entryCount = 1;
    bgd.entries = &entry;
    ctx->bind_group = wgpuDeviceCreateBindGroup(ctx->device, &bgd);
    wgpuBindGroupLayoutRelease(bgl);
    wgpuShaderModuleRelease(shader);

    ctx->ok = 1;
    return (uint64_t)(uintptr_t)ctx;
}

int32_t sculta_wgpu_render_frame(uint64_t ctx_ptr, float angle) {
    WgpuCtx *ctx = (WgpuCtx *)(uintptr_t)ctx_ptr;
    if (!ctx || !ctx->ok) return -1;

    Uniforms u;
    build_mvp(u.m, (float)ctx->width/(float)ctx->height, angle);
    u.light[0]=0.4f; u.light[1]=-0.3f; u.light[2]=0.8f; u.light[3]=0.0f;
    wgpuQueueWriteBuffer(ctx->queue, ctx->uniform_buf, 0, &u, sizeof(u));

    WGPUSurfaceTexture st = {0};
    wgpuSurfaceGetCurrentTexture(ctx->surface, &st);
    if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
        st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
        return -2;
    }
    WGPUTextureView view = wgpuTextureCreateView(st.texture, NULL);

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
    wgpuSurfacePresent(ctx->surface);
    wgpuTextureRelease(st.texture);
    return 0;
}

uint64_t sculta_wgpu_init(uint64_t window_ptr, uint32_t width, uint32_t height, const float *vertices, size_t floats_count) {
    uint32_t vertex_count = (uint32_t)(floats_count / 9);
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
