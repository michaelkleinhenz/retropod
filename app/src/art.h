/* The pictures of the games, loaded in the background. GPL-2.0-or-later */
#ifndef ART_H
#define ART_H
#include "gfx.h"
#include "library.h"
/* All of them in pixels */
#define BG_W (PX_W + 64 * U)	/* larger than the screen, so that it can drift */
#define BG_H (PX_H + 16 * U)
#define ART_BOX (114 * U)	/* boxes and logos fit into these sizes */
#define ART_LOGO_W (224 * U)
#define ART_LOGO_H (56 * U)

typedef struct {
	tex_t *bg, *box, *logo;	/* 0 until loaded; games without a picture get one made up */
	uint16_t accent;		/* a lively colour of the box */
	double since_bg, since_box, since_logo;	/* when they appeared */
} art_t;

void art_open(const game_t *games, int count, const char *cache_dir);
/* Which games stand on the shelf, in which order; ring: it goes round in circles */
void art_shelf(const int *order, int n, bool ring);
/* Call once per frame: what to load first. at: place on the shelf. keep: the game whose background that must not be unloaded, or -1 */
void art_focus(int at, int keep);
/* Pictures stay valid between art_lock() and art_unlock() */
void art_lock(void);
void art_unlock(void);
const art_t *art_of(int i);
#endif
