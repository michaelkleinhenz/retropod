/* Keys for volume and for on and off, the lid, the battery, the motor. GPL-2.0-or-later */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "audio.h"
#include "gfx.h"
#include "power.h"

bool power_hold = true;
void (*power_before)(bool off), (*power_after)(void);

#ifndef WITH_KEYS
void power_sleep(void) {}
bool power_battery(int *p, bool *c) { (void)p; (void)c; return false; }
void power_rumble(int s) { (void)s; }
void battery_draw(int a) { (void)a; }
bool volume_draw(canvas_t *c) { (void)c; return false; }
void volume_keep(void) {}
#else

static void put(const char *path, const char *v) { FILE *f = fopen(path, "w"); if (f) { fputs(v, f); fclose(f); } }

/* ---------------------------------------------------------------- volume */
static double volume_until; static bool volume_new;

static void volume(int by)
{
	int v = settings.volume + by;
	if (v >= 0 && v <= 10 && v != settings.volume) { settings.volume = v; audio_volume(v); volume_new = true; }
	volume_until = now() + 1.2;
}

void volume_keep(void)
{
	if (volume_new) { volume_new = false; settings_store("volume", settings.volume); }
	settings_flush();
}

bool volume_draw(canvas_t *c)
{
	if (now() >= volume_until) return false;
	const int w = 126, x = MID - w / 2, y = 10;
	fill(c, x, y, w, 20, RGB(20, 22, 32));
	fill(c, x + 8, y + 8, 3, 4, C_TEXT); fill(c, x + 11, y + 6, 2, 8, C_TEXT); fill(c, x + 13, y + 4, 2, 12, C_TEXT);
	for (int i = 0; i < 10; i++) { int h = 3 + i; fill(c, x + 22 + i * 10, y + 16 - h, 7, h, i < settings.volume ? RGB(255, 176, 46) : RGB(62, 66, 84)); }
	return true;
}

/* ---------------------------------------------------------------- battery */
static char supply[300], cable[300];	/* the folders of the battery and of the USB port */
static bool line(const char *folder, const char *name, char *s, int n)
{
	char path[340];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	FILE *f = fopen(path, "r");
	*s = 0;
	if (!f) return false;
	if (fgets(s, n, f)) s[strcspn(s, "\n")] = 0;
	fclose(f);
	return *s;
}

bool power_battery(int *percent, bool *charging)
{
	static double looked = -99; static int level = -1; static bool fed;
#ifdef HOST
	level = getenv("RETROPOD_BATTERY") ? atoi(getenv("RETROPOD_BATTERY")) : -1; fed = level < 0;
	(void)looked;
#else
	if (now() - looked > 5) {
		char s[40];
		looked = now();
		if (!*supply || !*cable) {
			DIR *d = opendir("/sys/class/power_supply"); struct dirent *e;
			while (d && (e = readdir(d))) {
				char folder[300];
				if (*e->d_name == '.') continue;
				snprintf(folder, sizeof(folder), "/sys/class/power_supply/%s", e->d_name);
				if (!line(folder, "type", s, sizeof(s))) continue;
				if (!strcmp(s, "Battery")) strcpy(supply, folder); else if (!strncmp(s, "USB", 3)) strcpy(cable, folder);
			}
			if (d) closedir(d);
		}
		level = *supply && line(supply, "capacity", s, sizeof(s)) ? atoi(s) : -1;
		fed = (*supply && line(supply, "status", s, sizeof(s)) && !strcmp(s, "Charging")) || (*cable && line(cable, "online", s, sizeof(s)) && atoi(s));
		/* The red light: soon empty */
		static int red = -1; int want = level >= 0 && level <= 10 && !fed;
		if (want != red) { put("/sys/class/leds/red:status/brightness", want ? "1" : "0"); red = want; }
	}
#endif
	*percent = level; *charging = fed;
	return level >= 0;
}

void battery_draw(int alpha)
{
	int level; bool fed; char s[12];
	if (alpha < 8 || !power_battery(&level, &fed)) return;
	const int x = SCREEN_W - 32, y = 9;
	const uint16_t c = fed ? RGB(92, 222, 120) : level <= 10 ? RGB(255, 82, 92) : C_TEXT;
	snprintf(s, sizeof(s), "%d", level > 100 ? 100 : level);
	gfx_round(&screen, x, y, 21, 11, 3, c, alpha);
	gfx_round(&screen, x + 1, y + 1, 19, 9, 2, RGB(14, 15, 20), alpha);
	shade(&screen, x + 21, y + 3, 2, 5, c, alpha);
	shade(&screen, x + 2, y + 2, 17 * (level > 100 ? 100 : level) / 100, 7, c, alpha);
	text_alpha = alpha;
	text(&screen, FONT_BOLD, 12, x - 4 - text_width(FONT_BOLD, 12, s), y + 10, C_TEXT, s);
	text_alpha = 256;
}

/* ---------------------------------------------------------------- motor */
static int motor = -1, effect = -1;
void power_motor(int fd) { if (motor < 0) motor = fd; }

void power_rumble(int strength)
{
	static int before;
	if (motor < 0 || strength == before) return;
	before = strength;
	struct ff_effect e = { .type = FF_RUMBLE, .id = effect, .u.rumble = { .strong_magnitude = strength, .weak_magnitude = 0 }, .replay = { .length = 5000 } };
	struct input_event go = { .type = EV_FF, .value = strength > 0 };
	if (strength > 0) { if (ioctl(motor, EVIOCSFF, &e) < 0) { motor = -1; return; } effect = e.id; }
	if (effect < 0) return;
	go.code = effect;
	if (write(motor, &go, sizeof(go)) < 0) motor = -1;
}

/* ---------------------------------------------------------------- sleeping and switching off */
static bool lid_closed, want_sleep, want_off; static double key_down, woke; static bool key_used;

void power_sleep(void) { want_sleep = true; }

bool power_event(int type, int code, int value)
{
	if (type == EV_SW && code == SW_LID) { lid_closed = value; if (value) want_sleep = true; return true; }
	if (type != EV_KEY) return false;
	if (code == KEY_VOLUMEUP || code == KEY_VOLUMEDOWN) { if (value) volume(code == KEY_VOLUMEUP ? 1 : -1); return true; }
	if (code != KEY_POWER) return false;
	if (value == 1) { key_down = now(); key_used = true; }
	else if (!value && key_down) { if (now() - key_down < 1.2) want_sleep = true; key_down = 0; }
	return true;
}

static void lights(bool on)
{
	put("/sys/class/leds/green:power/brightness", on ? "1" : "0");
	if (!on) put("/sys/class/leds/red:status/brightness", "0");
}

static double boot_time(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec + t.tv_nsec / 1e9; }

/* True: has slept */
static bool suspend(void)
{
	double t = boot_time();
	int fd = open("/sys/power/state", O_WRONLY | O_CLOEXEC);
	bool ok = fd >= 0 && write(fd, "mem", 3) == 3;
	if (!ok) fprintf(stderr, "cannot sleep: %s\n", strerror(errno));
	else fprintf(stderr, "slept %.0f s\n", boot_time() - t);
	if (fd >= 0) close(fd);
	return ok;
}

static void off(void)
{
	lights(false);
	execl("/bin/sh", "sh", "/bin/off", (char *)0);
}

static void *wake_usb(void *arg) { if (system("usbdrive wake 2>>/tmp/retropod.log")) {} return arg; }

static void go_to_sleep(void)
{
	const double since = boot_time();
	lights(false);
	for (int failed = 0;;) {
		key_used = false;
		if (failed < 3) {
			double t = boot_time();
			bool ok = suspend() && boot_time() - t > 1;
			failed = ok ? 0 : failed + 1;
			usleep(200000);
			input_drain();
			/* With the lid closed it was not the player who woke it up but a charger, for example: sleep on */
			if (ok && !lid_closed) break;
			continue;
		}
		/* The kernel refuses, or comes back at once. Then at least the screen is dark, and not for ever. */
		const bool was_closed = lid_closed;
		usleep(200000);
		input_drain();
		if (key_used || (was_closed && !lid_closed)) break;
		if (boot_time() - since > 600) off();
	}
	key_down = 0; want_sleep = want_off = false; woke = now();
	lights(true);
	run_aside(wake_usb, 0);
}

bool power_check(void)
{
	if (volume_new && now() >= volume_until) { volume_new = false; settings_store("volume", settings.volume); }
	if (key_down && now() - key_down >= 1.2) { want_off = true; key_down = 0; }
	if (power_hold) { want_sleep = want_off = false; return false; }
	if (!want_sleep && !want_off) return false;
	if (want_sleep && !want_off && now() - woke < 0.6) { want_sleep = false; return false; }	/* the press that woke it up */
	power_rumble(0);
	volume_keep();
	bool is_off = want_off;
	if (power_before) power_before(is_off);
	display_settle();
	display_brightness(0);
	audio_volume(0);	/* no click from the amplifier */
	if (is_off) off();
	go_to_sleep();
	display_restore();
	settings_apply();
	if (power_after) power_after();
	return true;
}
#endif
