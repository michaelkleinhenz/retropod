/* The settings menu: slides over a running game, or over the shelf. GPL-2.0-or-later */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gfx.h"
#include "menu.h"
#include "power.h"

enum { SHOW, CONTINUE, SAVE, LOAD, SCALING, SMOOTH, VOLUME, BRIGHTNESS, SPEED, USB, BUTTONS, QUIT };
static const char *label[] = { "Show", "Continue", "Save state", "Load state", "Scaling", "Smoothing", "Volume", "Brightness", "Speed", "Connect to a computer", "Set up buttons", "Quit game" };
static const char *show_name[] = { "All games", "Favorites" };
static const char *scale_name[] = { "Fit", "Full screen", U > 1 ? "Sharp" : "Original" };
#define PANEL (196 + WIDER / 2)

static int slot;	/* stays the same while the game runs */
static uint16_t behind[PX_W * PX_H], glass[PX_W * PX_H];

static void prepare(const menu_t *m)
{
	if (m->render) m->render(behind, PX_W); else memcpy(behind, screen.px, sizeof(behind));
	gfx_frost(glass, behind);
	for (int i = 0; i < PX_W * PX_H; i++) glass[i] = colour_mix(glass[i], RGB(10, 11, 18), 176);
}

bool menu_run(const menu_t *m)
{
	static uint16_t thumb[THUMB_W * THUMB_H];
	const int ROW = m->save ? 21 : 24;	/* a game has more of them */
	int items[12], n = 0, sel = 0, thumb_slot = -1;
	bool filled = false, sure = false, quit = false, leaving = false;
	float open = 0, bar = 0, dim = 0, kick = 0, side = 0; double before = now();
	uint16_t accent = m->accent ? m->accent : RGB(255, 176, 46);
	char note[48] = "";

	if (m->save) { items[n++] = CONTINUE; items[n++] = SAVE; items[n++] = LOAD; }
	if (m->filter) items[n++] = SHOW;
	items[n++] = SCALING; items[n++] = SMOOTH;
	items[n++] = VOLUME; items[n++] = BRIGHTNESS;
	if (m->save) items[n++] = SPEED;
	if (m->usb) items[n++] = USB;
	if (m->buttons) items[n++] = BUTTONS;
	if (m->save) items[n++] = QUIT;
	prepare(m);

	for (;;) {
		int it = items[sel], y0 = m->save ? 58 : 68;
		bool preview = m->save && (it == SCALING || it == SMOOTH), slots = it == SAVE || it == LOAD;
		double t = now();
		float dt = clampf((float)(t - before), 0, 0.05f);
		before = t;
		open = approach(open, !leaving, dt / (leaving ? 0.16f : 0.26f));
		bar += (sel - bar) * clampf(dt * 20, 0, 1);
		dim = approach(dim, preview ? 0 : 1, dt / 0.2f);
		side = approach(side, slots, dt / 0.2f);
		kick = approach(kick, 0, dt / 0.18f);
		if (leaving && open <= 0) break;

		float k = leaving ? ease_in(open) : ease_out(open);
		int left = (int)((k - 1) * PANEL), y, gone = -left * U;
		memcpy(screen.px, behind, sizeof(behind));
		if (quit) gfx_fade(0, (int)((1 - open) * 256));
		else if (dim > 0) gfx_fade(0, (int)(120 * dim * k));
		for (y = 0; y < PX_H && left > -PANEL; y++) memcpy(screen.px + y * PX_W, glass + y * PX_W + gone, (PANEL * U - gone) * 2);
		shade(&screen, PANEL + left - 1, 0, 1, SCREEN_H, accent, 150);
		text_wrap(&screen, FONT_TITLE, 19, left + 16, m->save ? 30 : 36, 18, PANEL - 28, 1, 0, C_TEXT, m->title);

		float bend = 1 - fabsf(sel - bar) * 0.10f;	/* the marker stretches while it moves */
		gfx_round(&screen, left + 8, (int)(y0 + bar * ROW + 0.5f) - 17, PANEL - 16, (int)(ROW * (2 - clampf(bend, 0.8f, 1))), 7, accent, 256);
		for (int i = 0; i < n; i++) {
			int row = items[i], x = left + 16, vx = left + 108;
			bool on = fabsf(i - bar) < 0.5f;
			uint16_t ink = on ? RGB(12, 13, 18) : C_TEXT;
			char v[24] = "";
			y = y0 + i * ROW;
			if (on && row == it && !leaving) vx += (int)(kick * 7);
			text(&screen, on ? FONT_BOLD : FONT_TEXT, 15, x, y, ink, row == QUIT && sure ? "Press A again to quit" : label[row]);
			if (row == SAVE || row == LOAD) for (int s = 0; s < SLOTS; s++) {
				bool here = s == slot;
				gfx_round(&screen, vx + s * 14 - (here ? 2 : 0), y - 9 - (here ? 2 : 0), here ? 12 : 8, here ? 12 : 8, 6, ink, here ? 256 : 90);
			}
			if (row == SCALING) snprintf(v, sizeof(v), "%s", scale_name[settings.scaling]);
			if (row == SHOW) snprintf(v, sizeof(v), "%s", show_name[settings.filter]);
			if (row == SPEED) snprintf(v, sizeof(v), "%s", settings.speed ? "Fast" : "Normal");
			if (row == SMOOTH) snprintf(v, sizeof(v), "%s", settings.smooth ? "On" : "Off");
			if (row == VOLUME || row == BRIGHTNESS) {
				int level = row == VOLUME ? settings.volume : settings.brightness;
				for (int s = 0; s < 10; s++) { int h = 4 + s * 7 / 9; shade(&screen, left + 108 + s * 7, y - h + 1, 5, h, ink, s < level ? 256 : 70); }
			}
			if (*v) text(&screen, FONT_BOLD, 15, vx, y, ink, v);
		}
		if (!m->save) text_wrap(&screen, FONT_TEXT, 13, left + 16, 236, 14, PANEL - 24, 1, 0, C_DIM, "A game can have its own");
		if (side > 0 && m->thumb) {
			if (thumb_slot != slot) { filled = m->thumb(slot, thumb); thumb_slot = slot; }
			int x = PANEL + 8 + (int)((1 - ease_out(side) * k) * 130), h = THUMB_H;
			y = 78;
			char s[24]; snprintf(s, sizeof(s), "Slot %d", slot + 1);
			gfx_round(&screen, x - 2, y - 2, THUMB_W + 4, h + 4, 3, filled ? accent : RGB(90, 94, 110), 256);
			if (filled) gfx_picture(thumb, THUMB_W, THUMB_H, x, y, THUMB_W, h); else fill(&screen, x, y, THUMB_W, h, RGB(24, 26, 34));
			if (!filled && x + THUMB_W < SCREEN_W) text(&screen, FONT_TEXT, 14, x + (THUMB_W - text_width(FONT_TEXT, 14, "Empty")) / 2, y + 41, C_DIM, "Empty");
			text(&screen, FONT_BOLD, 15, x, y - 9, C_TEXT, s);
			if (*note) text(&screen, FONT_BOLD, 15, x, y + h + 20, C_TEXT, note);
		}
		battery_draw((int)(256 * k));
		volume_draw(&screen);
		screen_show();
		input_poll();
		if (!pressed || leaving) continue;

		int dir = pressed & BTN(B_RIGHT) ? 1 : pressed & BTN(B_LEFT) ? -1 : 0;
		*note = 0;
		if (pressed & (BTN(B_UP) | BTN(B_DOWN))) { sel = (sel + (pressed & BTN(B_DOWN) ? 1 : n - 1)) % n; sure = false; continue; }
		if (pressed & (BTN(B_MENU) | BTN(B_B))) { leaving = true; continue; }
		bool again = false;	/* the picture behind has changed */
		if (dir) kick = dir;
		if (dir) switch (it) {
			case SAVE: case LOAD: slot = (slot + dir + SLOTS) % SLOTS; break;
			case SHOW: settings.filter = (settings.filter + dir + SHOW_COUNT) % SHOW_COUNT; break;
			case SCALING: settings.scaling = (settings.scaling + dir + SCALE_COUNT) % SCALE_COUNT; again = true; break;
			case SMOOTH: settings.smooth = !settings.smooth; again = true; break;
			case SPEED: settings.speed = !settings.speed; settings_apply(); break;
			case VOLUME: if (settings.volume + dir >= 0 && settings.volume + dir <= 10) settings.volume += dir; settings_apply(); break;
			case BRIGHTNESS: if (settings.brightness + dir >= 1 && settings.brightness + dir <= 10) settings.brightness += dir; settings_apply(); break;
		}
		if (pressed & BTN(B_A)) {
			if (it == SHOW) settings.filter = (settings.filter + 1) % SHOW_COUNT;
			if (it == CONTINUE) leaving = true;
			if (it == SAVE) { snprintf(note, sizeof(note), m->save(slot) ? "Saved" : "Could not save"); thumb_slot = -1; }
			if (it == LOAD) { if (m->load(slot)) leaving = true; else snprintf(note, sizeof(note), filled ? "Could not load" : "Nothing saved"); }
			if (it == SPEED) { settings.speed = !settings.speed; settings_apply(); }
			if (it == USB) { settings_save(); m->usb(); before = now(); }
			if (it == BUTTONS) { m->buttons(); before = now(); }
			if (it == SCALING) { settings.scaling = (settings.scaling + 1) % SCALE_COUNT; again = true; }
			if (it == SMOOTH) { settings.smooth = !settings.smooth; again = true; }
			if (it == QUIT) { if (sure) quit = leaving = true; sure = true; }
		}
		if (again && m->render) prepare(m);
	}
	if (quit) { fill(&screen, 0, 0, SCREEN_W, SCREEN_H, 0); screen_show(); }
	settings_save();
	return quit;
}
