/*
 * Display, button and sound test. GPL-2.0-or-later
 * fbtest --select-held: exit status 0 if Select is down right now.
 * Needs a 16 bit RGB565 framebuffer; flips between buffers if the driver has them.
 */
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "font8x8.h"	/* static const unsigned char font8x8[2048] */

#define RGB(r, g, b) (uint16_t)(((r) >> 3 << 11) | ((g) >> 2 << 5) | ((b) >> 3))
#define WHITE RGB(255, 255, 255)
#define GREY RGB(150, 150, 150)
#define BL "/sys/class/backlight/backlight/brightness"

static const struct { int code; const char *name; int x, y; } keys[] = {
	{ KEY_UP, "Up", 56, 92 }, { KEY_DOWN, "Down", 48, 140 },
	{ KEY_LEFT, "Left", 16, 116 }, { KEY_RIGHT, "Right", 80, 116 },
	{ KEY_LEFTCTRL, "A", 256, 140 }, { KEY_LEFTALT, "B", 288, 116 },
	{ KEY_SPACE, "X", 224, 116 }, { KEY_LEFTSHIFT, "Y", 256, 92 },
	{ KEY_TAB, "L", 16, 52 }, { KEY_BACKSPACE, "R", 288, 52 },
	{ KEY_RIGHTCTRL, "Select", 88, 180 }, { KEY_ENTER, "Start", 184, 180 },
	{ KEY_ESC, "Menu", 144, 52 },
};
#define NKEYS (int)(sizeof(keys) / sizeof(keys[0]))

static struct fb_var_screeninfo var;
static int fb, W, H, pitch, buffers, cur;
static uint16_t *mem, *px;
static unsigned seen, held;

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void rect(int x, int y, int w, int h, uint16_t c)
{
	for (int j = y; j < y + h; j++)
		for (int i = x; i < x + w; i++)
			if (i >= 0 && j >= 0 && i < W && j < H) px[j * pitch + i] = c;
}

static void text(int x, int y, const char *s, uint16_t c)
{
	for (; *s; s++, x += 8)
		for (int j = 0; j < 8; j++)
			for (int i = 0; i < 8; i++)
				if (font8x8[(unsigned char)*s * 8 + j] & (0x80 >> i)) rect(x + i, y + j, 1, 1, c);
}

static void flip(void)
{
	int arg = 0;
	var.yoffset = cur * H;
	if (buffers > 1) ioctl(fb, FBIOPAN_DISPLAY, &var);
	ioctl(fb, FBIO_WAITFORVSYNC, &arg);
	cur = (cur + 1) % buffers;
	px = mem + cur * H * pitch;
}

static void page_bars(double fps)
{
	static const struct { uint16_t c; const char *n; } bar[] = {
		{ RGB(255, 0, 0), "Red" }, { RGB(0, 255, 0), "Green" }, { RGB(0, 0, 255), "Blue" },
		{ RGB(255, 255, 0), "Yel" }, { RGB(0, 255, 255), "Cyan" }, { RGB(255, 0, 255), "Mag" },
		{ WHITE, "White" }, { 0, "Black" },
	};
	char s[64];
	for (int i = 0; i < 8; i++) {
		rect(i * W / 8, 0, W / 8, H, bar[i].c);
		text(i * W / 8 + 2, 40, bar[i].n, i == 7 || i == 2 ? WHITE : 0);
	}
	rect(20, 90, W - 40, 104, 0);
	text(32, 100, "RetroPod on TrimUI Model S", WHITE);
	snprintf(s, sizeof(s), "%dx%d, %.2f Hz, %d buffers", W, H, fps, buffers);
	text(32, 116, s, GREY);
	text(32, 136, "A        next page", WHITE);
	text(32, 148, "B        sound test", WHITE);
	text(32, 160, "Up/Down  brightness", WHITE);
	text(32, 172, "Menu     save report to SD", WHITE);
	/* One pixel frame: all four edges must be visible */
	rect(0, 0, W, 1, WHITE); rect(0, H - 1, W, 1, WHITE);
	rect(0, 0, 1, H, WHITE); rect(W - 1, 0, 1, H, WHITE);
}

static void page_ramps(void)
{
	for (int i = 0; i < W; i++) {
		int v = i * 255 / (W - 1);
		rect(i, 20, 1, 50, RGB(v, 0, 0)); rect(i, 70, 1, 50, RGB(0, v, 0));
		rect(i, 120, 1, 50, RGB(0, 0, v)); rect(i, 170, 1, 50, RGB(v, v, v));
	}
	text(8, 6, "Ramps: dark on the left, even steps", WHITE);
}

static void page_motion(int frame)
{
	int x = frame * 4 % W;
	rect(x, 0, 12, H, WHITE);
	rect(0, frame % H, W, 3, RGB(255, 80, 0));
	text(8, 6, "Motion: the bar must stay in one piece", GREY);
}

static void page_keys(void)
{
	text(8, 6, "Press every button. Green: seen", WHITE);
	for (int i = 0; i < NKEYS; i++) {
		int w = strlen(keys[i].name) * 8 + 8;
		uint16_t c = held >> i & 1 ? RGB(255, 160, 0) : seen >> i & 1 ? RGB(0, 150, 0) : RGB(60, 60, 60);
		rect(keys[i].x - 4, keys[i].y - 6, w, 20, c);
		text(keys[i].x, keys[i].y, keys[i].name, WHITE);
	}
}

static void brightness(int step)
{
	int v = 6;
	FILE *f = fopen(BL, "r");
	if (f) { if (fscanf(f, "%d", &v) != 1) v = 6; fclose(f); }
	v += step;
	if (v < 1) v = 1;
	if (v > 10) v = 10;
	f = fopen(BL, "w");
	if (f) { fprintf(f, "%d", v); fclose(f); }
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "--select-held")) {
		unsigned char down[KEY_MAX / 8 + 1] = { 0 };
		int f = open("/dev/input/event0", O_RDONLY);
		if (f < 0 || ioctl(f, EVIOCGKEY(sizeof(down)), down) < 0) return 1;
		return down[KEY_RIGHTCTRL / 8] >> (KEY_RIGHTCTRL % 8) & 1 ? 0 : 1;
	}
	struct fb_fix_screeninfo fix;
	struct input_event ev;
	int page = 0, frame = 0, kbd, tty, arg = 0;
	double t0, fps;
	FILE *log = fopen("/tmp/keys.txt", "a"), *info = fopen("/tmp/display.txt", "w");

	fb = open("/dev/fb0", O_RDWR);
	if (fb < 0 || !log || !info || ioctl(fb, FBIOGET_VSCREENINFO, &var) || ioctl(fb, FBIOGET_FSCREENINFO, &fix)) {
		perror("fbtest"); return 1;
	}
	W = var.xres; H = var.yres; pitch = fix.line_length / 2;
	buffers = var.yres_virtual / H;
	if (var.bits_per_pixel != 16) { fprintf(stderr, "fbtest: %d bpp\n", var.bits_per_pixel); return 1; }
	px = mem = mmap(0, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
	if (mem == MAP_FAILED) { perror("mmap"); return 1; }
	tty = open("/dev/tty1", O_RDWR);
	if (tty >= 0) ioctl(tty, KDSETMODE, KD_GRAPHICS);
	kbd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);

	ioctl(fb, FBIO_WAITFORVSYNC, &arg);
	t0 = now();
	for (int i = 0; i < 120; i++) if (ioctl(fb, FBIO_WAITFORVSYNC, &arg)) break;
	fps = 120 / (now() - t0);
	fprintf(info, "%s %dx%d, %d buffers, vsync %.3f Hz\n", fix.id, W, H, buffers, fps);
	t0 = now();
	for (int i = 0; i < 20; i++) rect(0, 0, W, H, i);
	fprintf(info, "plain fill: %.1f ms per frame\n", (now() - t0) * 50);
	fclose(info);

	for (;; frame++) {
		struct pollfd p = { .fd = kbd, .events = POLLIN };
		rect(0, 0, W, H, 0);
		if (page == 0) page_bars(fps);
		if (page == 1) page_ramps();
		if (page == 2) page_motion(frame);
		if (page == 3) page_keys();
		flip();
		if (kbd < 0) { usleep(10000); continue; }
		if (page != 2) poll(&p, 1, 250);	/* still pages: wait for a button */
		while (read(kbd, &ev, sizeof(ev)) == sizeof(ev)) {
			if (ev.type != EV_KEY || ev.value == 2) continue;
			for (int i = 0; i < NKEYS; i++) {
				if (keys[i].code != ev.code) continue;
				if (!ev.value) { held &= ~(1u << i); continue; }
				held |= 1u << i; seen |= 1u << i;
				fprintf(log, "%s (%d)\n", keys[i].name, ev.code); fflush(log);
			}
			if (!ev.value) continue;
			if (ev.code == KEY_LEFTCTRL) page = (page + 1) % 4;
			if (ev.code == KEY_UP) brightness(1);
			if (ev.code == KEY_DOWN) brightness(-1);
			if (ev.code == KEY_LEFTALT && page != 3) { if (system("soundtest &")) {} }
			if (ev.code == KEY_ESC && page != 3) { if (system("savelog &")) {} }
		}
	}
}
