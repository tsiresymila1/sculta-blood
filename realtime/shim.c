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
