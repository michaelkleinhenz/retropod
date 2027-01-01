/* The card as a drive on a computer, and updates. The work is done by the scripts usbdrive and update. GPL-2.0-or-later */
#include <dirent.h>
#include <glob.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include "gfx.h"
#include "power.h"
#include "usb.h"

#define ASKED "/tmp/retropod.usb"
#define STATUS "/tmp/retropod.status"
#define ERROR "/tmp/retropod.error"
#define LUN "/sys/kernel/config/usb_gadget/g1/functions/mass_storage.0/lun.0/file"
#define ACCENT RGB(72, 200, 250)

/* ---------------------------------------------------------------- what the port says */
/* Files in /sys have no size, so read_file() does not work for them */
static bool line(const char *path, char *s, int n)
{
	FILE *f = fopen(path, "r");
	*s = 0;
	if (!f) return false;
	if (fgets(s, n, f)) s[strcspn(s, "\n")] = 0;
	fclose(f);
	return true;
}

enum { NOTHING, QUIET, COMPUTER };
/* QUIET: there was a computer, but it sleeps or the cable is out; the chip cannot tell which.
 * A charger never gets beyond NOTHING. */
static int other_end(void)
{
#ifdef HOST
	const char *e = getenv("RETROPOD_USB");
	return e ? atoi(e) : NOTHING;
#endif
	static char udc[300];
	char s[40];
	if (!*udc) {
		DIR *d = opendir("/sys/class/udc");
		struct dirent *e;
		while (d && (e = readdir(d))) if (*e->d_name != '.') snprintf(udc, sizeof(udc), "/sys/class/udc/%s/state", e->d_name);
		if (d) closedir(d);
	}
	if (!line(udc, s, sizeof(s)) || strcmp(s, "configured")) return NOTHING;
	return line("/sys/bus/gadget/devices/gadget.0/suspended", s, sizeof(s)) && atoi(s) ? QUIET : COMPUTER;
}

/* The answer holds until the cable has been out for a while: when the port changes its function,
 * or after a game, the same computer turns up again within a few seconds */
bool usb_wants_question(void)
{
	static double looked, since, gone; static bool there;
	double t = now();
	if (t - looked > 0.4) {
		bool is = other_end() == COMPUTER;
		if (is && !there) since = t;
		if (!is && (there || !looked)) gone = t;
		there = is; looked = t;
		if (!there && t - gone > 8) unlink(ASKED);
	}
	return there && t - since > 1 && access(ASKED, F_OK);
}
void usb_answered(void) { FILE *f = fopen(ASKED, "w"); if (f) fclose(f); }

/* Sectors read and written since the start */
static void traffic(unsigned *rd, unsigned *wr)
{
	static char path[80];
	char s[200];
	if (!*path && line("/tmp/card", s, sizeof(s))) {
		char *p = strstr(s, " G=/dev/");
		if (p) { p += 8; p[strcspn(p, " ")] = 0; snprintf(path, sizeof(path), "/sys/class/block/%.40s/stat", p); }
	}
	*rd = *wr = 0;
	if (line(path, s, sizeof(s))) sscanf(s, "%*u %*u %u %*u %*u %*u %u", rd, wr);
}

/* ---------------------------------------------------------------- work in the background */
static volatile int result;	/* -1 while it runs */
static void *work(void *command)
{
	int r = system(command);
	result = WIFEXITED(r) ? WEXITSTATUS(r) : 1;
	return 0;
}
static void begin(const char *command) { result = -1; if (!run_aside(work, (void *)command)) work((void *)command); }

/* ---------------------------------------------------------------- picture */
static void centred(int font, int size, int y, uint16_t c, const char *s)
{
	text(&screen, font, size, (SCREEN_W - text_width(font, size, s)) / 2, y, c, s);
}

/* flow: 0 nothing, 1 to the device, -1 to the computer */
static void draw(const char *title, const char *a, const char *b, const char *key, bool on, int flow)
{
	enum { X = WIDER / 2 };	/* the picture is as wide as the first device */
	static uint16_t still[PX_W * PX_H]; static bool have; static char version[40];
	float t = (float)fmod(now(), 628.3);
	if (!have) {	/* what does not move is drawn once: the processor is needed for the copying */
		const uint16_t metal = RGB(196, 202, 220), dark = RGB(22, 25, 38);
		fill(&screen, 0, 0, SCREEN_W, SCREEN_H, RGB(8, 9, 16));
		gfx_glow(X + 84, 110, 140, 100, RGB(30, 80, 170), 130);
		gfx_glow(X + 240, 110, 140, 100, RGB(150, 40, 90), 130);
		gfx_round(&screen, X + 40, 68, 84, 56, 6, metal, 256); gfx_round(&screen, X + 44, 72, 76, 48, 3, dark, 256);
		gfx_round(&screen, X + 30, 125, 104, 7, 3, metal, 256);
		gfx_round(&screen, X + 200, 74, 88, 48, 8, metal, 256); gfx_round(&screen, X + 219, 79, 50, 38, 2, dark, 256);
		fill(&screen, X + 208, 90, 3, 11, dark); fill(&screen, X + 204, 94, 11, 3, dark);
		gfx_round(&screen, X + 275, 98, 5, 5, 2, RGB(92, 222, 120), 256); gfx_round(&screen, X + 280, 92, 5, 5, 2, RGB(255, 82, 92), 256);
		gfx_round(&screen, X + 270, 92, 5, 5, 2, RGB(64, 170, 255), 256); gfx_round(&screen, X + 275, 86, 5, 5, 2, RGB(255, 206, 62), 256);
		line("/etc/retropod/version", version, sizeof(version));
		memcpy(still, screen.px, sizeof(still)); have = true;
	}
	memcpy(screen.px, still, sizeof(still));
	centred(FONT_TITLE, 24, 42, C_TEXT, title);
	for (int i = 0; i < 9; i++) {	/* the cable: dots that run while something is copied */
		float p = i / 9.0f + (flow ? (float)fmod(t * 0.9f, 1) * flow + 1 : 0);
		p -= floorf(p);
		int x = X + 136 + (int)(p * 62), edge = p < 0.12f ? (int)(p / 0.12f * 256) : p > 0.88f ? (int)((1 - p) / 0.12f * 256) : 256;
		gfx_round(&screen, x - 2, 96, 5, 5, 2, on ? ACCENT : RGB(90, 94, 110), flow ? edge : 256);
	}
	if (on) {	/* the same folder on both sides */
		int glow = flow ? 256 : 190 + (int)(60 * sinf(t * 2));
		for (int i = 0; i < 2; i++) {
			int x = X + (i ? 232 : 68), y = i ? 88 : 84;
			gfx_round(&screen, x, y, 12, 8, 2, RGB(255, 190, 60), glow); gfx_round(&screen, x, y + 3, 25, 17, 2, RGB(255, 206, 92), glow);
		}
	}
	if (a) centred(FONT_BOLD, 15, 160, C_TEXT, a);
	if (b) text_wrap(&screen, FONT_TEXT, 14, X + 28, 181, 17, 266, 2, 0, C_DIM, b);
	if (key) hint(28, 229, "B", key, ACCENT, 256);
	int w = text_width(FONT_TEXT, 12, version);
	text(&screen, FONT_TEXT, 12, SCREEN_W - 12 - w, 229, RGB(110, 114, 130), version);
	screen_show();
}

static void wait_for_work(const char *title, const char *a)
{
	char s[120];
	while (result < 0) {
		if (!a) line(STATUS, s, sizeof(s));
		draw(title, a, a ? 0 : s, 0, !a, !a);
		input_idle(120);
	}
}

/* ---------------------------------------------------------------- */
void usb_run(const char *dir)
{
	char s[300], command[400];
	unsigned rd, wr, rd0, wr0, rd_before = 0, wr_before = 0;
	double started, looked = 0, moved = -9, ejected = 0, quiet = 0, touched, sure = 0, busy = 0, pause = 0;
	int state = NOTHING, flow = 0;
	bool seen = false, dim = false;

	power_hold = true;	/* the computer is using the card */
	settings_load(dir);
	settings_apply();
	setpriority(PRIO_PROCESS, 0, 5);
	begin("usbdrive start 2>>/tmp/retropod.log");
	wait_for_work("One moment", "Getting the card ready");
	if (result) {
		FILE *f = fopen(ERROR, "w");
		if (f) { fputs("The card could not be shown to the computer. Please switch off and on, and try again.", f); fclose(f); }
		return;
	}
	started = touched = now();
	traffic(&rd0, &wr0);
	for (;;) {
		double t = now();
		if (t - looked > 0.25) {
			looked = t;
			state = other_end();
			if (state == COMPUTER) seen = true;
			traffic(&rd, &wr);
			if (wr != wr_before || rd != rd_before) {
				/* A computer resets a drive that does not answer for 30 seconds; this shows it */
				if (moved > 0 && t - moved < 35) { busy += t - moved < 2 ? t - moved : 0; if (t - moved > pause) pause = t - moved; }
			}
			if (wr != wr_before) { flow = 1; moved = t; } else if (rd != rd_before && t - moved > 0.6) { flow = -1; moved = t; }
			else if (t - moved > 1.2) flow = 0;
			if (flow) touched = t;
			rd_before = rd; wr_before = wr;
			/* Ejecting takes the drive out of the port again */
			bool in = line(LUN, s, sizeof(s)) && *s;
			if (in || !seen) ejected = 0; else if (!ejected) ejected = t;
			if (state != QUIET) quiet = 0; else if (!quiet) quiet = t;
		}
		if (ejected && t - ejected > 0.7) break;
		bool away = quiet && t - quiet > 2;
		if (sure && t - sure > 6) sure = 0;
		if (sure) draw("Not ejected yet", "Files may still be missing", "Eject the drive on the computer first, so that it writes everything. Press B again to stop anyway.", "Stop anyway", true, flow);
		else if (away) draw("The computer is quiet", "Is it asleep, or is the cable out?", "If you have copied everything, go back to your games.", "Back", false, 0);
		else if (seen) {
			unsigned mb = (wr - wr0) / 2048;
			if (flow > 0) snprintf(s, sizeof(s), "Copying, %u MB so far", mb); else snprintf(s, sizeof(s), flow ? "Reading" : "Open the drive GAMES there");
			draw("On your computer", s, "Add games, or copy retropod-update.zip onto the drive. Eject it when you are done.", "Stop", true, flow);
		}
		else if (t - started < 8) draw("One moment", "Looking for a computer", 0, "Back", false, 0);
		else draw("Connect the cable", "No computer found yet", "Use the USB-C port and a cable that also carries data. A charger is not enough.", "Back", false, 0);

		input_idle(flow ? 180 : 60);
		if (t - touched > 90 && !dim) { display_brightness(1); dim = true; }
		if (dim && (pressed || (flow == 0 && away))) { display_brightness(settings.brightness); dim = false; touched = now(); continue; }
		if (pressed) touched = now();
		if (pressed & BTN(B_B)) { if (!seen || away || sure) break; sure = now(); }
		else if (pressed) sure = 0;
	}
	if (dim) display_brightness(settings.brightness);

	fprintf(stderr, "usb: %s, %u MB written and %u MB read, %.0f s busy, longest pause %.1f s\n",
		ejected ? "ejected" : seen ? "stopped" : "no computer", (wr - wr0) / 2048, (rd - rd0) / 2048, busy, pause);
	setpriority(PRIO_PROCESS, 0, 0);
	begin("usbdrive stop >>/tmp/retropod.log 2>>/tmp/retropod.log");
	wait_for_work("One moment", "Taking the card back");
	usb_answered();	/* the computer is still there, but it has had its turn */
	glob_t g;
	snprintf(command, sizeof(command), "%s/retropod-update*.zip", dir);
	if (!glob(command, 0, 0, &g)) {
		snprintf(command, sizeof(command), "update '%s'", dir);
		begin(command);
		wait_for_work("RetroPod update", 0);
	}
	globfree(&g);
	unlink(STATUS);
}
