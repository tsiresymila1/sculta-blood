#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdint.h>

int32_t sculta_sdl_init_video(void) { return SDL_Init(SDL_INIT_VIDEO) ? 0 : -1; }

void sculta_sdl_quit(void) { SDL_Quit(); }

uint64_t sculta_create_window(const char *title, int32_t w, int32_t h) {
    return (uint64_t)(uintptr_t)SDL_CreateWindow(title, w, h, SDL_WINDOW_HIGH_PIXEL_DENSITY);
}

void sculta_destroy_window(uint64_t win) {
    if (win) SDL_DestroyWindow((SDL_Window *)(uintptr_t)win);
}

/* Collects input since the last call into out:
   [quit, orbit, tilt, zoom, toggle spin], angles in radians. */
void sculta_poll_view(float *out, size_t n) {
    if (n < 5) return;
    for (size_t i = 0; i < n; i++) out[i] = 0;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) out[0] = 1;
        if (e.type == SDL_EVENT_KEY_DOWN) {
            if (e.key.key == SDLK_ESCAPE) out[0] = 1;
            if (e.key.key == SDLK_SPACE && !e.key.repeat) out[4] = 1;
        }
        if (e.type == SDL_EVENT_MOUSE_WHEEL) out[3] += e.wheel.y * 0.1f;
        if (e.type == SDL_EVENT_MOUSE_MOTION && (e.motion.state & SDL_BUTTON_LMASK)) {
            out[1] -= e.motion.xrel * 0.008f;
            out[2] += e.motion.yrel * 0.008f;
        }
    }
    const bool *k = SDL_GetKeyboardState(NULL);
    if (k[SDL_SCANCODE_LEFT]) out[1] -= 0.04f;
    if (k[SDL_SCANCODE_RIGHT]) out[1] += 0.04f;
    if (k[SDL_SCANCODE_UP]) out[2] += 0.03f;
    if (k[SDL_SCANCODE_DOWN]) out[2] -= 0.03f;
    if (k[SDL_SCANCODE_EQUALS] || k[SDL_SCANCODE_KP_PLUS]) out[3] += 0.03f;
    if (k[SDL_SCANCODE_MINUS] || k[SDL_SCANCODE_KP_MINUS]) out[3] -= 0.03f;
}

void sculta_delay(uint32_t ms) { SDL_Delay(ms); }
