/* RetroPod shared code. GPL-2.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "gfx.h"
#include "audio.h"
#include "power.h"
#ifndef HOST
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#ifdef HOST
static int host_frames;
double now(void) { return 1 + host_frames / 60.0; }	/* the same in every run */
#else
double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}
#endif

bool run_aside(void *(*work)(void *), void *arg)
{
	pthread_attr_t a; pthread_t t;
	pthread_attr_init(&a);
	pthread_attr_setstacksize(&a, 256 * 1024);
	pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	int e = pthread_create(&t, &a, work, arg);
	pthread_attr_destroy(&a);
	if (e) fprintf(stderr, "no thread: %s\n", strerror(e));
	return !e;
}

/* ---------------------------------------------------------------- display */
#if defined(HOST) || !defined(WITH_KMS)
int display_stride;
void display_refresh(int millihertz);
#endif
unsigned held, pressed;
static const int face_codes[4] = { 29, 56, 57, 42 }	/* KEY_LEFTCTRL, KEY_LEFTALT, KEY_SPACE, KEY_LEFTSHIFT */, face_buttons[4] = { B_A, B_B, B_X, B_Y };


static void sys_write(const char *path, int v)
{
	FILE *f = fopen(path, "w");
	if (f) { fprintf(f, "%d", v); fclose(f); }
}
#define BACKLIGHT "/sys/class/backlight/backlight/"
#ifdef WITH_KEYS
void display_brightness(int level)
{
	static int most;
	if (!most) {
		FILE *f = fopen(BACKLIGHT "max_brightness", "r");
		if (!f || fscanf(f, "%d", &most) != 1 || most < 10) most = 10;
		if (f) fclose(f);
	}
	/* The kernel has taken care of the eye already: equal steps look equal */
	sys_write(BACKLIGHT "brightness", level ? most * (level * 9 + 10) / 100 : 0);
}
#else
void display_brightness(int level) { sys_write(BACKLIGHT "brightness", level); }
#endif
#if defined(HOST) || !defined(WITH_KMS)
void display_refresh(int millihertz) { sys_write("/sys/module/trimuifb/parameters/refresh", millihertz); }
double display_hz(void) { return 0; }
void display_settle(void) {}
void display_restore(void) {}
#endif

#ifdef HOST
/*
 * Development build: draws to memory. RETROPOD_SCRIPT holds actions, one per
 * frame: button names, "wait:N" frames, "shot:FILE.ppm", "quit".
 */
static uint16_t host_px[PX_W * PX_H];
static char *script; static int script_wait;
bool display_open(void) { display_stride = PX_W; return true; }
uint16_t *display_back(void) { return host_px; }
void display_flip(bool wait)
{
	static FILE *film;	/* RETROPOD_FILM: every frame, RGB565, one after the other */
	char *name = getenv("RETROPOD_FILM");
	(void)wait;
	host_frames++;
	if (getenv("RETROPOD_TIMING")) {	/* microseconds since the last frame, for speed tests */
		static struct timespec last; struct timespec t;
		clock_gettime(CLOCK_MONOTONIC, &t);
		fprintf(stderr, "%d %ld\n", host_frames, (long)((t.tv_sec - last.tv_sec) * 1000000L + (t.tv_nsec - last.tv_nsec) / 1000));
		last = t;
	}
	if (name && !film) film = fopen(name, "ab");
	if (film) { fwrite(host_px, 2, PX_W * PX_H, film); fflush(film); }
}
void input_open(void) { char *s = getenv("RETROPOD_SCRIPT"); script = s ? strdup(s) : 0; }
static void host_shot(const char *path)
{
	FILE *f = fopen(path, "wb");
	fprintf(f, "P6 %d %d 255\n", PX_W, PX_H);
	for (int i = 0; i < PX_W * PX_H; i++) {
		int p = host_px[i], r = p >> 11, g = p >> 5 & 63, b = p & 31;
		fputc(r << 3 | r >> 2, f); fputc(g << 2 | g >> 4, f); fputc(b << 3 | b >> 2, f);
	}
	fclose(f);
}
void input_poll(void)
{
	static const char *n[] = { "b", "y", "select", "start", "up", "down", "left", "right", "a", "x", "l", "r", "menu" };
	pressed = 0; 
	if (script_wait > 0) { script_wait--; return; }
	held = 0;
	if (!script || !*script) return;
	char *t = script, *sp = strchr(script, ' ');
	if (sp) { *sp = 0; script = sp + 1; } else script += strlen(script);
	if (!strncmp(t, "wait:", 5)) script_wait = atoi(t + 5);
	else if (!strncmp(t, "shot:", 5)) host_shot(t + 5);
	else if (!strncmp(t, "hold:", 5)) {	/* hold:BUTTON:FRAMES */
		char *c = strchr(t + 5, ':'); *c = 0; script_wait = atoi(c + 1);
		for (int i = 0; i < B_COUNT; i++) if (!strcmp(n[i], t + 5)) held = pressed = BTN(i);
	}
	else if (!strcmp(t, "quit")) {
		char b[2000]; snprintf(b, sizeof(b), "%s", ""); setenv("RETROPOD_SCRIPT", b, 1); exit(0); }
	else for (int i = 0; i < B_COUNT; i++) if (!strcmp(n[i], t)) held = pressed = BTN(i);
	setenv("RETROPOD_SCRIPT", script, 1);
}
int input_face(void) { input_poll(); for (int i = 0; i < 4; i++) if (pressed & BTN(face_buttons[i])) return face_codes[i]; return 0; }
void input_drain(void) {}
bool input_idle(int ms) { (void)ms; host_frames++; input_poll(); return !pressed; }
#else
#ifndef WITH_KMS
static int fb = -1, buffers, cur, fb_h;
static uint16_t *fb_mem;
static struct fb_var_screeninfo var;

bool display_open(void)
{
	struct fb_fix_screeninfo fix;
	int tty;

	fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &var) || ioctl(fb, FBIOGET_FSCREENINFO, &fix)) return false;
	if (var.bits_per_pixel != 16 || var.xres < PX_W || var.yres < PX_H) return false;
	fb_mem = mmap(0, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
	if (fb_mem == MAP_FAILED) return false;
	display_stride = fix.line_length / 2;
	fb_h = var.yres;
	buffers = var.yres_virtual / var.yres;
	if (buffers > 3) buffers = 3;
	cur = buffers > 1 ? (var.yoffset / fb_h + 1) % buffers : 0;
	tty = open("/dev/tty1", O_RDWR);
	if (tty >= 0) { ioctl(tty, KDSETMODE, KD_GRAPHICS); close(tty); }
	return true;
}

uint16_t *display_back(void) { return fb_mem + cur * fb_h * display_stride; }

void display_flip(bool wait)
{
	int arg = 0;

	if (buffers > 1) {
		var.yoffset = cur * fb_h;
		ioctl(fb, FBIOPAN_DISPLAY, &var);
		cur = (cur + 1) % buffers;
	}
	if (wait) ioctl(fb, FBIO_WAITFORVSYNC, &arg);
}
#endif

/* ---------------------------------------------------------------- buttons */
#ifdef WITH_KEYS
#define DEVICES 12	/* buttons, volume, power key and lid are devices of their own */
#else
#define DEVICES 4
#endif
static int kbd[DEVICES]; static bool buttons_there;
static double repeat_at;
static int repeats;
#define DIRECTIONS (BTN(B_UP) | BTN(B_DOWN) | BTN(B_LEFT) | BTN(B_RIGHT) | BTN(B_L) | BTN(B_R))
#define HAS(bits, k) ((bits)[(k) / 8] >> ((k) % 8) & 1)

/* The startup picture begins so early that the buttons may not be there yet: input_poll() tries again */
void input_open(void)
{
	char path[32]; unsigned char keys[KEY_MAX / 8 + 1];
	static bool begun;
	if (!begun) { memset(kbd, -1, sizeof(kbd)); begun = true; }
	for (int i = 0; i < DEVICES; i++) {
		if (kbd[i] >= 0) continue;
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		kbd[i] = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (kbd[i] < 0) continue;
		memset(keys, 0, sizeof(keys));
		ioctl(kbd[i], EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
		bool is = HAS(keys, KEY_SPACE) || HAS(keys, BTN_SOUTH);
		if (is) buttons_there = true;
#ifdef WITH_KEYS
		unsigned char ff[FF_MAX / 8 + 1] = { 0 };
		if (ioctl(kbd[i], EVIOCGBIT(EV_FF, sizeof(ff)), ff) >= 0 && HAS(ff, FF_RUMBLE)) power_motor(kbd[i]);
#else
		if (!is) { close(kbd[i]); kbd[i] = -1; }
#endif
	}
}

static int button(int code)
{
	static const struct { int code, btn; } map[] = {
#ifdef PRINTED_BUTTONS
		/* By what is printed on them. Where the letters are is a matter of the device. */
		{ BTN_EAST, B_A }, { BTN_SOUTH, B_B }, { BTN_NORTH, B_X }, { BTN_WEST, B_Y },
		{ BTN_DPAD_UP, B_UP }, { BTN_DPAD_DOWN, B_DOWN }, { BTN_DPAD_LEFT, B_LEFT }, { BTN_DPAD_RIGHT, B_RIGHT },
		{ BTN_TL, B_L }, { BTN_TL2, B_L }, { BTN_TR, B_R }, { BTN_TR2, B_R },
		{ BTN_SELECT, B_SELECT }, { BTN_START, B_START }, { BTN_MODE, B_MENU },
#endif
		{ KEY_TAB, B_L }, { KEY_BACKSPACE, B_R }, { KEY_RIGHTCTRL, B_SELECT }, { KEY_ENTER, B_START },
		{ KEY_ESC, B_MENU }, { KEY_UP, B_UP }, { KEY_DOWN, B_DOWN }, { KEY_LEFT, B_LEFT }, { KEY_RIGHT, B_RIGHT },
	};
	for (int i = 0; i < 4; i++) if (settings.face[i] == code) return face_buttons[i];
	for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (map[i].code == code) return map[i].btn;
	return -1;
}

static int face_down;
int input_face(void) { input_poll(); return face_down; }

void input_poll(void)
{
	struct input_event ev;
	static double tried;
	pressed = 0; face_down = 0;
	if ((!buttons_there || DEVICES > 4) && now() - tried > (buttons_there ? 5 : 0.2)) { tried = now(); input_open(); }
	for (int d = 0; d < DEVICES; d++) while (kbd[d] >= 0 && read(kbd[d], &ev, sizeof(ev)) == sizeof(ev)) {
#ifdef WITH_KEYS
		if (power_event(ev.type, ev.code, ev.value)) continue;
#endif
		int b = ev.type == EV_KEY && ev.value != 2 ? button(ev.code) : -1;
		if (b < 0) continue;
		for (int i = 0; ev.value && i < 4; i++) if (ev.code == face_codes[i]) face_down = ev.code;
		if (ev.value) { held |= BTN(b); pressed |= BTN(b); repeat_at = now() + 0.35; repeats = 0; }
		else held &= ~BTN(b);
	}
#ifdef WITH_KEYS
	if (power_check()) { held = pressed = 0; return; }	/* has slept */
#endif
	if (!pressed && (held & DIRECTIONS) && now() >= repeat_at) {
		pressed = held & DIRECTIONS;
		repeat_at = now() + (++repeats > 14 ? 0.05 : 0.09);	/* long lists: faster after a while */
	}
}

/* After sleeping: only the lid and the power key still count */
void input_drain(void)
{
	struct input_event ev;
	for (int d = 0; d < DEVICES; d++) while (kbd[d] >= 0 && read(kbd[d], &ev, sizeof(ev)) == sizeof(ev)) {
#ifdef WITH_KEYS
		power_event(ev.type, ev.code, ev.value);
#endif
	}
	held = pressed = 0;
}

bool input_idle(int ms)
{
	struct pollfd p[DEVICES];
	for (int i = 0; i < DEVICES; i++) { p[i].fd = kbd[i]; p[i].events = POLLIN; }	/* poll() leaves out those below 0 */
	if (held & DIRECTIONS && ms > 30) ms = 30;	/* keep repeating */
	poll(p, DEVICES, ms);
	input_poll();
	return !pressed;
}
#endif

/* ---------------------------------------------------------------- drawing */
static inline uint16_t mix(uint16_t a, uint16_t b, int t)	/* t 0..256 of b */
{
	uint32_t x = (a | (uint32_t)a << 16) & 0x07e0f81f, y = (b | (uint32_t)b << 16) & 0x07e0f81f;
	t >>= 3;
	x = ((x * (32 - t) + y * t) >> 5) & 0x07e0f81f;
	return x | x >> 16;
}

void shade_px(canvas_t *c, int x, int y, int w, int h, uint16_t color, int alpha)
{
	if (alpha < 8) return;
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > c->w) w = c->w - x;
	if (y + h > c->h) h = c->h - y;
	for (int j = 0; j < h; j++) {
		uint16_t *p = c->px + (y + j) * c->stride + x;
		if (alpha >= 256) for (int i = 0; i < w; i++) p[i] = color;
		else if (w > 0) gfx_span(p, w, color, alpha >> 3);
	}
}
void shade(canvas_t *c, int x, int y, int w, int h, uint16_t color, int alpha) { shade_px(c, x * U, y * U, w * U, h * U, color, alpha); }
void fill(canvas_t *c, int x, int y, int w, int h, uint16_t color) { shade(c, x, y, w, h, color, 256); }

extern const unsigned char font_text[], font_bold[], font_title[];
int text_alpha = 256;
typedef struct glyph { int key, w, h, ox, oy, adv; unsigned char *a; struct glyph *next; } glyph_t;
static glyph_t *glyphs[256];
static stbtt_fontinfo fonts[3];

static int utf8(const char **s)
{
	const unsigned char *p = (const unsigned char *)*s;
	int c = *p++, n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
	if (n) c &= 0x3f >> n;
	while (n-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
	*s = (const char *)p;
	return c;
}

static glyph_t *glyph(int font, int size, int cp)
{
	int key = cp | size << 16 | font << 24, h = (cp * 31 + size * 7 + font) & 255;
	glyph_t *g;
	for (g = glyphs[h]; g; g = g->next) if (g->key == key) return g;
	if (!fonts[0].data) {
		stbtt_InitFont(&fonts[0], font_text, 0);
		stbtt_InitFont(&fonts[1], font_bold, 0);
		stbtt_InitFont(&fonts[2], font_title, 0);
	}
	stbtt_fontinfo *f = &fonts[font];
	float sc = stbtt_ScaleForMappingEmToPixels(f, size * U);
	int adv, lsb, i = stbtt_FindGlyphIndex(f, cp);
	if (!i) i = stbtt_FindGlyphIndex(f, '?');
	g = calloc(1, sizeof(*g));
	g->key = key;
	stbtt_GetGlyphHMetrics(f, i, &adv, &lsb);
	g->adv = (int)(adv * sc * 16 + 0.5f);	/* 1/16 pixel */
	g->a = stbtt_GetGlyphBitmap(f, sc, sc, i, &g->w, &g->h, &g->ox, &g->oy);
	g->next = glyphs[h];
	glyphs[h] = g;
	return g;
}

/* Advances are 1/16 pixel; results are units, rounded up */
#define UNITS(x) (((x) + 16 * U - 1) / (16 * U))
static int width_n(int font, int size, const char *s, const char *end)
{
	int x = 0;
	while (*s && s < end) x += glyph(font, size, utf8(&s))->adv;
	return UNITS(x);
}
int text_width(int font, int size, const char *s) { return width_n(font, size, s, s + strlen(s)); }

static int text_n(canvas_t *c, int font, int size, int x, int y, uint16_t color, const char *s, const char *end)
{
	int fx = x * U * 16;
	y *= U;
	while (*s && s < end) {
		glyph_t *g = glyph(font, size, utf8(&s));
		int gx = ((fx + 8) >> 4) + g->ox, gy = y + g->oy;
		for (int j = 0; j < g->h; j++) {
			if (gy + j < 0 || gy + j >= c->h) continue;
			uint16_t *p = c->px + (gy + j) * c->stride;
			for (int i = 0; i < g->w; i++) {
				int a = g->a[j * g->w + i];
				if (!a || gx + i < 0 || gx + i >= c->w) continue;
				a += a >> 7;
				if (text_alpha < 256) a = a * text_alpha >> 8;
				p[gx + i] = a >= 252 ? color : mix(p[gx + i], color, a + 4);
			}
		}
		fx += g->adv;
	}
	return UNITS(fx);
}
int text(canvas_t *c, int font, int size, int x, int y, uint16_t color, const char *s)
{
	return text_n(c, font, size, x, y, color, s, s + strlen(s));
}

int text_wrap(canvas_t *c, int font, int size, int x, int y, int line_h, int max_w, int max_lines,
	      int skip, uint16_t color, const char *s)
{
	int line = 0;
	bool dots = max_lines > 0;
	if (!dots) max_lines = -max_lines;
	while (*s) {
		const char *end = s, *p = s, *next;
		while (*s == ' ') s++;
		end = p = s;
		for (;;) {	/* extend by whole words */
			const char *q = p;
			while (*q == ' ') q++;
			while (*q && *q != ' ' && *q != '\n') q++;
			if (q == p) break;
			if (width_n(font, size, s, q) > max_w) {
				if (end == s) {	/* one long word: break inside it */
					const char *r = s;
					while (*r) { const char *t = r; utf8(&t); if (width_n(font, size, s, t) > max_w) break; r = t; }
					end = r > s ? r : q;
				}
				break;
			}
			end = p = q;
			if (*p == '\n' || !*p) break;
		}
		next = end;
		while (*next == ' ') next++;
		if (*next == '\n') next++;
		if (c && line >= skip && line < skip + max_lines) {
			int ly = y + (line - skip) * line_h;
			if (line == skip + max_lines - 1 && *next && dots) {
				while (end > s && width_n(font, size, s, end) + text_width(font, size, "…") > max_w)
					do end--; while (end > s && (*end & 0xc0) == 0x80);
				while (end > s && (end[-1] == ' ' || end[-1] == ',' || end[-1] == '.')) end--;
				text(c, font, size, text_n(c, font, size, x, ly, color, s, end), ly, color, "…");
			} else text_n(c, font, size, x, ly, color, s, end);
		}
		line++;
		if (next == s) break;
		s = next;
	}
	return line;
}

/* ---------------------------------------------------------------- files and settings */
void *read_file(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
	char *d = n >= 0 ? malloc(n + 1) : 0;
	if (d && fread(d, 1, n, f) != (size_t)n) { free(d); d = 0; }
	fclose(f);
	if (d) { d[n] = 0; if (len) *len = n; }
	return d;
}

/* The power switch cuts the supply at any moment: write a new file, then swap it in */
bool write_file(const char *path, const void *data, size_t len)
{
	char tmp[600];
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) return false;
	const char *p = data; size_t left = len;
	while (left) { ssize_t n = write(fd, p, left); if (n <= 0) break; p += n; left -= n; }
	bool ok = !left && !fsync(fd) && !rename(tmp, path);
	/* On FAT the renamed entry starts out with size 0 until the file is synced again */
	if (ok) ok = !fsync(fd);
	close(fd);
	if (!ok) { unlink(tmp); return false; }
	char dir[600]; snprintf(dir, sizeof(dir), "%s", path);
	char *s = strrchr(dir, '/');
	if (s) { *s = 0; fd = open(dir, O_RDONLY | O_CLOEXEC); if (fd >= 0) { fsync(fd); close(fd); } }
	return true;
}

/* KEY_LEFTCTRL, KEY_LEFTALT, KEY_SPACE, KEY_LEFTSHIFT: only a first guess, see face_known */
settings_t settings = { SCALE_FIT, 1, 7, 6, 0, { 29, 56, 57, 42 }, false, SHOW_ALL };
static char settings_path[512];

/* What a game can have of its own */
static const struct { const char *name; int *value, lo, hi; } own[] = {
	{ "scaling", &settings.scaling, 0, SCALE_COUNT - 1 }, { "smooth", &settings.smooth, 0, 1 },
#ifndef WITH_KEYS	/* with keys for it, there is one volume for all: what was turned down stays down */
	{ "volume", &settings.volume, 0, 10 },
#endif
	{ "brightness", &settings.brightness, 1, 10 }, { "speed", &settings.speed, 0, 1 },
};
enum { OWN = sizeof(own) / sizeof(own[0]) };
static char game_path[600];	/* empty: the settings of the shelf */
static bool is_own[OWN]; static int seen[OWN];

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void settings_load(const char *games_dir)
{
	snprintf(settings_path, sizeof(settings_path), "%s/.retropod", games_dir);
	mkdir(settings_path, 0755);
	strcat(settings_path, "/settings.txt");
	char *d = read_file(settings_path, 0), *p;
	if (!d) return;
	if ((p = strstr(d, "scaling="))) settings.scaling = clamp(atoi(p + 8), 0, SCALE_COUNT - 1);
	if ((p = strstr(d, "smooth="))) settings.smooth = !!atoi(p + 7);
	if ((p = strstr(d, "volume="))) settings.volume = clamp(atoi(p + 7), 0, 10);
	if ((p = strstr(d, "brightness="))) settings.brightness = clamp(atoi(p + 11), 1, 10);
	if ((p = strstr(d, "filter="))) settings.filter = clamp(atoi(p + 7), 0, SHOW_COUNT - 1);
	int f[4], sum = 0;
	if ((p = strstr(d, "buttons=")) && sscanf(p + 8, "%d,%d,%d,%d", &f[0], &f[1], &f[2], &f[3]) == 4) {
		for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) if (f[i] == face_codes[k]) sum |= 1 << k;
		if (sum == 15) { memcpy(settings.face, f, sizeof(f)); settings.face_known = true; }
	}
	free(d);
}

/* "name=value" at the start of a line */
static bool setting(const char *text, const char *name, int *v)
{
	size_t n = strlen(name);
	for (const char *p = text; p; p = (p = strchr(p, '\n')) ? p + 1 : 0)
		if (!strncmp(p, name, n) && p[n] == '=') { *v = atoi(p + n + 1); return true; }
	return false;
}

void settings_for_game(const char *games_dir, const char *name)
{
	int v;
	snprintf(game_path, sizeof(game_path), "%s/.retropod/games", games_dir);
	mkdir(game_path, 0755);
	snprintf(game_path, sizeof(game_path), "%s/.retropod/games/%s.txt", games_dir, name);
	char *d = read_file(game_path, 0);
	for (int i = 0; i < OWN; i++) {
		is_own[i] = d && setting(d, own[i].name, &v);
		if (is_own[i]) *own[i].value = clamp(v, own[i].lo, own[i].hi);
		seen[i] = *own[i].value;
	}
	free(d);
}

static void game_settings_save(void)
{
	char b[200]; int n = 0; bool changed = false;
	for (int i = 0; i < OWN; i++) {
		if (*own[i].value != seen[i]) { is_own[i] = changed = true; seen[i] = *own[i].value; }
		if (is_own[i]) n += snprintf(b + n, sizeof(b) - n, "%s=%d\n", own[i].name, *own[i].value);
	}
	if (changed) write_file(game_path, b, n);
}

void settings_save(void)
{
	char b[200];
	settings_flush();
	if (*game_path) { game_settings_save(); return; }
	int n = snprintf(b, sizeof(b), "scaling=%d\nsmooth=%d\nvolume=%d\nbrightness=%d\nfilter=%d\n",
			 settings.scaling, settings.smooth, settings.volume, settings.brightness, settings.filter);
	if (settings.face_known) n += snprintf(b + n, sizeof(b) - n, "buttons=%d,%d,%d,%d\n", settings.face[0], settings.face[1], settings.face[2], settings.face[3]);
	write_file(settings_path, b, n);
}

/* ---- one value of the shelf's settings, while a game has its own in `settings` */
static volatile bool storing;
static char store_line[60]; static size_t store_name;
static void *store(void *arg)
{
	char b[400], *d = read_file(settings_path, 0);
	size_t n = 0;
	for (const char *p = d, *e; p && *p; p = e) {	/* all lines but the old one */
		e = strchr(p, '\n'); e = e ? e + 1 : p + strlen(p);
		if (strncmp(p, store_line, store_name) && n + (e - p) < sizeof(b) - sizeof(store_line)) { memcpy(b + n, p, e - p); n += e - p; }
	}
	n += snprintf(b + n, sizeof(b) - n, "%s", store_line);
	write_file(settings_path, b, n);
	free(d);
	storing = false;
	return arg;
}
void settings_store(const char *name, int value)
{
	settings_flush();
	store_name = strlen(name) + 1;
	snprintf(store_line, sizeof(store_line), "%s=%d\n", name, value);
	storing = true;
	if (!run_aside(store, 0)) store(0);
}
void settings_flush(void) { while (storing) usleep(5000); }

void settings_apply(void)
{
	display_brightness(settings.brightness);
	audio_volume(settings.volume);
	if (*game_path) cpu_fast(settings.speed);
}
#define CPUFREQ "/sys/devices/system/cpu/cpufreq/"
#ifdef BOARD_RG_SP
/* 1200 MHz are plenty and save the battery; fast is all that the chip can do, 1416 MHz or more */
void cpu_fast(bool on) { sys_write(CPUFREQ "policy0/scaling_max_freq", on ? 1512000 : 1200000); }
#else
/* 864 instead of 720 MHz. The kernel does not go there unless it is told that it may. */
void cpu_fast(bool on) { sys_write(CPUFREQ "boost", on); }
#endif
