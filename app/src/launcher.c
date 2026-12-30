/*
 * The game list. GPL-2.0-or-later
 * retropod GAMES_DIR: shows games.yaml and replaces itself with the player when a game starts.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "library.h"
#include "menu.h"
#include "ui.h"

#define LIST_W 120
#define ROW 44
#define LOGO_W 96
#define LOGO_H 34
#define SHOT_W (SCREEN_W - LIST_W)
#define SHOT_H 133
#define BOX_W 66
#define BOX_H 84
#ifdef HOST
#define CORES "cores"
#define SYSTEMS "systems.yaml"
#define PLAYER "./retropod-play"
#else
#define CORES "/lib/retropod"
#define SYSTEMS "/etc/retropod/systems.yaml"
#define PLAYER "/bin/retropod-play"
#endif
#define LAST "/tmp/retropod.last"
#define ERROR "/tmp/retropod.error"

typedef struct { image_t *logo; bool logo_tried; } row_t;
typedef struct { int game; image_t *box, *shot; uint16_t accent; } art_t;

static const char *dir;
static char cache[512];
static game_t *games;
static row_t *rows;
static int count, sel;
static art_t art = { -1, 0, 0, 0 };
static char message[400];

/* A lively colour from the box or screenshot, for the selection marker */
static uint16_t accent_of(const image_t *im)
{
	long r = 0, g = 0, b = 0, n = 1;
	for (int i = 0; im && i < im->w * im->h; i += 3) {
		const uint8_t *p = im->rgba + i * 4;
		int hi = p[0] > p[1] ? p[0] : p[1], lo = p[0] < p[1] ? p[0] : p[1];
		if (p[2] > hi) hi = p[2];
		if (p[2] < lo) lo = p[2];
		int w = p[3] ? (hi - lo) * (hi - lo) >> 8 : 0;
		r += p[0] * w; g += p[1] * w; b += p[2] * w; n += w;
	}
	if (n < 2000) return RGB(255, 176, 46);
	r /= n; g /= n; b /= n;
	long hi = r > g ? r : g; if (b > hi) hi = b;
	if (hi < 1) hi = 1;
	return RGB(r * 240 / hi, g * 240 / hi, b * 240 / hi);
}

static void art_drop(void) { image_free(art.box); image_free(art.shot); art = (art_t){ -1, 0, 0, RGB(255, 176, 46) }; }

static void art_load(int i)
{
	if (art.game == i) return;
	art_drop();
	art.game = i;
	art.shot = image_load(games[i].screenshot, SHOT_W, SHOT_H, true, cache);
	art.box = image_load(games[i].box, BOX_W, BOX_H, false, cache);
	art.accent = accent_of(art.box ? art.box : art.shot);
}

static canvas_t canvas(void) { return (canvas_t){ display_back(), display_stride, SCREEN_W, SCREEN_H }; }

static int first_row(void)
{
	int visible = SCREEN_H / ROW, top = sel - visible / 2;
	if (top > count - visible) top = count - visible;
	return top < 0 ? 0 : top;
}

static void draw_list(canvas_t *c)
{
	int top = first_row();
	fill(c, 0, 0, LIST_W, SCREEN_H, C_BG);
	for (int i = top; i < count && (i - top) * ROW < SCREEN_H; i++) {
		int y = (i - top) * ROW + (count <= 5 ? 10 : 4);
		bool on = i == sel;
		if (on) { fill(c, 0, y, LIST_W, ROW, C_PANEL); fill(c, 0, y, 4, ROW, art.game == sel ? art.accent : C_DIM); }
		if (rows[i].logo) {
			image_t *l = rows[i].logo;
			draw_image(c, l, 12 + (LOGO_W - l->w) / 2, y + (ROW - l->h) / 2, on ? 256 : 120);
		} else {
			int lines = text_wrap(0, FONT_BOLD, 15, 0, 0, 16, LIST_W - 20, 2, 0, 0, games[i].title);
			if (lines > 2) lines = 2;
			text_wrap(c, FONT_BOLD, 15, 14, y + ROW / 2 + 5 - (lines - 1) * 8, 16, LIST_W - 20, 2, 0, on ? C_TEXT : C_DIM, games[i].title);
		}
	}
}

static void by_line(const game_t *g, char *s, int n)
{
	snprintf(s, n, "%s%s%s", g->publisher, *g->publisher && *g->year ? ", " : "", g->year);
}

static void draw_box(canvas_t *c, int x, int bottom)
{
	int y = bottom - art.box->h;
	fill(c, x - 1, y - 1, art.box->w + 2, art.box->h + 2, C_BG);
	draw_image(c, art.box, x, y, 256);
}

static void draw_main(void)
{
	canvas_t c = canvas();
	const game_t *g = &games[sel];
	char s[200];
	int x = LIST_W + 10, tx = x, y = 153;

	fill(&c, LIST_W, 0, SHOT_W, SCREEN_H, C_BG);
	if (art.game == sel) {
		if (art.shot) draw_image(&c, art.shot, LIST_W, 0, 256);
		else fill(&c, LIST_W, 0, SHOT_W, SHOT_H, C_PANEL);
		for (int i = 0; i < 28; i++) shade(&c, LIST_W, SHOT_H - 28 + i, SHOT_W, 1, C_BG, i * 9);
		if (art.box) { draw_box(&c, x, 180); tx = x + art.box->w + 9; }
	}
	bool two = text_wrap(0, FONT_BOLD, 17, 0, 0, 17, SCREEN_W - tx - 6, 2, 0, 0, g->title) > 1;
	if (two) y -= 8;
	text_wrap(&c, FONT_BOLD, 17, tx, y, 17, SCREEN_W - tx - 6, 2, 0, C_TEXT, g->title);
	if (two) y += 17;
	by_line(g, s, sizeof(s));
	text_wrap(&c, FONT_TEXT, 13, tx, y + 16, 14, SCREEN_W - tx - 6, 1, 0, C_DIM, s);
	text_wrap(&c, FONT_TEXT, 13, x, 196, 15, SHOT_W - 18, 3, 0, C_TEXT, g->description);
	draw_list(&c);
	if (*message) {
		int h = 34 + 16 * text_wrap(0, FONT_TEXT, 14, 0, 0, 16, 240, 9, 0, 0, message);
		shade(&c, 0, 0, SCREEN_W, SCREEN_H, 0, 170);
		fill(&c, 28, 120 - h / 2, 264, h, RGB(48, 50, 62));
		text_wrap(&c, FONT_TEXT, 14, 40, 120 - h / 2 + 26, 16, 240, 9, 0, C_TEXT, message);
	}
	display_flip(true);
}

/* All details of one game, with the full description */
static void details(void)
{
	const game_t *g = &games[sel];
	int skip = 0;
	for (;;) {
		canvas_t c = canvas();
		int x = 16, tx = x, w, lines, room;
		char s[200];
		fill(&c, 0, 0, SCREEN_W, SCREEN_H, C_BG);
		if (art.shot) { draw_image(&c, art.shot, LIST_W, 0, 110); for (int i = 0; i < 90; i++) shade(&c, LIST_W + i, 0, 1, SHOT_H, C_BG, 256 - i * 256 / 90); for (int i = 0; i < 60; i++) shade(&c, LIST_W, SHOT_H - 60 + i, SHOT_W, 1, C_BG, (i + 1) * 256 / 60); }
		if (art.box) { draw_box(&c, x, 100); tx = x + art.box->w + 12; }
		int y = 34, n = text_wrap(&c, FONT_BOLD, 20, tx, y, 21, SCREEN_W - tx - 12, 2, 0, C_TEXT, g->title);
		y += (n > 1 ? 2 : 1) * 21;
		by_line(g, s, sizeof(s));
		text_wrap(&c, FONT_TEXT, 14, tx, y - 2, 16, SCREEN_W - tx - 12, 1, 0, C_DIM, s);
		w = SCREEN_W - 40; room = 6;
		lines = text_wrap(0, FONT_TEXT, 15, 0, 0, 17, w, room, 0, 0, g->description);
		int max = lines > room ? lines - room : 0;
		if (skip > max) skip = max;
		text_wrap(&c, FONT_TEXT, 15, x, 124, 17, w, -room, skip, C_TEXT, g->description);
		if (max) { fill(&c, SCREEN_W - 10, 112, 3, 102, C_PANEL); fill(&c, SCREEN_W - 10, 112 + skip * 102 / lines, 3, 102 * room / lines, art.accent); }
		int hx = text(&c, FONT_BOLD, 13, x, 232, art.accent, "A");
		hx = text(&c, FONT_TEXT, 13, hx + 5, 232, C_DIM, "Play");
		hx = text(&c, FONT_BOLD, 13, hx + 16, 232, art.accent, "B");
		text(&c, FONT_TEXT, 13, hx + 5, 232, C_DIM, "Back");
		display_flip(true);
		while (input_idle(1000)) ;
		if (pressed & BTN(B_DOWN) && skip < max) skip++;
		if (pressed & BTN(B_UP) && skip > 0) skip--;
		if (pressed & (BTN(B_B) | BTN(B_X) | BTN(B_A) | BTN(B_START))) return;
	}
}

static void menu_background(uint16_t *dst, int stride)
{
	canvas_t c = { dst, stride, SCREEN_W, SCREEN_H };
	fill(&c, 0, 0, SCREEN_W, SCREEN_H, C_BG);
	if (art.shot) draw_image(&c, art.shot, LIST_W, (SCREEN_H - SHOT_H) / 2, 256);
}

static bool exists(const char *p) { struct stat st; return !stat(p, &st) && S_ISREG(st.st_mode); }

static void play(void)
{
	const game_t *g = &games[sel];
	const system_t *s = system_find(g->type);
	char core[600];
	char *args[32] = { "retropod-play", (char *)dir, core, g->rom, g->title };

	if (!*g->rom || !exists(g->rom)) { snprintf(message, sizeof(message), "The game file is missing: %s", *g->rom ? g->rom + strlen(dir) + 1 : "no \"rom\" in games.yaml"); return; }
	if (!s) { snprintf(message, sizeof(message), "No emulator is installed for games of type \"%s\".", g->type); return; }
	snprintf(core, sizeof(core), "%s/cores/%s", dir, s->core);
	if (!exists(core)) snprintf(core, sizeof(core), "%s/%s", CORES, s->core);
	if (!exists(core)) { snprintf(message, sizeof(message), "The emulator file %s is missing.", s->core); return; }
	for (int i = 0; i < s->noptions; i++) args[5 + i] = s->options[i];
	FILE *f = fopen(LAST, "w");
	if (f) { fputs(g->rom, f); fclose(f); }

	for (int i = 0; i < 2; i++) {	/* leave a clean screen in every buffer the player may show */
		canvas_t c = canvas();
		fill(&c, 0, 0, SCREEN_W, SCREEN_H, 0);
		display_flip(true);
	}
	execv(PLAYER, args);
	snprintf(message, sizeof(message), "The emulator could not be started.");
}

/* Empty card, broken YAML: explain, and look again when a button is pressed */
static void explain(const char *title, const char *body)
{
	canvas_t c = canvas();
	fill(&c, 0, 0, SCREEN_W, SCREEN_H, C_BG);
	text(&c, FONT_BOLD, 21, 24, 72, C_TEXT, title);
	text_wrap(&c, FONT_TEXT, 15, 24, 100, 19, 272, 7, 0, C_DIM, body);
	display_flip(true);
	while (input_idle(1000)) ;
}

int main(int argc, char **argv)
{
	char error[300], file[600];
	size_t len;

	dir = argc > 1 ? argv[1] : "games";
	if (!display_open()) { fprintf(stderr, "no display\n"); return 1; }
	input_open();
	settings_load(dir);
	settings_apply();
	display_refresh(0);
	snprintf(cache, sizeof(cache), "%s/.retropod/art", dir);
	mkdir(cache, 0755);
	snprintf(file, sizeof(file), "%s/systems.yaml", dir);
	systems_load(file);
	systems_load(SYSTEMS);

	while ((count = library_load(dir, &games, error, sizeof(error))) <= 0)
		explain(count ? "The game list has a problem" : "No games yet",
			count ? error : "Add your games to games.yaml on the card. README.txt next to it shows how.");
	rows = calloc(count, sizeof(*rows));

	char *last = read_file(LAST, 0), *err = read_file(ERROR, &len);
	for (int i = 0; last && i < count; i++) if (!strcmp(last, games[i].rom)) sel = i;
	if (err) { snprintf(message, sizeof(message), "%s", err); unlink(ERROR); }
	free(last); free(err);
	art_drop();

	bool dirty = true;
	for (;;) {
		if (dirty) { draw_main(); dirty = false; }

		/* Load pictures only while no button is pressed, one at a time */
		bool work = art.game != sel;
		int next = -1, top = first_row();
		for (int i = top; i < count && i < top + 6 && next < 0; i++) if (!rows[i].logo_tried) next = i;
		if (input_idle(work ? 60 : next >= 0 ? 1 : 2000)) {
			if (next >= 0) {
				rows[next].logo_tried = true;
				rows[next].logo = image_load(games[next].logo, LOGO_W, LOGO_H, false, cache);
				dirty = rows[next].logo != 0;
			} else if (work) { art_load(sel); dirty = true; }
			continue;
		}
		dirty = true;
		if (*message) { *message = 0; continue; }
		if (pressed & BTN(B_DOWN)) sel = (sel + 1) % count;
		if (pressed & BTN(B_UP)) sel = (sel + count - 1) % count;
		if (pressed & BTN(B_R)) sel = sel + 5 < count ? sel + 5 : count - 1;
		if (pressed & BTN(B_L)) sel = sel > 5 ? sel - 5 : 0;
		if (pressed & (BTN(B_A) | BTN(B_START))) play();
		if (pressed & BTN(B_X)) {
			art_load(sel);
			details();
			if (pressed & (BTN(B_A) | BTN(B_START))) play();
		}
		if (pressed & BTN(B_MENU)) { menu_t m = { "Settings", menu_background, 0, 0, 0 }; menu_run(&m); }
	}
}
