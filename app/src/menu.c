/* The settings menu: over a running game, or over the game list. GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include "menu.h"

enum { CONTINUE, SAVE, LOAD, SCALING, SMOOTH, VOLUME, BRIGHTNESS, QUIT };
static const char *label[] = { "Continue", "Save state", "Load state", "Scaling", "Smoothing", "Volume", "Brightness", "Quit game" };
static const char *scale_name[] = { "Fit", "Full screen", "Original size" };
#define ACCENT RGB(255, 176, 46)
#define ROW 24

static int slot;	/* stays the same while the game runs */

static void level(canvas_t *c, int x, int y, int v, uint16_t on)
{
	for (int i = 0; i < 10; i++) fill(c, x + i * 8, y - 8, 6, 9, i < v ? on : RGB(70, 72, 84));
}

bool menu_run(const menu_t *m)
{
	static uint16_t bg[SCREEN_W * SCREEN_H], thumb[THUMB_W * THUMB_H];
	int items[8], n = 0, sel = 0, thumb_slot = -1;
	bool filled = false, sure = false, dirty = true, bg_dirty = true, quit = false;
	char note[48] = "";

	if (m->save) { items[n++] = CONTINUE; items[n++] = SAVE; items[n++] = LOAD; items[n++] = SCALING; items[n++] = SMOOTH; }
	items[n++] = VOLUME; items[n++] = BRIGHTNESS;
	if (m->save) items[n++] = QUIT;

	for (;;) {
		int it = items[sel];
		if (dirty) {
			canvas_t c = { display_back(), display_stride, SCREEN_W, SCREEN_H };
			int panel = 196, y0 = m->save ? 48 : 104;
			bool preview = it == SCALING || it == SMOOTH, slots = it == SAVE || it == LOAD;
			if (bg_dirty) { m->render(bg, SCREEN_W); bg_dirty = false; }
			for (int y = 0; y < SCREEN_H; y++) memcpy(c.px + y * c.stride, bg + y * SCREEN_W, SCREEN_W * 2);
			fill(&c, 0, 0, panel, SCREEN_H, C_BG);
			if (!preview) shade(&c, panel, 0, SCREEN_W - panel, SCREEN_H, C_BG, 150);
			text_wrap(&c, FONT_BOLD, 16, 14, m->save ? 25 : 80, 17, panel - 24, 1, 0, C_TEXT, m->title);
			for (int i = 0; i < n; i++) {
				int y = y0 + i * ROW, k = items[i];
				uint16_t col = i == sel ? C_TEXT : C_DIM;
				char v[24] = "";
				if (i == sel) { fill(&c, 0, y - 16, panel, ROW, RGB(52, 54, 68)); fill(&c, 0, y - 16, 4, ROW, ACCENT); }
				text(&c, FONT_TEXT, 15, 14, y, col, k == QUIT && sure ? "Press A again to quit" : label[k]);
				if (k == SAVE || k == LOAD) snprintf(v, sizeof(v), "Slot %d", slot + 1);
				if (k == SCALING) snprintf(v, sizeof(v), "%s", scale_name[settings.scaling]);
				if (k == SMOOTH) snprintf(v, sizeof(v), "%s", settings.smooth ? "On" : "Off");
				if (k == VOLUME) level(&c, 104, y, settings.volume, i == sel ? ACCENT : C_DIM);
				if (k == BRIGHTNESS) level(&c, 104, y, settings.brightness, i == sel ? ACCENT : C_DIM);
				if (*v) text(&c, FONT_BOLD, 15, 104, y, i == sel ? ACCENT : C_DIM, v);
			}
			if (slots) {
				int x = panel + 8, y = 62;
				if (thumb_slot != slot) { filled = m->thumb(slot, thumb); thumb_slot = slot; }
				fill(&c, x - 1, y - 1, THUMB_W + 2, THUMB_H + 2, C_DIM);
				if (filled) for (int j = 0; j < THUMB_H; j++) memcpy(c.px + (y + j) * c.stride + x, thumb + j * THUMB_W, THUMB_W * 2);
				else {
					fill(&c, x, y, THUMB_W, THUMB_H, C_PANEL);
					text(&c, FONT_TEXT, 13, x + (THUMB_W - text_width(FONT_TEXT, 13, "Empty")) / 2, y + 41, C_DIM, "Empty");
				}
				if (*note) text(&c, FONT_BOLD, 14, x, y + THUMB_H + 20, C_TEXT, note);
			}
			display_flip(true);
			dirty = false;
		}
		if (input_idle(1000)) continue;
		dirty = true;
		*note = 0;
		int dir = pressed & BTN(B_RIGHT) ? 1 : pressed & BTN(B_LEFT) ? -1 : 0;
		if (pressed & (BTN(B_UP) | BTN(B_DOWN))) { sel = (sel + (pressed & BTN(B_DOWN) ? 1 : n - 1)) % n; sure = false; continue; }
		if (pressed & (BTN(B_MENU) | BTN(B_B))) break;
		if (dir) switch (it) {
			case SAVE: case LOAD: slot = (slot + dir + SLOTS) % SLOTS; break;
			case SCALING: settings.scaling = (settings.scaling + dir + SCALE_COUNT) % SCALE_COUNT; bg_dirty = true; break;
			case SMOOTH: settings.smooth = !settings.smooth; bg_dirty = true; break;
			case VOLUME: if (settings.volume + dir >= 0 && settings.volume + dir <= 10) settings.volume += dir; settings_apply(); break;
			case BRIGHTNESS: if (settings.brightness + dir >= 1 && settings.brightness + dir <= 10) settings.brightness += dir; settings_apply(); break;
		}
		if (pressed & BTN(B_A)) {
			if (it == CONTINUE) break;
			if (it == SAVE) { snprintf(note, sizeof(note), m->save(slot) ? "Saved" : "Could not save"); thumb_slot = -1; }
			if (it == LOAD) { if (m->load(slot)) break; snprintf(note, sizeof(note), filled ? "Could not load" : "Nothing saved here"); }
			if (it == SCALING) { settings.scaling = (settings.scaling + 1) % SCALE_COUNT; bg_dirty = true; }
			if (it == SMOOTH) { settings.smooth = !settings.smooth; bg_dirty = true; }
			if (it == QUIT) { if (sure) { quit = true; break; } sure = true; }
		}
	}
	settings_save();
	return quit;
}
