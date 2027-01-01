/* Pictures in motion: backgrounds, boxes in perspective, logos, glow. GPL-2.0-or-later
 * Everything draws into `screen`, a buffer in ordinary memory: blending in the display's own
 * memory would be many times slower. screen_show() copies it to the display. */
#ifndef GFX_H
#define GFX_H
#include "ui.h"

/* Colours RGB565, optional opacity, size in pixels. Boxes are stored column by column, all else row by row.
 * Everything below takes positions in units; a scale of 1 shows a picture pixel by pixel. */
typedef struct { int w, h; uint16_t *px; uint8_t *a; } tex_t;
tex_t *tex_new(int w, int h, bool alpha);
void tex_free(tex_t *t);

extern canvas_t screen;
void screen_show(void);

float clampf(float v, float lo, float hi);
float ease_out(float t);	/* 0..1, fast start */
float ease_in(float t);
float ease_both(float t);
float ease_back(float t);	/* overshoots a little */
static inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
/* Moves v towards goal, at most by step */
float approach(float v, float goal, float step);

uint16_t colour_scale(uint16_t c, int percent);
uint16_t colour_mix(uint16_t a, uint16_t b, int t);	/* t: 0..256 of b */

/* Fills the screen with a, blended with b (0..32), both from their offset on (pixels), and darkened
 * line by line towards `floor`: dark[y] 0..128, y in units. b may be 0. */
void gfx_background(const tex_t *a, int ax, int ay, const tex_t *b, int bx, int by, int t, const uint8_t *dark, uint16_t floor);
void gfx_glow(int cx, int cy, int rx, int ry, uint16_t color, int strength);	/* 0..256 */
void gfx_sprite(canvas_t *c, const tex_t *t, float cx, float cy, float scale, int alpha);
/* A picture without gaps between its rows, stretched to any size */
void gfx_picture(const uint16_t *px, int pw, int ph, float x, float y, float w, float h);
void gfx_round(canvas_t *c, int x, int y, int w, int h, int r, uint16_t color, int alpha);
int hint(int x, int y, const char *key, const char *what, uint16_t accent, int alpha);
void gfx_fade(uint16_t color, int alpha);
void gfx_span(uint16_t *d, int n, uint16_t color, uint32_t t);	/* n pixels towards one colour, t 0..32 */
/* A copy of the screen as seen through frosted glass */
void gfx_frost(uint16_t *dst, const uint16_t *src);

typedef struct {
	const tex_t *front, *back;	/* back 0: plain */
	uint16_t spine;
	float x, bottom;		/* middle and lower edge on the screen */
	float scale, turn;		/* turn in radians */
	int bright;			/* 0..32 */
	int reflect;			/* 0..32 */
	float shine;			/* light running over the front, 0..1; otherwise negative */
} box_t;
void gfx_box(const box_t *b);
#endif
