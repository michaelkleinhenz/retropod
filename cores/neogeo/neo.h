/* Neo Geo core of RetroPod, around GnGeo's machine, sound chip and protection code. GPL-2.0-or-later */
#ifndef NEO_H
#define NEO_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "SDL.h"

/* game.c */
bool game_load(const char *zip, const char *bios_dir, const char *cache_dir, bool home);
void game_unload(void);
void game_read_ahead(void);			/* once per frame: brings the next bit of the game into memory */
void say(int percent, const char *fmt, ...);	/* percent < 0: an error */

/* Large blocks of memory, as files on the card: a game may be larger than the memory */
void *big_malloc(size_t size);
void big_free(void *p);
void big_fail(void) __attribute__((noreturn));
void *big_memset(void *p, int c, size_t n);

/* cpu68k.c */
void cpu68k_map_bank(void);

/* cpuz80.c, sound.c */
void sound_reset(void);
void sound_advance(unsigned z80_cycles);	/* time for the sound chip's timers */

/* Save states: everything goes through mkstate_data(), into or out of a block of memory */
typedef struct { uint8_t *at, *end; } cursor_t;
#define STATE(x) mkstate_data((void *)c, &(x), sizeof(x), mode)
void cpu68k_state(cursor_t *c, int mode);
void cpuz80_state(cursor_t *c, int mode);
void sound_state(cursor_t *c, int mode);
#endif
