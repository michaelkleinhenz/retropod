/* Marked games, kept in .retropod/favorites.txt on the card, one per line. GPL-2.0-or-later */
#ifndef FAVORITES_H
#define FAVORITES_H
#include "library.h"
void favorites_load(const char *games_dir, game_t *games, int count);
void favorites_toggle(game_t *games, int count, int i);
/* Both write in the background, so that the picture does not stop */
void favorites_save(void);
void favorites_save_settings(void);
void favorites_wait(void);	/* until everything is on the card */
#endif
