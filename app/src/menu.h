#ifndef MENU_H
#define MENU_H
#include "ui.h"
#define THUMB_W 108
#define THUMB_H 72
#define SLOTS 5
typedef struct {
	const char *title;
	void (*render)(uint16_t *dst, int stride);	/* draws the picture behind the menu */
	/* In-game only, otherwise 0 */
	bool (*save)(int slot);
	bool (*load)(int slot);
	bool (*thumb)(int slot, uint16_t *px);		/* false: empty slot */
} menu_t;
/* Returns true if the player chose to quit the game */
bool menu_run(const menu_t *m);
#endif
