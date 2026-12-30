/* The pictures of the games, loaded in the background. GPL-2.0-or-later */
#ifndef ART_H
#define ART_H
#include "gfx.h"
#include "library.h"
#define BG_W 384		/* larger than the screen, so that it can drift */
#define BG_H 256
#define ART_BOX 114		/* boxes and logos fit into these sizes */
#define ART_LOGO_W 224
#define ART_LOGO_H 56

typedef struct {
	tex_t *bg, *box, *logo;	/* 0 until loaded; games without a picture get one made up */
	uint16_t accent;		/* a lively colour of the box */
	double since_bg, since_box, since_logo;	/* when they appeared */
} art_t;

void art_open(const game_t *games, int count, const char *cache_dir, bool ring);
/* Call once per frame: what to load first. keep: a background that must not be unloaded, or -1 */
void art_focus(int sel, int keep);
/* Pictures stay valid between art_lock() and art_unlock() */
void art_lock(void);
void art_unlock(void);
const art_t *art_of(int i);
#endif
