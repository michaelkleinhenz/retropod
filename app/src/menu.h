#ifndef MENU_H
#define MENU_H
#include "ui.h"
#define THUMB_W 108
#define THUMB_H 72
#define SLOTS 5
typedef struct {
	const char *title;
	uint16_t accent;
	/* Draws the picture behind the menu; 0: whatever is on the screen */
	void (*render)(uint16_t *dst, int stride);
	bool filter;					/* shelf only: offer settings.filter */
	void (*buttons)(void);				/* shelf only: learn the buttons */
	void (*usb)(void);				/* shelf only: show the card to a computer */
	/* In-game only, otherwise 0 */
	bool (*save)(int slot);
	bool (*load)(int slot);
	bool (*thumb)(int slot, uint16_t *px);		/* false: empty slot */
} menu_t;
/* Returns true if the player chose to quit the game */
bool menu_run(const menu_t *m);
#endif
