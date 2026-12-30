/* RetroPod shared code. GPL-2.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ui.h"
#include "audio.h"
#ifndef HOST
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "stb_image.h"

double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

/* ---------------------------------------------------------------- display */
int display_stride;
unsigned held, pressed;

static const char *sys_backlight = "/sys/class/backlight/backlight/brightness";
static const char *sys_refresh = "/sys/module/trimuifb/parameters/refresh";

static void sys_write(const char *path, int v)
{
	FILE *f = fopen(path, "w");
	if (f) { fprintf(f, "%d", v); fclose(f); }
}
void display_refresh(int millihertz) { sys_write(sys_refresh, millihertz); }
void display_brightness(int level) { sys_write(sys_backlight, level); }

#ifdef HOST
/*
 * Development build: draws to memory. RETROPOD_SCRIPT holds actions, one per
 * frame: button names, "wait:N" frames, "shot:FILE.ppm", "quit".
 */
static uint16_t host_px[SCREEN_W * SCREEN_H];
static char *script; static int script_wait;
bool display_open(void) { display_stride = SCREEN_W; return true; }
uint16_t *display_back(void) { return host_px; }
void display_flip(bool wait) { (void)wait; }
void input_open(void) { char *s = getenv("RETROPOD_SCRIPT"); script = s ? strdup(s) : 0; }
static void host_shot(const char *path)
{
	FILE *f = fopen(path, "wb");
	fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
	for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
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
bool input_idle(int ms) { (void)ms; input_poll(); return !pressed; }
#else
static int fb = -1, buffers, cur, fb_h;
static uint16_t *fb_mem;
static struct fb_var_screeninfo var;

bool display_open(void)
{
	struct fb_fix_screeninfo fix;
	int tty;

	fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &var) || ioctl(fb, FBIOGET_FSCREENINFO, &fix)) return false;
	if (var.bits_per_pixel != 16 || var.xres < SCREEN_W || var.yres < SCREEN_H) return false;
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

/* ---------------------------------------------------------------- buttons */
static int kbd = -1;
static double repeat_at;
#define DIRECTIONS (BTN(B_UP) | BTN(B_DOWN) | BTN(B_LEFT) | BTN(B_RIGHT) | BTN(B_L) | BTN(B_R))

void input_open(void) { kbd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC); }

static int button(int code)
{
	static const struct { int code, btn; } map[] = {
		{ KEY_SPACE, B_A }, { KEY_LEFTCTRL, B_B }, { KEY_LEFTSHIFT, B_X }, { KEY_LEFTALT, B_Y },
		{ KEY_TAB, B_L }, { KEY_BACKSPACE, B_R }, { KEY_RIGHTCTRL, B_SELECT }, { KEY_ENTER, B_START },
		{ KEY_ESC, B_MENU }, { KEY_UP, B_UP }, { KEY_DOWN, B_DOWN }, { KEY_LEFT, B_LEFT }, { KEY_RIGHT, B_RIGHT },
	};
	for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (map[i].code == code) return map[i].btn;
	return -1;
}

void input_poll(void)
{
	struct input_event ev;
	pressed = 0;
	while (kbd >= 0 && read(kbd, &ev, sizeof(ev)) == sizeof(ev)) {
		int b = ev.type == EV_KEY && ev.value != 2 ? button(ev.code) : -1;
		if (b < 0) continue;
		if (ev.value) { held |= BTN(b); pressed |= BTN(b); repeat_at = now() + 0.35; }
		else held &= ~BTN(b);
	}
	if (!pressed && (held & DIRECTIONS) && now() >= repeat_at) {
		pressed = held & DIRECTIONS;
		repeat_at = now() + 0.09;
	}
}

bool input_idle(int ms)
{
	struct pollfd p = { .fd = kbd, .events = POLLIN };
	if (held & DIRECTIONS && ms > 30) ms = 30;	/* keep repeating */
	poll(&p, 1, ms);
	input_poll();
	return !pressed;
}
#endif

/* ---------------------------------------------------------------- drawing */
static inline uint16_t mix(uint16_t a, uint16_t b, int t)	/* t 0..256 of b */
{
	uint32_t x = (a | (uint32_t)a << 16) & 0x07e0f81f, y = (b | (uint32_t)b << 16) & 0x07e0f81f;
	x = (x + (((y - x) * (t >> 3)) >> 5)) & 0x07e0f81f;
	return x | x >> 16;
}

void shade(canvas_t *c, int x, int y, int w, int h, uint16_t color, int alpha)
{
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > c->w) w = c->w - x;
	if (y + h > c->h) h = c->h - y;
	for (int j = 0; j < h; j++) {
		uint16_t *p = c->px + (y + j) * c->stride + x;
		if (alpha >= 256) for (int i = 0; i < w; i++) p[i] = color;
		else for (int i = 0; i < w; i++) p[i] = mix(p[i], color, alpha);
	}
}
void fill(canvas_t *c, int x, int y, int w, int h, uint16_t color) { shade(c, x, y, w, h, color, 256); }

extern const unsigned char font_text[], font_bold[];
typedef struct glyph { int key, w, h, ox, oy, adv; unsigned char *a; struct glyph *next; } glyph_t;
static glyph_t *glyphs[256];
static stbtt_fontinfo fonts[2];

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
	}
	stbtt_fontinfo *f = &fonts[font];
	float sc = stbtt_ScaleForMappingEmToPixels(f, size);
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

static int width_n(int font, int size, const char *s, const char *end)
{
	int x = 0;
	while (*s && s < end) x += glyph(font, size, utf8(&s))->adv;
	return (x + 15) >> 4;
}
int text_width(int font, int size, const char *s) { return width_n(font, size, s, s + strlen(s)); }

static int text_n(canvas_t *c, int font, int size, int x, int y, uint16_t color, const char *s, const char *end)
{
	int fx = x << 4;
	while (*s && s < end) {
		glyph_t *g = glyph(font, size, utf8(&s));
		int gx = ((fx + 8) >> 4) + g->ox, gy = y + g->oy;
		for (int j = 0; j < g->h; j++) {
			if (gy + j < 0 || gy + j >= c->h) continue;
			uint16_t *p = c->px + (gy + j) * c->stride;
			for (int i = 0; i < g->w; i++) {
				int a = g->a[j * g->w + i];
				if (a && gx + i >= 0 && gx + i < c->w) p[gx + i] = mix(p[gx + i], color, a + (a >> 7));
			}
		}
		fx += g->adv;
	}
	return (fx + 15) >> 4;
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

/* ---------------------------------------------------------------- pictures */
void image_free(image_t *im) { if (im) { free(im->rgba); free(im); } }

void draw_image(canvas_t *c, const image_t *im, int x, int y, int alpha)
{
	for (int j = 0; j < im->h; j++) {
		if (y + j < 0 || y + j >= c->h) continue;
		uint16_t *p = c->px + (y + j) * c->stride + x;
		const uint8_t *s = im->rgba + j * im->w * 4;
		for (int i = 0; i < im->w; i++, s += 4) {
			int a = (s[3] + (s[3] >> 7)) * alpha >> 8;
			if (a && x + i >= 0 && x + i < c->w) p[i] = a >= 256 ? RGB(s[0], s[1], s[2]) : mix(p[i], RGB(s[0], s[1], s[2]), a);
		}
	}
}

/* Area average with premultiplied alpha */
static image_t *resample(const uint8_t *src, int sw, int sh, int cx, int cy, int cw, int ch, int w, int h)
{
	image_t *im = malloc(sizeof(*im));
	im->w = w; im->h = h; im->rgba = malloc(w * h * 4);
	for (int y = 0; y < h; y++) {
		int y0 = cy + (long)y * ch / h, y1 = cy + (long)(y + 1) * ch / h;
		if (y1 <= y0) y1 = y0 + 1;
		if (y1 > sh) y1 = sh;
		for (int x = 0; x < w; x++) {
			int x0 = cx + (long)x * cw / w, x1 = cx + (long)(x + 1) * cw / w;
			unsigned r = 0, g = 0, b = 0, a = 0, n = 0;
			if (x1 <= x0) x1 = x0 + 1;
			if (x1 > sw) x1 = sw;
			for (int j = y0; j < y1; j++)
				for (int i = x0; i < x1; i++, n++) {
					const uint8_t *s = src + (j * sw + i) * 4;
					r += s[0] * s[3]; g += s[1] * s[3]; b += s[2] * s[3]; a += s[3];
				}
			uint8_t *d = im->rgba + (y * w + x) * 4;
			d[0] = a ? r / a : 0; d[1] = a ? g / a : 0; d[2] = a ? b / a : 0;
			d[3] = n ? a / n : 0;
		}
	}
	return im;
}

image_t *image_load(const char *path, int w, int h, bool cover, const char *cache_dir)
{
	struct stat st;
	char cache[512] = "";
	image_t *im;
	int sw, sh, n;

	if (!path || !*path || stat(path, &st)) return 0;
	if (cache_dir) {
		uint32_t hash = 2166136261u;
		char key[640];
		snprintf(key, sizeof(key), "%s|%ld|%ld|%d|%d|%d", path, (long)st.st_size, (long)st.st_mtime, w, h, cover);
		for (char *p = key; *p; p++) hash = (hash ^ (uint8_t)*p) * 16777619u;
		snprintf(cache, sizeof(cache), "%s/%08x.img", cache_dir, hash);
		size_t len; int32_t *d = read_file(cache, &len);
		if (d && len >= 8 && d[0] > 0 && d[1] > 0 && d[0] <= w && d[1] <= h && len == 8 + (size_t)d[0] * d[1] * 4) {
			im = malloc(sizeof(*im));
			im->w = d[0]; im->h = d[1]; im->rgba = malloc(len - 8);
			memcpy(im->rgba, d + 2, len - 8);
			free(d);
			return im;
		}
		free(d);
	}
	/* 64 MB of RAM: refuse pictures that would not fit */
	if (!stbi_info(path, &sw, &sh, &n) || (long)sw * sh > 4000000) { fprintf(stderr, "picture not usable: %s\n", path); return 0; }
	uint8_t *src = stbi_load(path, &sw, &sh, &n, 4);
	if (!src) { fprintf(stderr, "%s: %s\n", path, stbi_failure_reason()); return 0; }
	if (cover) {
		int cw = sw, ch = (long)sw * h / w;
		if (ch > sh) { ch = sh; cw = (long)sh * w / h; }
		im = resample(src, sw, sh, (sw - cw) / 2, (sh - ch) / 2, cw, ch, w, h);
	} else {
		int dw = w, dh = (long)sh * w / sw;
		if (dh > h) { dh = h; dw = (long)sw * h / sh; }
		im = resample(src, sw, sh, 0, 0, sw, sh, dw ? dw : 1, dh ? dh : 1);
	}
	stbi_image_free(src);
	if (cache_dir) {
		size_t len = 8 + im->w * im->h * 4;
		int32_t *d = malloc(len);
		d[0] = im->w; d[1] = im->h; memcpy(d + 2, im->rgba, len - 8);
		FILE *f = fopen(cache, "wb");
		if (f) { fwrite(d, 1, len, f); fclose(f); }
		free(d);
	}
	return im;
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

settings_t settings = { SCALE_FIT, 1, 7, 6 };
static char settings_path[512];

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
	free(d);
}
void settings_save(void)
{
	char b[128];
	int n = snprintf(b, sizeof(b), "scaling=%d\nsmooth=%d\nvolume=%d\nbrightness=%d\n",
			 settings.scaling, settings.smooth, settings.volume, settings.brightness);
	write_file(settings_path, b, n);
}
void settings_apply(void) { display_brightness(settings.brightness); audio_volume(settings.volume); }
