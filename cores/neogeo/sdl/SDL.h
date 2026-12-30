/* The few things GnGeo's machine code takes from SDL. GPL-2.0-or-later */
#ifndef RETROPOD_SDL_H
#define RETROPOD_SDL_H
#include <stdint.h>
#include <stddef.h>
typedef uint8_t Uint8; typedef int8_t Sint8;
typedef uint16_t Uint16; typedef int16_t Sint16;
typedef uint32_t Uint32; typedef int32_t Sint32;
typedef uint64_t Uint64; typedef int64_t Sint64;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { int w, h, pitch; void *pixels; } SDL_Surface;
typedef struct SDL_Joystick SDL_Joystick;
typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef int SDL_Event;
#define SDL_NUM_SCANCODES 512
#define SDL_Swap16(x) __builtin_bswap16(x)
#define SDL_Swap32(x) __builtin_bswap32(x)
#define SDL_LockSurface(s) ((void)0)
#define SDL_UnlockSurface(s) ((void)0)
#define SDL_SetClipRect(s, r) ((void)(r))
int SDL_FillRect(SDL_Surface *s, const SDL_Rect *r, Uint32 color);
#endif
