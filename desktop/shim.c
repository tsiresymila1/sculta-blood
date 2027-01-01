#include "sdl_load.h"
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

/* The window library, opened on first use: most commands need none. */
void *sculta_sdl_symbol(const char *name) {
#ifdef _WIN32
    static HMODULE lib;
    if (!lib) lib = LoadLibraryA("SDL3.dll");
    return lib ? (void *)GetProcAddress(lib, name) : NULL;
#else
    static void *lib;
    static const char *const names[] = {"libSDL3.0.dylib", "libSDL3.so.0", "/opt/homebrew/lib/libSDL3.0.dylib", "/usr/local/lib/libSDL3.0.dylib", "/usr/local/lib/libSDL3.so.0"};
    for (size_t i = 0; !lib && i < sizeof names / sizeof *names; i++) lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    return lib ? dlsym(lib, name) : NULL;
#endif
}

/* Replaces a file in one step: readers see the old bytes or the new ones, and
   so does the disk after a crash, though the last save may be lost. Keeps the
   access rights of an existing file; new ones belong to the user alone.
   Returns 0, or -1 when it cannot, or 1 where this is not offered. */
int32_t sculta_save(const uint8_t *name, size_t length, const uint8_t *data, size_t size) {
#ifdef _WIN32
    (void)name; (void)length; (void)data; (void)size;
    return 1;
#else
    if (memchr(name, 0, length)) return -1;
    /* The path, then the name of the new file beside it. */
    size_t room = length + 40;
    char *path = malloc(length + 1 + room);
    if (!path) return -1;
    memcpy(path, name, length);
    path[length] = 0;
    char *tmp = path + length + 1;
    int fd = -1;
    for (int i = 0; i < 100 && fd < 0; i++) {
        snprintf(tmp, room, "%s.tmp-%ld-%d", path, (long)getpid(), i);
        fd = open(tmp, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) { free(path); return -1; }
    struct stat old;
    int ok = 1;
    /* A link is replaced, so the rights of its target say nothing. */
    if (lstat(path, &old) == 0 && !S_ISLNK(old.st_mode)) ok = S_ISREG(old.st_mode) && fchmod(fd, old.st_mode & 0777) == 0;
    while (ok && size > 0) {
        ssize_t n = write(fd, data, size > 1 << 30 ? 1 << 30 : size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = 0; break; }
        data += n; size -= (size_t)n;
    }
#ifdef __APPLE__
    /* The data reaches the disk before the new name does. */
    if (ok && fcntl(fd, F_BARRIERFSYNC) != 0) ok = fsync(fd) == 0;
#else
    if (ok) ok = fdatasync(fd) == 0;
#endif
    if (close(fd) != 0) ok = 0;
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) unlink(tmp);
    free(path);
    return ok ? 0 : -1;
#endif
}

int32_t sculta_sdl_init_video(void) { return sculta_sdl_symbol("SDL_Init") && SDL_Init(SDL_INIT_VIDEO) ? 0 : -1; }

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
