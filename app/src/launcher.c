/*
 * The game shelf. GPL-2.0-or-later
 * retropod [--boot] GAMES_DIR: shows games.yaml and replaces itself with the player when a game
 * starts. With --boot it shows the startup picture first, until /tmp/retropod.ready exists.
 *
 * One scene, drawn anew for every frame from a handful of numbers that glide to their goals:
 * where the shelf stands, how far the details are open, how far the showcase, and so on.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "art.h"
#include "audio.h"
#include "favorites.h"
#include "library.h"
#include "menu.h"
#include "power.h"
#include "resume.h"
#include "splash.h"
#include "usb.h"

#ifdef HOST
#define CORES "cores"
#define SYSTEMS "systems.yaml"
#define SYSTEMS_BOARD "systems-board.yaml"
#define PLAYER "./retropod-play"
#else
#define CORES "/system/cores"
#define SYSTEMS "/etc/retropod/systems.yaml"
#define SYSTEMS_BOARD "/etc/retropod/systems-board.yaml"
#define PLAYER "/bin/retropod-play"
#endif
#define LAST "/tmp/retropod.last"
#define ERROR "/tmp/retropod.error"
#define READY "/tmp/retropod.ready"
#define STATUS "/tmp/retropod.status"
#define GOVERNOR "/sys/devices/system/cpu/cpufreq/policy0/scaling_governor"

#define FLOOR 187		/* where the boxes stand */
#define SHOWCASE_AFTER 25	/* seconds without a button */
#define SHOWCASE_EACH 9
#define SLEEP_AFTER 240
#define PANE_X (136 + WIDER / 4)	/* details: the text on the right */
#define PANE_W (SCREEN_W - 10 - PANE_X)
#define BOX_X (69 + WIDER / 8)	/* and the box on the left */
#define PI 3.14159265f

static const char *dir;
static game_t *games;
static int total, count;	/* all games; those on the shelf */
static int *shelf;		/* games by their place on it */
static bool ring;		/* enough games to go round in circles */
static char message[400];

/* The scene */
static int target;		/* chosen game, not wrapped */
static float pos, speed;	/* where the shelf is, and moves */
static float details, showcase, intro, launch, note;	/* 0..1 */
static bool details_open, showcase_on;
static bool going_on;		/* the player is about to continue the game */
static float dealt = 1; static int deal = 1;	/* the boxes sink away, are exchanged, and rise again */
static double starred = -9; static bool star_on;	/* when the mark last changed */
static snap_t *left_off; static int left_game = -1;	/* the game that ran when the power went */
static float offer; static bool offering;	/* the question whether to continue it */
static char toast[60]; static double toast_until;
static float spin, turn;	/* of the box in the details: animation, and by hand */
static float scroll; static int scroll_to, scroll_max;
static double t_now, since_settled, since_step;
static tex_t *bg_old;		/* the background that is fading out */
static int bg_game = -1, bg_from = 1; static float bg_mix = 1; static int bg_ax, bg_ay;
static tex_t *pane; static int pane_game = -1, pane_top;

static double moving; static int moving_frames;	/* for the log: how smoothly the shelf moves */

static int wrap(int i) { return ((i % count) + count) % count; }
static int at(int i) { return shelf[wrap(i)]; }
static int chosen(void) { return at(target); }

static void governor(const char *v) { FILE *f = fopen(GOVERNOR, "w"); if (f) { fputs(v, f); fclose(f); } }
static bool exists(const char *p) { struct stat st; return !stat(p, &st) && S_ISREG(st.st_mode); }

/* ---------------------------------------------------------------- background */
static void bg_offset(int *ax, int *ay)
{
	float wide = 1 + showcase, t = (float)fmod(t_now, 6283.185);
	*ax = (int)(U * (32 + 7 * wide * sinf(t * 0.21f) + bg_from * (1 - ease_out(bg_mix)) * 17));
	*ay = (int)(U * (8 + 3.8f * wide * sinf(t * 0.29f + 1)));
}

static void bg_step(float dt)
{
	int want = chosen();
	const tex_t *t = art_of(want)->bg;
	bg_mix = approach(bg_mix, 1, dt / (showcase_on ? 1.2f : 0.36f));
	if (want == bg_game || !t || fabsf(pos - target) > 0.8f) return;
	/* Keep a copy of what is visible now; the fade goes from there to the new one */
	const tex_t *now_shown = bg_game >= 0 ? art_of(bg_game)->bg : 0;
	bool half = bg_mix < 1 && now_shown;
	if (!bg_old) bg_old = tex_new(BG_W, BG_H, false);
	if (now_shown && bg_old) {
		int k = (int)(bg_mix * 256);
		if (!half) memcpy(bg_old->px, now_shown->px, BG_W * BG_H * 2);
		else for (int i = 0; i < BG_W * BG_H; i++) bg_old->px[i] = colour_mix(bg_old->px[i], now_shown->px[i], k);
		bg_offset(&bg_ax, &bg_ay);
	}
	bg_game = want; bg_mix = now_shown ? 0 : 1;
}

static void draw_background(uint16_t accent)
{
	static uint8_t dark[SCREEN_H];
	float black = clampf(1 - intro * 1.3f, 0, 1), d = ease_both(details), s = ease_both(showcase), l = ease_both(launch * 1.35f);
	for (int y = 0; y < SCREEN_H; y++) {
		float shelf = y < 56 ? 50 - y * 0.16f : y < 190 ? 41 + (y - 56) * 0.59f : 120;
		float text = 101 + (y > 170 ? (y - 170) * 0.2f : 0), show = y < 130 ? 10 : 10 + (y - 130) * 0.9f;
		float v = lerp(lerp(shelf, text, d), show, s);
		v = lerp(v, 128, l > black ? l : black);
		dark[y] = (uint8_t)clampf(v, 0, 128);
	}
	uint16_t floor = colour_scale(accent, launch > 0 || intro < 1 ? 0 : 7);
	const tex_t *t = bg_game >= 0 ? art_of(bg_game)->bg : 0;
	int ax, ay;
	if (!t) { fill(&screen, 0, 0, SCREEN_W, SCREEN_H, colour_scale(floor, (int)(intro * 100))); return; }
	bg_offset(&ax, &ay);
	if (bg_mix < 1 && bg_old) {
		int oax = (int)clampf(bg_ax - bg_from * ease_out(bg_mix) * 14 * U, 0, BG_W - PX_W);
		gfx_background(bg_old, oax, bg_ay, t, ax, ay, (int)(ease_both(bg_mix) * 32), dark, floor);
	} else gfx_background(t, ax, ay, 0, 0, 0, 0, dark, floor);
}

/* ---------------------------------------------------------------- shelf */
/* The box as seen from behind: its picture of the game, framed */
static const tex_t *back_of(int i)
{
	static tex_t *t; static int of = -1; static const tex_t *from;
	const art_t *a = art_of(i);
	if (!a->box || !a->bg) return 0;
	if (of == i && from == a->bg) return t;
	tex_free(t);
	int w = a->box->w, h = a->box->h, pw = w - 12 * U, ph = pw * 2 / 3;
	if ((t = tex_new(w, h, false))) for (int x = 0; x < w; x++) for (int y = 0; y < h; y++) {
		uint16_t c = colour_scale(a->accent, 34 - y * 16 / h);
		int px = x - 6 * U, py = y - 8 * U;
		if (px >= -U && py >= -U && px < pw + U && py < ph + U) c = colour_scale(a->accent, 90);
		if (px >= 0 && py >= 0 && px < pw && py < ph) c = a->bg->px[(8 * U + py * PX_H / ph) * BG_W + 32 * U + px * PX_W / pw];
		else if (y > ph + 18 * U && x > 8 * U && x < w - 8 * U - (y / U / 7 * 13 * U) % (w / 2) && y < h - 14 * U && y / U % 7 < 2) c = colour_scale(a->accent, 62);
		t->px[x * h + y] = c;
	}
	of = i; from = a->bg;
	return t;
}

/* Gold, with a dark rim; made once */
static const tex_t *star(void)
{
	enum { S = 32 * U, K = 4 };
	static tex_t *t;
	if (t || !(t = tex_new(S, S, true))) return t;
	for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
		int in = 0, rim = 0;
		for (int j = 0; j < K; j++) for (int i = 0; i < K; i++) {
			float px = (x + (i + 0.5f) / K - S / 2.0f) / U, py = (y + (j + 0.5f) / K - S / 2.0f) / U - 1;
			float r = sqrtf(px * px + py * py), a = fmodf(atan2f(px, -py) + 2 * PI + PI / 5, 2 * PI / 5) - PI / 5;
			/* distance of the edge between a point, at 1, and the notch next to it, at 0.5 */
			float edge = 0.2939f / (cosf(a) * 0.2939f + sinf(fabsf(a)) * 0.5955f);
			if (r < 12.4f * edge) in++;
			if (r < 15.4f * edge + 0.6f) rim++;
		}
		int k = in * 256 / (K * K), i = y * S + x;
		t->a[i] = rim * 235 / (K * K) > in * 255 / (K * K) ? rim * 235 / (K * K) : in * 255 / (K * K);
		t->px[i] = colour_mix(RGB(40, 24, 8), colour_mix(RGB(255, 236, 120), RGB(255, 160, 24), y * 256 / S), k);
	}
	return t;
}

/* The mark on the upper corner of a box. It jumps up when it is set, and falls off when it is taken away. */
static void draw_star(int g, const box_t *b, float near)
{
	bool now_changed = g == chosen() && t_now - starred < 0.7;
	float t = (float)(t_now - starred), c = cosf(b->turn), size = 0.78f * b->scale, y = 0, wide = b->front->w / (float)U, high = b->front->h / (float)U;
	if (!games[g].favorite && !(now_changed && !star_on)) return;
	if (c < 0.25f || b->bright < 6) return;
	int alpha = b->bright * 8;
	float x = b->x + wide * b->scale * 0.5f * c - 4 * b->scale, top = b->bottom - high * b->scale + 5 * b->scale;
	if (now_changed && star_on) {
		size *= t < 0.22f ? 2.6f - 1.9f * ease_out(t / 0.22f) : 0.7f + 0.3f * ease_back((t - 0.22f) / 0.3f);
		for (int i = 0; i < 9; i++) {	/* sparks */
			float a = i * 2 * PI / 9 + 0.3f, r = ease_out(t / 0.6f) * (24 + i % 3 * 9);
			gfx_sprite(&screen, star(), x + cosf(a) * r, top + sinf(a) * r + t * t * 30, 0.24f * (1 - t / 0.75f) + 0.05f, (int)(256 * clampf(1.2f - t * 2, 0, 1)));
		}
	} else if (now_changed) { y = t * t * 260 - t * 40; alpha = (int)(alpha * clampf(1 - t * 1.7f, 0, 1)); x += t * 22; }
	if (near > 0.5f) alpha = alpha * 3 / 4;
	gfx_sprite(&screen, star(), x, top + y, size, alpha);
}

static void draw_box(int i, float d)
{
	float ad = fabsf(d), sign = d < 0 ? -1 : 1, near = ad < 1 ? ad : 1;
	int g = at(i);
	const art_t *a = art_of(g);
	if (!a->box) return;
	const float high = a->box->h / (float)U;
	float kd = ease_both(details), ks = ease_both(showcase), rise = ease_out((intro - 0.25f - ad * 0.07f) * 1.9f);
	double t = t_now - since_settled;
	float sway = near < 0.5f && t > 0.4 ? sinf((float)fmod((t - 0.4) * 1.1, 2 * PI)) * clampf((float)(t - 0.4), 0, 1) : 0;
	box_t b = { .front = a->box, .spine = colour_scale(a->accent, 62), .shine = -1 };

	/* A place on the shelf ... */
	float x = MID + (ad < 1 ? d * 88 : sign * (88 + (ad - 1) * 41)), bottom = FLOOR, scale = 1 - 0.33f * near, angle = -sign * near * 1.02f + sway * 0.13f;
	float light = 32 - near * 11 - (ad > 1 ? (ad - 1) * 5.5f : 0);
	/* ... or in the details, where only one box is left */
	if (kd > 0) {
		float still = turn + ease_both(spin) * 2 * PI + 0.30f + sway * 0.16f;
		if (near >= 0.5f) kd = ease_out(details * 1.8f);	/* the others leave before the text arrives */
		x = lerp(x, BOX_X + d * 340, kd); bottom = lerp(bottom, 116 + high * 0.51f, kd);
		scale = lerp(scale, 1.02f, kd); angle = lerp(angle, near < 0.5f ? still : 0.30f, kd); light = lerp(light, 32 - near * 20, kd);
	}
	bottom += (1 - rise) * 170 + ks * 175 + (1 - ease_both(clampf(dealt * 1.45f - ad * 0.09f, 0, 1))) * 170;
	if (launch > 0) {
		if (near < 0.5f) {
			float e = ease_in(launch * 1.25f);
			x = lerp(x, MID, ease_both(launch * 1.6f)); scale *= 1 + e * 1.9f; angle += ease_both(launch * 1.3f) * 2 * PI;
			bottom = lerp(bottom, 120 + high * scale * 0.5f, ease_both(launch * 1.6f)); light *= 1 - ease_both((launch - 0.45f) * 2.4f);
		} else { x += sign * ease_in(launch * 1.6f) * (MID + 100); light *= 1 - launch; }
	}
	/* A picture that has only just been loaded comes up from the dark */
	light *= ease_out((float)(t_now - a->since_box) / 0.25f);
	if (near < 0.08f && kd < 0.5f && launch <= 0 && t > 0.35) { float s = (float)fmod(t - 0.35, 6) / 0.75f; if (s < 1) b.shine = s; }
	b.x = x; b.bottom = bottom; b.scale = scale; b.turn = angle; b.bright = (int)(light + 0.5f);
	b.reflect = kd < 0.99f && launch <= 0 ? (int)(11 * (1 - kd)) : 0;
	if (cosf(angle) < 0) b.back = back_of(g);
	b.spine = colour_scale(a->accent, 62);
	gfx_box(&b);
	draw_star(g, &b, near);
}

static double pulse_now(void) { return sin(fmod(t_now * 1.3, 2 * PI)); }

/* The neighbours and their light, or (front) the chosen box alone */
static void draw_shelf(bool front)
{
	int mid = (int)floorf(pos + 0.5f), reach = details >= 1 ? 0 : 5;
	if (showcase >= 1) return;
	if (front) { draw_box(mid, mid - pos); return; }
	const art_t *a = art_of(at(mid));
	float d = fabsf(pos - mid), strength = (1 - d * 1.4f) * (1 - ease_both(showcase)) * clampf(intro * 2 - 1, 0, 1), kd = ease_both(details);
	double pulse = pulse_now();
	if (launch > 0) strength *= 1 - launch;
	gfx_glow((int)lerp(MID, BOX_X, kd), (int)lerp(FLOOR - 52, 116, kd), 125, 95, a->accent, (int)(strength * (118 + 14 * pulse)) & ~7);
	/* From the outside in: the chosen one covers its neighbours */
	for (int r = reach; r >= 1; r--) for (int s = -1; s <= 1; s += 2) {
		/* the one that is further away from the middle first */
		int j = pos > mid ? mid + r * s : mid - r * s;
		if (!ring && (j < 0 || j >= count)) continue;
		draw_box(j, j - pos);
	}
}

/* ---------------------------------------------------------------- words */
static void draw_logo(void)
{
	int mid = (int)floorf(pos + 0.5f);
	for (int i = mid - 1; i <= mid + 1; i++) {
		if (!ring && (i < 0 || i >= count)) continue;
		const art_t *a = art_of(at(i));
		float d = i - pos, alpha = 1 - fabsf(d) * 2.1f;
		if (alpha <= 0 || !a->logo) continue;
		float kd = ease_both(details), ks = ease_both(showcase), kl = ease_both(launch * 1.5f), in = ease_back((intro - 0.35f) * 1.8f);
		float w = a->logo->w / (float)U, fit = PANE_W / (w - 16) < 0.74f ? PANE_W / (w - 16) : 0.74f;
		float fresh = ease_out((float)(t_now - a->since_logo) / 0.22f);
		float x = lerp(MID + d * 150, PANE_X + (w - 16) * fit / 2 + d * 90, kd), y = 38, scale = lerp(1 - fabsf(d) * 0.35f, fit, kd);
		float big = (SCREEN_W - 40) / w < 1.15f ? (SCREEN_W - 40) / w : 1.15f;
		x = lerp(x, 10 + w * big / 2, ks); y = lerp(y, 176, ks); scale = lerp(scale, big, ks);
		x = lerp(x, MID, kl); y = lerp(y, 120, kl); scale = lerp(scale, 1.12f, kl);
		if (intro < 1) { scale *= 1.5f - 0.5f * in; alpha *= clampf((intro - 0.35f) * 4, 0, 1); }
		alpha *= fresh * clampf(dealt * 1.5f - 0.5f, 0, 1) * (1 - offer); scale *= 0.92f + 0.08f * fresh;
		if (fabsf(scale - 1) < 0.004f) scale = 1;
		gfx_sprite(&screen, a->logo, x, y, scale, (int)(alpha * 256));
	}
}

static void by_line(const game_t *g, char *s, int n)
{
	snprintf(s, n, "%s%s%s", g->publisher, *g->publisher && *g->year ? "  ·  " : "", g->year);
}

static void draw_words(uint16_t accent)
{
	int mid = (int)floorf(pos + 0.5f);
	const game_t *g = &games[at(mid)];
	float calm = 1 - fabsf(pos - mid) * 2.2f, base = clampf((intro - 0.6f) * 2.5f, 0, 1) * clampf(1 - launch * 4, 0, 1) * (1 - offer), kd = ease_both(details), ks = ease_both(showcase);
	char s[260];
	bool fast = fabsf(speed) > 7 && count > 12;	/* on the way through a long shelf */
	int alpha = (int)(256 * base * dealt * (1 - kd) * (fast ? 1 : clampf(calm, 0, 1)));

	if (fast) snprintf(s, sizeof(s), "%d / %d", wrap(mid) + 1, count); else by_line(g, s, sizeof(s));
	text_alpha = alpha;
	text_wrap(&screen, FONT_TEXT, (int)lerp(14, 15, ks), (int)lerp(12, 19, ks), (int)lerp(227, 224, ks), 14, (int)lerp(152 + WIDER, SCREEN_W - 30, ks), 1, 0, C_TEXT, s);
	text_alpha = 256;
	alpha = (int)(256 * base * (1 - ks));
	if (kd < 0.5f) { int a = (int)(alpha * (1 - kd * 2)); int x = hint(hint(hint(169 + WIDER, 227, "A", "Play", accent, a), 227, "X", "Details", accent, a), 227, "Y", "", accent, a); gfx_sprite(&screen, star(), x + 1, 222, 0.5f, a); }
	else { int a = (int)(alpha * (kd * 2 - 1)); int x = hint(hint(hint(PANE_X, 227, "A", "Play", accent, a), 227, "B", "Back", accent, a), 227, "Y", "", accent, a); gfx_sprite(&screen, star(), x + 1, 222, 0.5f, a); }
	/* A filter is on: a star in the corner; and a short word about what has just changed */
	if (settings.filter == SHOW_FAVORITES && count < total) gfx_sprite(&screen, star(), 17, 17, 0.62f, (int)(alpha * (1 - kd)));
	if (toast_until > t_now && launch <= 0) {
		float left = (float)(toast_until - t_now), k = clampf(left / 0.25f, 0, 1) * clampf((1.6f - left) / 0.15f, 0, 1);
		int w = text_width(FONT_BOLD, 15, toast) + 28;
		gfx_round(&screen, MID - w / 2, 190 - (int)(k * 8), w, 24, 12, RGB(20, 22, 32), (int)(230 * k));
		text_alpha = (int)(256 * k); text(&screen, FONT_BOLD, 15, MID - w / 2 + 14, 207 - (int)(k * 8), C_TEXT, toast); text_alpha = 256;
	}
	battery_draw((int)(alpha * (1 - kd)));
	/* Where we are */
	if (count > 1) {
		int w = SCREEN_W / count < 14 ? 14 : SCREEN_W / count;
		float where = ring ? fmodf(fmodf(pos, count) + count, count) : clampf(pos, 0, count - 1);
		if (where > count - 1) where = (count - where) * (count - 1);	/* runs back while the ring closes */
		shade(&screen, 0, SCREEN_H - 3, SCREEN_W, 3, 0xffff, alpha * 22 >> 8);
		shade(&screen, (int)(where / (count - 1) * (SCREEN_W - w)), SCREEN_H - 3, w, 3, accent, alpha);
	}
}

/* Title and description, drawn once and moved as a whole */
static void make_pane(int i)
{
	const game_t *g = &games[i];
	char s[260];
	if (pane_game == i) return;
	pane_game = i; tex_free(pane); pane = 0; scroll = 0; scroll_to = 0;
	by_line(g, s, sizeof(s));
	int tl = text_wrap(0, FONT_BOLD, 16, 0, 0, 17, PANE_W, 3, 0, 0, g->title), dl = text_wrap(0, FONT_TEXT, 15, 0, 0, 18, PANE_W, 3, 0, 0, g->description);
	if (tl > 3) tl = 3;
	if (dl > 120) dl = 120;
	int y = 14, h = tl * 17 + (*s ? 20 : 0) + dl * 18 + 6;
	canvas_t c = { calloc(PANE_W * U * h * U, 2), PANE_W * U, PANE_W * U, h * U };
	if (!c.px) return;
	text_wrap(&c, FONT_BOLD, 16, 0, y, 17, PANE_W, 3, 0, 0xffff, g->title);
	y += tl * 17;
	if (*s) { text_wrap(&c, FONT_TEXT, 13, 0, y, 16, PANE_W, 1, 0, RGB(196, 196, 196), s); y += 20; }
	text_wrap(&c, FONT_TEXT, 15, 0, y + 2, 18, PANE_W, -120, 0, RGB(236, 236, 236), g->description);
	if ((pane = tex_new(c.w, c.h, true))) for (int k = 0; k < c.w * c.h; k++) { pane->a[k] = (c.px[k] >> 5 & 63) * 255 / 63; pane->px[k] = 0xffff; }
	free(c.px);
	pane_top = 74;
	scroll_max = h > 212 - pane_top ? (h - (212 - pane_top) + 17) / 18 : 0;
}

static void draw_pane(uint16_t accent)
{
	float k = ease_out(details * 1.4f - 0.4f) * clampf(1 - fabsf(pos - target) * 1.6f, 0, 1) * clampf(1 - launch * 4, 0, 1);
	const int top = pane_top * U, bottom = 212 * U, off = (int)(scroll * 18 * U + 0.5f);	/* pixels */
	if (k <= 0 || !pane) return;
	int x = PANE_X * U + (int)((1 - k) * 46 * U);
	for (int y = top; y < bottom; y++) {
		int row = y - top + off;
		if (row >= pane->h) break;
		/* Fades out at the edges where there is more to read */
		int a = (int)(256 * k), up = y - top, down = bottom - y;
		if (off && up < 14 * U) a = a * up / (14 * U);
		if (row + down < pane->h && down < 20 * U) a = a * down / (20 * U);
		uint16_t *d = screen.px + y * PX_W; const uint8_t *p = pane->a + row * pane->w;
		for (int i = 0; i < pane->w && x + i < PX_W; i++) if (p[i]) d[x + i] = colour_mix(d[x + i], C_TEXT, (p[i] * a >> 8) + 4);
	}
	if (scroll_max) {
		int h = 212 - pane_top - 8, s = h * h / (h + scroll_max * 18);
		shade(&screen, SCREEN_W - 6, pane_top + 4, 2, h, 0xffff, (int)(k * 36));
		shade(&screen, SCREEN_W - 6, pane_top + 4 + (int)((h - s) * scroll / scroll_max), 2, s, accent, (int)(k * 256));
	}
}

static void draw_message(void)
{
	float k = ease_out(note);
	if (note <= 0) return;
	int lines = text_wrap(0, FONT_TEXT, 15, 0, 0, 18, 232, 9, 0, 0, message), h = 30 + 18 * (lines > 8 ? 8 : lines), y = 120 - h / 2 + (int)((1 - k) * 24);
	gfx_fade(0, (int)(150 * k));
	gfx_round(&screen, MID - 130, y, 260, h, 10, RGB(38, 41, 54), (int)(250 * k));
	text_alpha = (int)(256 * k);
	text_wrap(&screen, FONT_TEXT, 15, MID - 116, y + 28, 18, 232, 8, 0, C_TEXT, message);
	text_alpha = 256;
}

/* "Continue where you left off?" t 0..1: the picture grows until it is where the game shows it */
static void draw_offer(float t)
{
	float k = ease_out(offer), g = ease_both(t);
	if (offer <= 0 || !left_off) return;
	const uint16_t accent = art_of(left_game)->accent;
	const float bob = sinf((float)fmod(t_now * 1.4, 2 * PI)) * 1.5f;
	float h = 112, w = left_off->h ? h * left_off->w / left_off->h : 160;
	if (w > 190) { h *= 190 / w; w = 190; }
	float x = lerp(MID - w / 2, left_off->x / (float)U, g), y = lerp(56 + (1 - k) * 40 + bob * (1 - t), left_off->y / (float)U, g);
	w = lerp(w, left_off->w / (float)U, g); h = lerp(h, left_off->h / (float)U, g);
	gfx_fade(0, (int)(lerp(196 * k, 256, g)));
	int soft = (int)(256 * k * clampf(1 - t * 3, 0, 1));
	gfx_glow(MID, 112, 150, 105, accent, soft * 100 >> 8);
	if (t < 1) gfx_round(&screen, (int)(x + 0.5f) - 3, (int)(y + 0.5f) - 3, (int)(w + 0.5f) + 6, (int)(h + 0.5f) + 6, 4, accent, soft);
	gfx_picture(left_off->picture, SNAP_W, SNAP_H, x, y, w, h);
	text_alpha = soft;
	const char *s = "Continue where you left off?";
	text(&screen, FONT_TITLE, 21, (SCREEN_W - text_width(FONT_TITLE, 21, s)) / 2, 34 - (int)((1 - k) * 16), C_TEXT, s);
	int tw = text_width(FONT_BOLD, 15, games[left_game].title);
	if (tw > 280) tw = 280;
	text_wrap(&screen, FONT_BOLD, 15, (SCREEN_W - tw) / 2, 194, 16, 282, 1, 0, C_TEXT, games[left_game].title);
	text_alpha = 256;
	hint(hint(MID - 70, 222, "A", "Continue", accent, soft), 222, "B", "Not now", accent, soft);
}

/* A computer is at the other end of the cable: that is worth a question, once */
static float usb_card; static bool usb_asking;

static void draw_usb_question(uint16_t accent)
{
	usb_card = approach(usb_card, usb_asking, 0.1f);
	if (usb_card <= 0) return;
	float k = ease_out(usb_card);
	int y = 66 + (int)((1 - k) * 24), a = (int)(256 * k);
	gfx_fade(0, (int)(160 * k));
	gfx_round(&screen, MID - 130, y, 260, 112, 10, RGB(38, 41, 54), (int)(250 * k));
	text_alpha = a;
	text(&screen, FONT_TITLE, 20, MID - 114, y + 30, C_TEXT, "Connected to a computer");
	text_wrap(&screen, FONT_TEXT, 15, MID - 114, y + 53, 18, 230, 2, 0, C_TEXT, "Show the card there as a drive, to add games or an update?");
	text_alpha = 256;
	hint(hint(MID - 114, y + 98, "A", "Show it", accent, a), y + 98, "B", "Not now", accent, a);
}

/* Becomes another process, so that nothing here can still have a file open on the card */
static void open_usb(void)
{
	char *args[] = { "retropod", "--usb", (char *)dir, 0 };
	usb_answered();
	favorites_wait();
	volume_keep();
	display_settle();
	art_lock();
	execv("/proc/self/exe", args);
	art_unlock();
}

/* ---------------------------------------------------------------- which games */
static void say(const char *s) { snprintf(toast, sizeof(toast), "%s", s); toast_until = t_now + 1.6; }

static int favorites(void) { int n = 0; for (int i = 0; i < total; i++) n += games[i].favorite; return n; }

/* Puts the games that settings.filter asks for on the shelf; the chosen one stays in the middle if it can */
static void fill_shelf(int want)
{
	static int *room[2]; static int used;	/* the loader may still look at the old one */
	bool all = settings.filter != SHOW_FAVORITES || !favorites();
	int n = 0, best = 0;
	if (!room[0]) { room[0] = calloc(total, sizeof(int)); room[1] = calloc(total, sizeof(int)); }
	used = !used;
	int *s = room[used];
	for (int i = 0; i < total; i++) if (all || games[i].favorite || i == left_game) { if (i <= want) best = n; s[n++] = i; }
	shelf = s; count = n; ring = n >= 7;
	target = best; pos = target; speed = 0;
	art_shelf(shelf, count, ring);
}

static void change_filter(void)
{
	if (settings.filter == SHOW_FAVORITES && !favorites()) {
		settings.filter = SHOW_ALL;
		snprintf(message, sizeof(message), "There are no favorites yet. Press Y to mark a game with a star.");
		if (count == total) return;
	} else say(settings.filter == SHOW_FAVORITES ? "Favorites" : "All games");
	deal = 0;	/* step_deal() does the rest */
}

static void step_deal(float dt)
{
	dealt = approach(dealt, deal, dt / (deal ? 0.55f : 0.28f));
	if (!deal && dealt <= 0) { fill_shelf(chosen()); deal = 1; }
}

/* ---------------------------------------------------------------- one frame */
/* All that stands still while nobody presses a button. It is drawn once and then only copied. */
static void draw_still(uint16_t accent)
{
	static uint16_t layer[PX_W * PX_H] __attribute__((aligned(32)));
	static int have[6];
	static double moved;
	int ax, ay;
	bool calm = pos == target && speed == 0 && (details == 0 || details == 1) && (showcase == 0 || showcase == 1) && launch == 0 && intro == 1 && dealt == 1 && t_now - starred > 0.8 && bg_mix == 1 && bg_game == chosen();
	const art_t *a = art_of(chosen());
	for (int i = -5; i <= 5 && calm; i++) {	/* pictures that are still coming up */
		int g = target + i;
		if (!ring && (g < 0 || g >= count)) continue;
		if (!art_of(at(g))->box || t_now - art_of(at(g))->since_box < 0.3) calm = false;
	}
	if (!calm) moved = t_now;
	bg_offset(&ax, &ay);
	int want[6] = { bg_game, ax, ay, (int)(118 + 14 * pulse_now()) & ~7, details > 0 ? 1 : showcase > 0 ? 2 : 0, settings.filter };
	if (calm && have[0] >= 0 && !memcmp(have, want, sizeof(have)) && a->bg) { memcpy(screen.px, layer, sizeof(layer)); return; }
	draw_background(accent);
	draw_shelf(false);
	have[0] = -1;
	if (calm && t_now > moved) { memcpy(layer, screen.px, sizeof(layer)); memcpy(have, want, sizeof(have)); }
}

static void step(void)
{
	static double before, before_real;
	t_now = now();
	float dt = clampf((float)(t_now - before), 0, 0.05f);
	before = t_now;
	/* The shelf hangs on a spring that swings a little too far */
	for (int i = 0; i < 5; i++) { speed += ((target - pos) * 190 - speed * 23) * dt / 5; pos += speed * dt / 5; }
	if (speed != 0) { moving += t_now - before_real; moving_frames++; }
	before_real = t_now;
	bool settled = fabsf(target - pos) < 0.02f && fabsf(speed) < 0.2f;
	if (settled) { pos = target; speed = 0; } else since_settled = t_now;
	details = approach(details, details_open, dt / 0.42f);
	showcase = approach(showcase, showcase_on, dt / (showcase_on ? 0.9f : 0.3f));
	intro = approach(intro, 1, dt / 1.0f);
	step_deal(dt);
	note = approach(note, *message != 0, dt / 0.16f);
	if (spin > 0) spin = approach(spin, 0, dt / 0.8f);
	scroll += (scroll_to - scroll) * clampf(dt * 14, 0, 1);
	if (details_open) {
		float by_hand = (held & BTN(B_R) ? 1 : 0) - (held & BTN(B_L) ? 1 : 0);
		if (by_hand != 0) turn += by_hand * dt * 3.6f;
		else { float rest = roundf(turn / (2 * PI)) * 2 * PI; turn += (rest - turn) * clampf(dt * 4, 0, 1); }
	} else turn = 0;
	art_focus(wrap(target), bg_game);
	art_lock();
	bg_step(dt);
	uint16_t accent = art_of(at((int)floorf(pos + 0.5f)))->accent;
	draw_still(accent);
	draw_shelf(true);
	draw_logo();
	draw_words(accent);
	art_unlock();
	if (details > 0) { make_pane(chosen()); draw_pane(accent); }
	offer = approach(offer, offering, dt / 0.35f);
	if (offer > 0 && !going_on) { art_lock(); draw_offer(0); art_unlock(); }
	draw_usb_question(accent);
	draw_message();
	volume_draw(&screen);
}

static void go(int by)
{
	if (ring) { target += by; }
	else {
		int to = target + by;
		if (to < 0) to = 0;
		if (to > count - 1) to = count - 1;
		if (to == target) speed += by > 0 ? 5 : -5;	/* the end: bumps against it */
		target = to;
	}
	if (by) bg_from = by > 0 ? 1 : -1;
}

/* ---------------------------------------------------------------- starting a game */
static void play(bool go_on)
{
	const int which = go_on ? left_game : chosen();
	const game_t *g = &games[which];
	const system_t *s = system_find(g->type);
	char core[600], accent[12];
	char *args[40] = { "retropod-play", (char *)dir, core, g->rom, g->title };

	if (!*g->rom || !exists(g->rom)) { snprintf(message, sizeof(message), "The game file is missing: %s", *g->rom ? g->rom + strlen(dir) + 1 : "no \"rom\" in games.yaml"); return; }
	if (!s) { snprintf(message, sizeof(message), "No emulator is installed for games of type \"%s\".", g->type); return; }
	snprintf(core, sizeof(core), "%s/cores/%s", dir, s->core);
	if (!exists(core)) snprintf(core, sizeof(core), "%s/%s", CORES, s->core);
	if (!exists(core)) { snprintf(message, sizeof(message), "The emulator file %s is missing.", s->core); return; }
	for (int i = 0; i < s->noptions; i++) args[5 + i] = s->options[i];
	int n = 5 + s->noptions;
	if (s->buttons) args[n++] = s->buttons;
	if (go_on) args[n++] = "retropod_continue=1";
	FILE *f = fopen(LAST, "w");
	if (f) { fputs(g->rom, f); fclose(f); }

	if (moving > 0.5) fprintf(stderr, "shelf: %.1f frames per second while moving\n", moving_frames / moving);
	/* Its last frame, the logo on black, stays on the screen until the game shows its first */
	double start = now();
	/* or, to continue one, its picture just where the game will show it */
	going_on = go_on;
	if (go_on) for (float t = 0; t < 1;) { t = clampf((float)(now() - start) / 0.5f + 0.02f, 0, 1); step(); art_lock(); draw_offer(t); art_unlock(); screen_show(); }
	else while (launch < 1) { launch = clampf((float)(now() - start) / 0.85f + 0.02f, 0, 1); step(); screen_show(); }
	favorites_wait();
	volume_keep();
	art_lock();
	snprintf(accent, sizeof(accent), "%u", art_of(which)->accent);
	setenv("RETROPOD_ACCENT", accent, 1);
	display_settle();
	execv(PLAYER, args);
	art_unlock();
	launch = 0; intro = 0; going_on = offering = false;
	snprintf(message, sizeof(message), "The emulator could not be started.");
}

/* ---------------------------------------------------------------- start */
/* Empty card, broken YAML: explain, and look again when a button is pressed */
static void explain(const char *title, const char *body)
{
	double start = now();
	do {
		float k = ease_out((float)(now() - start) / 0.5f), t = (float)fmod(now(), 628.3);
		fill(&screen, 0, 0, SCREEN_W, SCREEN_H, RGB(8, 9, 16));
		gfx_glow(80 + (int)(40 * sinf(t * 0.5f)), 200, 230, 150, RGB(150, 40, 90), (int)(110 * k));
		gfx_glow(260 + WIDER + (int)(30 * sinf(t * 0.4f + 2)), 30, 220, 150, RGB(30, 80, 170), (int)(110 * k));
		text_alpha = (int)(256 * k);
		int y = 84 + (int)((1 - k) * 20);
		text_wrap(&screen, FONT_TITLE, 26, 24, y, 26, SCREEN_W - 48, 1, 0, C_TEXT, title);
		text_wrap(&screen, FONT_TEXT, 15, 24, y + 28, 19, SCREEN_W - 48, 7, 0, C_TEXT, body);
		text_alpha = 256;
		hint(hint(24, 227, "A", "Look again", RGB(72, 200, 250), (int)(256 * k)), 227, "X", "Connect to a computer", RGB(72, 200, 250), (int)(256 * k));
		screen_show();
		input_poll();
		if (usb_wants_question() || pressed & BTN(B_X)) open_usb();	/* nothing else to do here */
	} while (!pressed);
}

#ifndef PRINTED_BUTTONS
/* TrimUI's names of the four face buttons say nothing about where they are, so ask once */
static void learn_buttons(void)
{
	static const char *letter = "ABXY", *place[] = { "lower", "right", "left", "upper" };
	static const int at[4][2] = { { 0, 1 }, { 1, 0 }, { -1, 0 }, { 0, -1 } };
	const uint16_t colour[4] = { RGB(92, 222, 120), RGB(255, 82, 92), RGB(64, 170, 255), RGB(255, 206, 62) };
	int got[4], n = 0; char s[60];
	double start = now(), taken = -9, done = 0;
	while (!done || now() - done < 0.7) {
		float t = (float)fmod(now() - start, 628.3), k = ease_out((float)(now() - start) / 0.4f);
		fill(&screen, 0, 0, SCREEN_W, SCREEN_H, RGB(8, 9, 16));
		gfx_glow(MID + (n < 4 ? at[n][0] * 40 : 0), 146 + (n < 4 ? at[n][1] * 40 : 0), 150, 110, n < 4 ? colour[n] : RGB(92, 222, 120), (int)(90 * k));
		if (n < 4) snprintf(s, sizeof(s), "Press the %s button", place[n]); else snprintf(s, sizeof(s), "All set");
		text(&screen, FONT_TITLE, 24, (SCREEN_W - text_width(FONT_TITLE, 24, s)) / 2, 40, C_TEXT, s);
		snprintf(s, sizeof(s), "%s", now() - taken < 1.5 ? "You have already used that one" : n < 4 ? "RetroPod asks this only once" : "");
		text(&screen, FONT_TEXT, 14, (SCREEN_W - text_width(FONT_TEXT, 14, s)) / 2, 62, C_DIM, s);
		for (int i = 0; i < 4; i++) {
			int r = i == n ? 23 + (int)(3 * sinf(t * 6)) : 21, x = MID + at[i][0] * 44, y = 146 + at[i][1] * 44;
			char l[2] = { letter[i], 0 };
			gfx_round(&screen, x - r, y - r, 2 * r, 2 * r, r, i <= n ? colour[i] : RGB(46, 49, 64), i < n || i == n ? 256 : 220);
			if (i == n) gfx_round(&screen, x - r + 3, y - r + 3, 2 * r - 6, 2 * r - 6, r - 3, RGB(18, 20, 30), 256);
			text(&screen, FONT_BOLD, 22, x - text_width(FONT_BOLD, 22, l) / 2, y + 8, i < n ? RGB(12, 13, 18) : i == n ? colour[i] : C_DIM, l);
		}
		screen_show();
		int code = input_face();
		if (!code || n == 4) continue;
		bool used = false;
		for (int i = 0; i < n; i++) if (got[i] == code) used = true;
		if (used) { taken = now(); continue; }
		got[n++] = code; taken = -9;
		if (n == 4) done = now();
	}
	memcpy(settings.face, got, sizeof(got)); settings.face_known = true;
	settings_save();
	held = pressed = 0;
	fprintf(stderr, "buttons: A %d, B %d, X %d, Y %d\n", got[0], got[1], got[2], got[3]);
}
#endif

static char *line_of(const char *path)
{
	char *s = read_file(path, 0), *e;
	if (s && (e = strchr(s, '\n'))) *e = 0;
	return s;
}

static bool load_library(char *error, size_t n, bool boot)
{
	char file[600], *last;
	settings_load(dir);
	settings_apply();
	snprintf(file, sizeof(file), "%s/systems.yaml", dir);
	systems_load(file);
	systems_load(SYSTEMS_BOARD);	/* if the device has any */
	systems_load(SYSTEMS);
	total = count = library_load(dir, &games, error, n);
	if (count <= 0) return false;
	int want = 0;
	last = read_file(LAST, 0);
	for (int i = 0; last && i < count; i++) if (!strcmp(last, games[i].rom)) want = i;
	free(last);
	if (boot) {
		static snap_t s;
		if (resume_read(dir, &s, 0)) for (int i = 0; i < count; i++) if (!strcmp(s.rom, games[i].rom)) { want = left_game = i; left_off = &s; break; }
	}
	favorites_load(dir, games, count);
	snprintf(file, sizeof(file), "%s/.retropod/art", dir);
	mkdir(file, 0755);
	art_open(games, count, file);
	fill_shelf(want);
	art_focus(wrap(target), -1);
	return true;
}

static void before_power(bool off) { (void)off; favorites_wait(); sync(); }

static void *wake_sound(void *arg) { audio_wake(); return arg; }

int main(int argc, char **argv)
{
	char error[300] = "", *status = 0, *text_of_error;
	bool usb = argc > 1 && !strcmp(argv[1], "--usb");
	bool boot = argc > 1 && !strcmp(argv[1], "--boot"), loaded = false, asleep = false;
	double start, seen, asked = 0;

	dir = argc > 1 + (boot || usb) ? argv[1 + (boot || usb)] : "games";
	if (!display_open()) { fprintf(stderr, "no display\n"); return 1; }
	input_open();
	display_refresh(0);
	cpu_fast(U > 1);	/* four times the pixels */
	governor(GOVERNOR_BUSY);
	if (usb) {
		usb_run(dir);
		char *args[] = { "retropod", (char *)dir, 0 };
		execv("/proc/self/exe", args);
		return 1;	/* init starts the shelf again */
	}
	start = now();
	if (boot) for (bool ready = false;;) {
		float t = (float)(now() - start);
		if (t - asked > 0.2) {
			asked = t; free(status); status = line_of(STATUS);
			if (!ready && !access(READY, F_OK)) { run_aside(wake_sound, 0); ready = true; loaded = load_library(error, sizeof(error), boot); }
		}
		splash_frame(t, 0, status);
		screen_show();
		input_poll();
		if (ready && t > (pressed ? 0 : SPLASH_TIME)) break;
	}
	power_before = before_power; power_hold = false;	/* whatever had to be written at the start is on the card */
	if (!loaded) loaded = load_library(error, sizeof(error), boot);
#ifndef PRINTED_BUTTONS
	if (!settings.face_known) { learn_buttons(); boot = false; }
#endif
	while (!loaded) {
		bool other = status && *status;	/* startup has found something wrong itself */
		explain(other ? "Problem with the card" : count ? "Check the game list" : "No games yet",
			other ? status : count ? error : "Add your games to games.yaml on the card. README.txt next to it shows how.");
		loaded = load_library(error, sizeof(error), boot);
	}
	text_of_error = read_file(ERROR, 0);
	if (text_of_error) { snprintf(message, sizeof(message), "%s", text_of_error); unlink(ERROR); }
	free(text_of_error); free(status);

	bool asked_already = false;
	double boot_end = now();
	seen = since_step = boot_end;
	for (;;) {
		step();
		if (boot) {	/* the startup picture makes way */
			float out = (float)(now() - boot_end) / 0.55f;
			if (out < 1) splash_frame((float)(now() - start), clampf(out, 0.001f, 1), 0); else boot = false;
		}
		if (left_off && !boot && !asked_already && intro >= 1 && !*message) offering = asked_already = true;
		if (!boot && intro >= 1 && !*message && !offering && !usb_asking && usb_wants_question()) { usb_asking = true; showcase_on = false; seen = now(); }
		screen_show();
		bool up_before = held & BTN(B_UP);	/* one change per press, however long it is held */
		input_poll();
		t_now = now();
		if (!pressed) {
			double idle = held ? 0 : t_now - seen;
			if (held) seen = t_now;
#ifdef WITH_KEYS
			int level; bool charging;
			if (idle > SLEEP_AFTER && power_battery(&level, &charging) && !charging) { power_sleep(); seen = t_now; continue; }
#endif
			if (idle > SLEEP_AFTER) {	/* save the battery: dark, and nothing moves */
				display_brightness(1); governor(GOVERNOR_IDLE); asleep = true;
				while (input_idle(3000) && !usb_wants_question()) ;
				display_brightness(settings.brightness); governor(GOVERNOR_BUSY);
			} else {
				if (idle > SHOWCASE_AFTER && !*message && !offering && !usb_asking) {
					if (!showcase_on) { showcase_on = true; details_open = false; since_step = t_now; }
					else if (t_now - since_step > SHOWCASE_EACH && count > 1) { since_step = t_now; if (!ring && target == count - 1) { target = 0; bg_from = 1; } else go(1); }
				}
				continue;
			}
		}
		seen = t_now;
		if (showcase_on || asleep) { showcase_on = asleep = false; continue; }	/* the first button only wakes it up */
		if (*message) { *message = 0; continue; }
		if (usb_asking) {
			if (pressed & (BTN(B_A) | BTN(B_START))) open_usb();
			if (pressed & (BTN(B_A) | BTN(B_START) | BTN(B_B) | BTN(B_MENU))) { usb_asking = false; usb_answered(); }
			continue;
		}
		if (offering) {
			if (pressed & (BTN(B_A) | BTN(B_START))) play(true);
			offering = false;
			continue;
		}
		if (deal != 1 || dealt < 0.5f) continue;	/* the shelf is being filled */
		if (pressed & BTN(B_RIGHT)) go(1);
		if (pressed & BTN(B_LEFT)) go(-1);
		if (pressed & BTN(B_Y)) {
			int g = chosen();
			favorites_toggle(games, total, g);
			star_on = games[g].favorite; starred = t_now;
		}
		if (details_open) {
			if (pressed & BTN(B_DOWN) && scroll_to < scroll_max) scroll_to++;
			if (pressed & BTN(B_UP) && scroll_to > 0) scroll_to--;
			if (pressed & (BTN(B_B) | BTN(B_X))) details_open = false;
		} else {
			if (pressed & BTN(B_R)) go(5);
			if (pressed & BTN(B_L)) go(-5);
			if (pressed & (BTN(B_X) | BTN(B_DOWN))) { details_open = true; spin = 1; pane_game = -1; }
			if (pressed & BTN(B_UP) && !up_before) {
				settings.filter = (settings.filter + 1) % SHOW_COUNT;
				change_filter();
				favorites_save_settings();
			}
			if (pressed & BTN(B_SELECT) && count > 2) {	/* surprise me */
				int by = 1 + (unsigned)(t_now * 1e4) % (count - 1);
				if (ring) go(by < 9 && count > 18 ? by + 9 : by); else go(wrap(target + by) - target);
			}
		}
		if (pressed & (BTN(B_A) | BTN(B_START))) play(false);
		if (pressed & BTN(B_MENU)) {
			art_lock(); uint16_t accent = art_of(chosen())->accent; art_unlock();
			menu_t m = { .title = "Settings", .accent = accent, .filter = true, .usb = open_usb };
#ifndef PRINTED_BUTTONS
			m.buttons = learn_buttons;
#endif
			int before = settings.filter;
			menu_run(&m);
			t_now = now();
			if (settings.filter != before) { change_filter(); favorites_save_settings(); }
			seen = now();
		}
	}
}
