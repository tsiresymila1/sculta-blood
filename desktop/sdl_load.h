/* SDL is called through pointers looked up at run time, so that the program
   starts without it. */
#pragma once
#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

void *sculta_sdl_symbol(const char *name);
#define SDL_CALL(f) ((__typeof__(&f))sculta_sdl_symbol(#f))

#define SDL_CreateWindow(...) SDL_CALL(SDL_CreateWindow)(__VA_ARGS__)
#define SDL_DestroyWindow(...) SDL_CALL(SDL_DestroyWindow)(__VA_ARGS__)
#define SDL_GetKeyboardState(...) SDL_CALL(SDL_GetKeyboardState)(__VA_ARGS__)
#define SDL_GetNumberProperty(...) SDL_CALL(SDL_GetNumberProperty)(__VA_ARGS__)
#define SDL_GetPointerProperty(...) SDL_CALL(SDL_GetPointerProperty)(__VA_ARGS__)
#define SDL_GetWindowProperties(...) SDL_CALL(SDL_GetWindowProperties)(__VA_ARGS__)
#define SDL_GetWindowSizeInPixels(...) SDL_CALL(SDL_GetWindowSizeInPixels)(__VA_ARGS__)
#define SDL_Init(...) SDL_CALL(SDL_Init)(__VA_ARGS__)
#define SDL_PollEvent(...) SDL_CALL(SDL_PollEvent)(__VA_ARGS__)
#define SDL_Quit(...) SDL_CALL(SDL_Quit)(__VA_ARGS__)
#define SDL_Delay(...) SDL_CALL(SDL_Delay)(__VA_ARGS__)
#define SDL_Metal_CreateView(...) SDL_CALL(SDL_Metal_CreateView)(__VA_ARGS__)
#define SDL_Metal_GetLayer(...) SDL_CALL(SDL_Metal_GetLayer)(__VA_ARGS__)
#define SDL_Metal_DestroyView(...) SDL_CALL(SDL_Metal_DestroyView)(__VA_ARGS__)
