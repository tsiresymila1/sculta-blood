#include <SDL3/SDL.h>
#include <stdint.h>
#include <stddef.h>

int32_t sculta_sdl_init_video(void) {
    if (!SDL_Init(SDL_INIT_VIDEO)) return -1;
    return 0;
}

void sculta_sdl_quit(void) {
    SDL_Quit();
}

uint64_t sculta_create_window(const char *title, int32_t w, int32_t h) {
    SDL_Window *win = SDL_CreateWindow(title, w, h, 0);
    return (uint64_t)(uintptr_t)win;
}

void sculta_destroy_window(uint64_t win) {
    if (win) SDL_DestroyWindow((SDL_Window *)(uintptr_t)win);
}

uint64_t sculta_create_renderer(uint64_t win) {
    SDL_Renderer *ren = SDL_CreateRenderer((SDL_Window *)(uintptr_t)win, NULL);
    return (uint64_t)(uintptr_t)ren;
}

void sculta_destroy_renderer(uint64_t ren) {
    if (ren) SDL_DestroyRenderer((SDL_Renderer *)(uintptr_t)ren);
}

uint64_t sculta_create_texture(uint64_t ren, int32_t w, int32_t h) {
    SDL_Texture *tex = SDL_CreateTexture((SDL_Renderer *)(uintptr_t)ren,
        SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    return (uint64_t)(uintptr_t)tex;
}

void sculta_destroy_texture(uint64_t tex) {
    if (tex) SDL_DestroyTexture((SDL_Texture *)(uintptr_t)tex);
}

int32_t sculta_update_texture(uint64_t tex, const uint8_t *pixels, size_t len, int32_t pitch) {
    (void)len;
    if (!SDL_UpdateTexture((SDL_Texture *)(uintptr_t)tex, NULL, pixels, pitch)) return -1;
    return 0;
}

int32_t sculta_render_clear(uint64_t ren) {
    if (!SDL_RenderClear((SDL_Renderer *)(uintptr_t)ren)) return -1;
    return 0;
}

int32_t sculta_render_texture(uint64_t ren, uint64_t tex) {
    if (!SDL_RenderTexture((SDL_Renderer *)(uintptr_t)ren, (SDL_Texture *)(uintptr_t)tex, NULL, NULL)) return -1;
    return 0;
}

void sculta_render_present(uint64_t ren) {
    SDL_RenderPresent((SDL_Renderer *)(uintptr_t)ren);
}

int32_t sculta_poll_quit(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) return 1;
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE) return 1;
    }
    return 0;
}

// returns bitmask: 1=quit,2=left,4=right,8=up,16=down,32=space
int32_t sculta_poll_input(void) {
    SDL_Event e;
    int mask = 0;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) mask |= 1;
        if (e.type == SDL_EVENT_KEY_DOWN) {
            if (e.key.key == SDLK_ESCAPE) mask |= 1;
            if (e.key.key == SDLK_LEFT) mask |= 2;
            if (e.key.key == SDLK_RIGHT) mask |= 4;
            if (e.key.key == SDLK_UP) mask |= 8;
            if (e.key.key == SDLK_DOWN) mask |= 16;
            if (e.key.key == SDLK_SPACE) mask |= 32;
        }
    }
    const bool *ks = SDL_GetKeyboardState(NULL);
    if (ks[SDL_SCANCODE_LEFT]) mask |= 2;
    if (ks[SDL_SCANCODE_RIGHT]) mask |= 4;
    if (ks[SDL_SCANCODE_UP]) mask |= 8;
    if (ks[SDL_SCANCODE_DOWN]) mask |= 16;
    return mask;
}

void sculta_delay(uint32_t ms) {
    SDL_Delay(ms);
}

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

static void wr_u32(FILE *f, uint32_t v){ fputc(v&255,f); fputc((v>>8)&255,f); fputc((v>>16)&255,f); fputc((v>>24)&255,f); }
static void wr_bytes(FILE *f, const void* p, size_t n){ fwrite(p,1,n,f); }
static void pad4(FILE *f, size_t n, int ch){ while(n%4){ fputc(ch,f); n++; } }

int32_t sculta_export_glb(const uint8_t *path, size_t path_len, const float *pos, size_t pos_floats, const uint32_t *idx, size_t idx_count) {
    char pbuf[1024]; size_t n = path_len<1023?path_len:1023; memcpy(pbuf,path,n); pbuf[n]=0;
    FILE *f = fopen(pbuf, "wb"); if(!f) return -1;
    uint32_t vert_count = (uint32_t)(pos_floats/3);
    if (!vert_count || pos_floats % 3 || idx_count % 3) { fclose(f); return -1; }
    float lo[3] = {pos[0], pos[1], pos[2]}, hi[3] = {pos[0], pos[1], pos[2]};
    for (size_t i=0; i<pos_floats; i++) {
        size_t axis=i%3;
        if (pos[i]<lo[axis]) lo[axis]=pos[i];
        if (pos[i]>hi[axis]) hi[axis]=pos[i];
    }
    size_t pos_bytes = pos_floats * 4;
    size_t idx_bytes = idx_count * 4;
    size_t bin_len = pos_bytes + idx_bytes;
    char json[2048];
    int jn = snprintf(json,sizeof(json),
        "{\"asset\":{\"version\":\"2.0\",\"generator\":\"sculta-blood\"},"
        "\"buffers\":[{\"byteLength\":%u}],"
        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":%u,\"target\":34962},"
        "{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u,\"target\":34963}],"
        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":%u,\"type\":\"VEC3\",\"min\":[%.9g,%.9g,%.9g],\"max\":[%.9g,%.9g,%.9g]},"
        "{\"bufferView\":1,\"componentType\":5125,\"count\":%u,\"type\":\"SCALAR\"}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}],"
        "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}],\"scene\":0}",
        (unsigned)bin_len,(unsigned)pos_bytes,(unsigned)pos_bytes,(unsigned)idx_bytes,(unsigned)vert_count,lo[0],lo[1],lo[2],hi[0],hi[1],hi[2],(unsigned)idx_count);
    size_t json_len = (size_t)jn; size_t json_pad = (4 - (json_len%4))%4; size_t bin_pad = (4-(bin_len%4))%4;
    uint32_t total = 12 + 8 + (uint32_t)(json_len+json_pad) + 8 + (uint32_t)(bin_len+bin_pad);
    wr_bytes(f,"glTF",4); wr_u32(f,2); wr_u32(f,total);
    wr_u32(f,(uint32_t)(json_len+json_pad)); wr_bytes(f,"JSON",4); wr_bytes(f,json,json_len); pad4(f,json_len,' ');
    wr_u32(f,(uint32_t)(bin_len+bin_pad)); wr_bytes(f,"BIN\0",4); wr_bytes(f,pos,pos_bytes); wr_bytes(f,idx,idx_bytes); pad4(f,bin_len,0);
    fclose(f); return 0;
}

static void stl_write_f32(FILE *f, float v){ fwrite(&v,4,1,f); }

static uint32_t crc32buf(const uint8_t* d, size_t n){ uint32_t c=0xFFFFFFFFu; for(size_t i=0;i<n;i++){ c^=d[i]; for(int k=0;k<8;k++) c=(c>>1)^(0xEDB88320u & (-(int)(c&1))); } return c^0xFFFFFFFFu; }
static void zip_store(FILE*f,const char*name,const uint8_t*data,size_t len,uint32_t*crc,uint32_t*off,size_t*sz){
    *crc=crc32buf(data,len); *off=(uint32_t)ftell(f); uint16_t nlen=(uint16_t)strlen(name);
    wr_u32(f,0x04034b50); uint16_t v=20,m=0,met=0; fwrite(&v,2,1,f); fwrite(&m,2,1,f); fwrite(&met,2,1,f); uint16_t t=0,d=0x21; fwrite(&t,2,1,f); fwrite(&d,2,1,f);
    wr_u32(f,*crc); wr_u32(f,(uint32_t)len); wr_u32(f,(uint32_t)len); fwrite(&nlen,2,1,f); uint16_t ex=0; fwrite(&ex,2,1,f); fwrite(name,1,nlen,f); fwrite(data,1,len,f);
    *sz = 30 + nlen + len;
}
static void zip_cd(FILE*f,const char*name,uint32_t crc,uint32_t off,uint32_t len){
    uint16_t nlen=(uint16_t)strlen(name); wr_u32(f,0x02014b50); uint16_t ver=20,vn=20,m=0,met=0; fwrite(&ver,2,1,f); fwrite(&vn,2,1,f); fwrite(&m,2,1,f); fwrite(&met,2,1,f);
    uint16_t t=0,d=0x21; fwrite(&t,2,1,f); fwrite(&d,2,1,f); wr_u32(f,crc); wr_u32(f,len); wr_u32(f,len); fwrite(&nlen,2,1,f); uint16_t ex=0,cmt=0,ds=0,ia=0; uint32_t ea=0; fwrite(&ex,2,1,f); fwrite(&cmt,2,1,f); fwrite(&ds,2,1,f); fwrite(&ia,2,1,f); fwrite(&ea,4,1,f); wr_u32(f,off); fwrite(name,1,nlen,f);
}

int32_t sculta_export_3mf(const uint8_t *path, size_t path_len, const float *pos, size_t pos_floats, const uint32_t *idx, size_t idx_count) {
    char pbuf[1024]; size_t n = path_len<1023?path_len:1023; memcpy(pbuf,path,n); pbuf[n]=0;
    FILE *f=fopen(pbuf,"wb"); if(!f) return -1;
    const char *ct = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/></Types>";
    const char *rels = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>";
    size_t vcount = pos_floats / 3, tcount = idx_count / 3;
    if (pos_floats % 3 || idx_count % 3 || vcount == 0 ||
        vcount > (SIZE_MAX - 1024) / 96 || tcount > (SIZE_MAX - 1024 - vcount * 96) / 96) { fclose(f); return -1; }
    size_t capacity = 1024 + (vcount + tcount) * 96;
    if (capacity > UINT32_MAX) { fclose(f); return -1; }
    char *model = (char*)malloc(capacity);
    if (!model) { fclose(f); return -1; }
    size_t off = 0;
    int written = snprintf(model, capacity, "<?xml version=\"1.0\" encoding=\"UTF-8\"?><model unit=\"meter\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\"><resources><object id=\"1\" type=\"model\"><mesh><vertices>");
    if (written < 0 || (size_t)written >= capacity) { free(model); fclose(f); return -1; }
    off = (size_t)written;
    for (size_t i=0; i<vcount; i++) {
        written = snprintf(model+off, capacity-off, "<vertex x=\"%.9g\" y=\"%.9g\" z=\"%.9g\"/>", pos[i*3], pos[i*3+1], pos[i*3+2]);
        if (written < 0 || (size_t)written >= capacity-off) { free(model); fclose(f); return -1; }
        off += (size_t)written;
    }
    written = snprintf(model+off, capacity-off, "</vertices><triangles>");
    if (written < 0 || (size_t)written >= capacity-off) { free(model); fclose(f); return -1; }
    off += (size_t)written;
    for (size_t t=0; t<tcount; t++) {
        written = snprintf(model+off, capacity-off, "<triangle v1=\"%u\" v2=\"%u\" v3=\"%u\"/>", idx[t*3], idx[t*3+1], idx[t*3+2]);
        if (written < 0 || (size_t)written >= capacity-off) { free(model); fclose(f); return -1; }
        off += (size_t)written;
    }
    written = snprintf(model+off, capacity-off, "</triangles></mesh></object></resources><build><item objectid=\"1\"/></build></model>");
    if (written < 0 || (size_t)written >= capacity-off) { free(model); fclose(f); return -1; }
    off += (size_t)written;
    uint32_t c1,c2,c3,o1,o2,o3; size_t s1,s2,s3;
    zip_store(f,"[Content_Types].xml",(uint8_t*)ct,strlen(ct),&c1,&o1,&s1);
    zip_store(f,"_rels/.rels",(uint8_t*)rels,strlen(rels),&c2,&o2,&s2);
    zip_store(f,"3D/3dmodel.model",(uint8_t*)model,strlen(model),&c3,&o3,&s3);
    uint32_t cd_off=(uint32_t)ftell(f);
    zip_cd(f,"[Content_Types].xml",c1,o1,(uint32_t)strlen(ct)); zip_cd(f,"_rels/.rels",c2,o2,(uint32_t)strlen(rels)); zip_cd(f,"3D/3dmodel.model",c3,o3,(uint32_t)strlen(model));
    uint32_t cd_size=(uint32_t)ftell(f)-cd_off; wr_u32(f,0x06054b50); uint16_t z=0; fwrite(&z,2,1,f); fwrite(&z,2,1,f); uint16_t n3=3; fwrite(&n3,2,1,f); fwrite(&n3,2,1,f); wr_u32(f,cd_size); wr_u32(f,cd_off); fwrite(&z,2,1,f);
    free(model);
    int failed = ferror(f);
    if (fclose(f) != 0) failed = 1;
    return failed ? -1 : 0;
}
int32_t sculta_export_stl_bin(const uint8_t *path, size_t path_len, const float *pos, size_t pos_floats, const uint32_t *idx, size_t idx_count) {
    char pbuf[1024]; size_t n = path_len<1023?path_len:1023; memcpy(pbuf,path,n); pbuf[n]=0;
    FILE *f=fopen(pbuf,"wb"); if(!f) return -1;
    uint8_t header[80]={0}; memcpy(header,"sculta-blood",12); fwrite(header,1,80,f);
    uint32_t tri=(uint32_t)(idx_count/3); wr_u32(f,tri);
    for(uint32_t t=0;t<tri;t++){
        uint32_t i0=idx[t*3],i1=idx[t*3+1],i2=idx[t*3+2];
        float *p0=(float*)&pos[i0*3], *p1=(float*)&pos[i1*3], *p2=(float*)&pos[i2*3];
        float ux=p1[0]-p0[0],uy=p1[1]-p0[1],uz=p1[2]-p0[2], wx=p2[0]-p0[0],wy=p2[1]-p0[1],wz=p2[2]-p0[2];
        float nx=uy*wz-uz*wy, ny=uz*wx-ux*wz, nz=ux*wy-uy*wx; float l=sqrtf(nx*nx+ny*ny+nz*nz); if(l>0){nx/=l;ny/=l;nz/=l;}
        stl_write_f32(f,nx); stl_write_f32(f,ny); stl_write_f32(f,nz);
        stl_write_f32(f,p0[0]); stl_write_f32(f,p0[1]); stl_write_f32(f,p0[2]);
        stl_write_f32(f,p1[0]); stl_write_f32(f,p1[1]); stl_write_f32(f,p1[2]);
        stl_write_f32(f,p2[0]); stl_write_f32(f,p2[1]); stl_write_f32(f,p2[2]);
        uint16_t attr=0; fwrite(&attr,2,1,f);
    }
    fclose(f); return 0;
}
