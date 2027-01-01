/*
 * Snapshots of the running game, to continue after the power switch. GPL-2.0-or-later
 *
 * The switch cuts the power without a warning, so they are taken all the time. Two files are
 * overwritten in turn, in place: whenever the power goes, the other one is complete.
 */
#ifndef RESUME_H
#define RESUME_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#define SNAP_W 160
#define SNAP_H 112
typedef struct {
	char magic[4];
	uint32_t number;	/* the higher one is newer */
	uint32_t size, stored;	/* of the state; zeros at its end are not stored */
	uint32_t sum, head_sum;	/* of the state, and of this head */
	int16_t x, y, w, h;	/* where the picture was on the screen */
	uint16_t picture[SNAP_W * SNAP_H];
	char rom[600];		/* empty: the last game was ended properly */
} snap_t;

/* The newest complete snapshot. state: if not 0, receives the state (free it). */
bool resume_read(const char *games_dir, snap_t *head, void **state);

/* For the player */
void resume_start(const char *games_dir, const char *rom, size_t size);
snap_t *resume_next(void **state);	/* to be filled in; 0 while the last one is still being written */
void resume_write(void);		/* writes it in the background */
void resume_wait(void);			/* until the last one is on the card */
void resume_end(void);			/* the game was ended: nothing to continue */
#endif
