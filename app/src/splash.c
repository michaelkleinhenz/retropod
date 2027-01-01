/* The startup picture: coloured pixels fly in and become the name. GPL-2.0-or-later */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "splash.h"

#define CELL 5
#define ROWS 9
#define COLS 55
static const char *const word[ROWS] = {
	"#####. ###### ###### #####. .####. #####. .####. #####.",
	"##..## ##.... ..##.. ##..## ##..## ##..## ##..## ##..##",
	"##..## ##.... ..##.. ##..## ##..## ##..## ##..## ##..##",
	"##..## ##.... ..##.. ##..## ##..## ##..## ##..## ##..##",
	"#####. #####. ..##.. #####. ##..## #####. ##..## ##..##",
	"##.##. ##.... ..##.. ##.##. ##..## ##.... ##..## ##..##",
	"##..## ##.... ..##.. ##..## ##..## ##.... ##..## ##..##",
	"##..## ##.... ..##.. ##..## ##..## ##.... ##..## ##..##",
	"##..## ###### ..##.. ##..## .####. ##.... .####. #####.",
};
/* Left to right */
static const uint8_t rainbow[][3] = { { 255, 62, 92 }, { 255, 128, 52 }, { 255, 206, 62 }, { 92, 222, 120 }, { 48, 190, 250 }, { 132, 112, 255 } };

typedef struct { float x, y, angle, radius, size, start; int col; uint16_t c, light, dark; } cell_t;
static cell_t cells[ROWS * COLS];
static struct { float x, y, z; } stars[70];
static int ncells;

static float rnd(void) { static uint32_t s = 20260; s = s * 1664525 + 1013904223; return (s >> 8 & 0xffff) / 65536.0f; }

static void setup(void)
{
	for (int y = 0; y < ROWS; y++) for (int x = 0; x < COLS; x++) {
		if (word[y][x] != '#') continue;
		cell_t *c = &cells[ncells++];
		float at = x * 5.0f / COLS, f; int i = (int)at, v[3];
		f = at - i;
		for (int k = 0; k < 3; k++) v[k] = (int)((rainbow[i][k] * (1 - f) + rainbow[i + 1][k] * f) * (1.0f - y * 0.035f));
		c->x = (x - COLS / 2.0f) * CELL; c->y = (y - ROWS / 2.0f) * CELL; c->col = x;
		c->angle = rnd() * 6.283f; c->radius = 190 + rnd() * 170; c->size = 3 + rnd() * 7;
		c->start = 0.15f + x * 0.013f + rnd() * 0.35f;
		c->c = RGB(v[0], v[1], v[2]);
		c->light = colour_mix(c->c, 0xffff, 110); c->dark = colour_scale(c->c, 68);
	}
	for (unsigned i = 0; i < sizeof(stars) / sizeof(stars[0]); i++) { stars[i].x = rnd() * 2 - 1; stars[i].y = rnd() * 2 - 1; stars[i].z = 0.15f + rnd() * 0.85f; }
}

void splash_frame(float t, float out, const char *status)
{
	static float last;
	const float cx = PX_W / 2.0f, cy = 104 * U;	/* in pixels, for a smooth flight */
	float dt = clampf(t - last, 0, 0.1f), landed = clampf((t - 1.75f) / 0.6f, 0, 1);
	float zoom = U * (1 + ease_in(out) * 9);
	int alpha = (int)(256 * (1 - ease_both(out)));

	last = t;
	if (!ncells) setup();
	if (out <= 0) fill(&screen, 0, 0, SCREEN_W, SCREEN_H, RGB(6, 7, 14));
	if (out < 0.5f) {
		float flash = landed > 0 && landed < 1 ? (1 - landed) * 150 : 0;
		int glow = (int)((ease_both((t - 0.5f) / 1.4f) * (70 + 16 * sinf(t * 1.7f)) + flash) * (1 - out * 2));
		gfx_glow(MID - 70, 104, 150, 90, RGB(150, 30, 90), glow);
		gfx_glow(MID + 70, 104, 150, 90, RGB(20, 70, 170), glow);
	}
	for (unsigned i = 0; i < sizeof(stars) / sizeof(stars[0]); i++) {
		stars[i].z -= dt * (0.10f + (1 - landed) * 0.35f + out * 2.5f);
		if (stars[i].z < 0.08f) { stars[i].x = rnd() * 2 - 1; stars[i].y = rnd() * 2 - 1; stars[i].z = 1; }
		float z = stars[i].z; int s = z < 0.3f ? 2 : 1;
		shade_px(&screen, (int)(cx + stars[i].x * 60 * U / z), (int)(cy + stars[i].y * 45 * U / z), s * U, s * U, RGB(190, 205, 255), (int)((1 - z) * 230) * alpha >> 8);
	}
	/* A light runs through the word when it is complete, and again every three seconds */
	float sweep = t < 1.8f ? -20 : fmodf(t - 1.8f, 3) * 70 - 10;
	int floor_y = (int)cy + (ROWS * CELL / 2 + 7) * U;
	for (int i = 0; i < ncells; i++) {
		const cell_t *c = &cells[i];
		float p = (t - c->start) / 1.15f;
		if (p <= 0) continue;
		float e = ease_out(p), far = 1 - e, x = c->x, y = c->y, size = CELL;
		if (far > 0.001f) {
			float a = c->angle + far * 1.5f;
			x += cosf(a) * c->radius * far; y += sinf(a) * c->radius * 0.75f * far; size += c->size * far;
		}
		int x0 = (int)floorf(cx + x * zoom + 0.5f), y0 = (int)floorf(cy + y * zoom + 0.5f), s = (int)ceilf(size * zoom);
		if (x0 >= PX_W || y0 >= PX_H || x0 + s <= 0 || y0 + s <= 0) continue;
		uint16_t col = c->c;
		float d = fabsf(c->col + c->y * 0.12f - sweep), hot = d < 5 ? 1 - d / 5 : 0, fresh = p > 0.75f && p < 1.25f ? 1 - fabsf(p - 1) * 4 : 0;
		if (fresh > hot) hot = fresh;
		if (hot > 0) col = colour_mix(col, 0xffff, (int)(hot * 210));
		int edge = s > 9 * U ? s / 5 : U;
		shade_px(&screen, x0, y0, s, s, col, alpha);
		shade_px(&screen, x0, y0, s, edge, colour_mix(c->light, 0xffff, (int)(hot * 200)), alpha);
		shade_px(&screen, x0, y0 + s - edge, s, edge, c->dark, alpha);
		if (landed > 0 && out <= 0) {	/* reflection */
			int up = floor_y - (y0 + s), ry = floor_y + up, k = (int)((78 - up * 2 / U) * landed);
			if (up >= 0 && k > 0) shade_px(&screen, x0, ry, s, s, col, k);
		}
	}
	if (status && *status && out <= 0) {
		int w = text_width(FONT_TEXT, 14, status);
		text(&screen, FONT_TEXT, 14, (SCREEN_W - w) / 2, 208, RGB(200, 206, 224), status);
	}
}
