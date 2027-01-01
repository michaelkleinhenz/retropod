/* The pictures of the games. GPL-2.0-or-later */
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include "art.h"
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "stb_image.h"

enum { BOX, LOGO, BG, KINDS };
#define FORMAT 4	/* of the cache files; raise when their content changes */
static const int near[KINDS] = { 8, 2, 1 }, far[KINDS] = { 12, 3, 2 };	/* load within near, unload beyond far */

static const game_t *games;
static int count, focus = -1, kept = -1, warm;
static bool ring;
static const int *order; static int shelf;	/* games by place, number of places */
static art_t *art;
static char cache[512];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;

void art_lock(void) { pthread_mutex_lock(&lock); }
void art_unlock(void) { pthread_mutex_unlock(&lock); }
const art_t *art_of(int i) { return &art[i]; }

typedef struct { int w, h; uint8_t *rgba; } image_t;
static void image_free(image_t *im) { if (im) { free(im->rgba); free(im); } }
static image_t *image_new(int w, int h)
{
	image_t *im = malloc(sizeof(*im));
	if (!im) return 0;
	im->w = w; im->h = h; im->rgba = calloc(w * h, 4);
	if (!im->rgba) { free(im); return 0; }
	return im;
}

static image_t *image_open(const char *path)
{
	image_t *im;
	int w, h, n;
	if (!path || !*path) return 0;
	/* Refuse pictures that would not fit into the memory */
	if (!stbi_info(path, &w, &h, &n) || (long)w * h > MAX_PICTURE) { fprintf(stderr, "picture not usable: %s\n", path); return 0; }
	uint8_t *d = stbi_load(path, &w, &h, &n, 4);
	if (!d) { fprintf(stderr, "%s: %s\n", path, stbi_failure_reason()); return 0; }
	im = malloc(sizeof(*im));
	if (!im) { free(d); return 0; }
	im->w = w; im->h = h; im->rgba = d;
	return im;
}

/* Part (cx, cy, cw, ch) scaled to w x h: averages when it shrinks, interpolates when it grows */
static image_t *image_scale(const image_t *s, int cx, int cy, int cw, int ch, int w, int h)
{
	image_t *im = image_new(w, h);
	if (!im) return 0;
	int kx = (int)(((int64_t)cw << 12) / w), ky = (int)(((int64_t)ch << 12) / h);
	int rx = kx > 4096 ? kx : 4096, ry = ky > 4096 ? ky : 4096;	/* size of the averaged area */
	for (int y = 0; y < h; y++) {
		int my = (cy << 12) + y * ky + ky / 2, y0 = my - ry / 2, y1 = y0 + ry;
		for (int x = 0; x < w; x++) {
			int mx = (cx << 12) + x * kx + kx / 2, x0 = mx - rx / 2, x1 = x0 + rx;
			uint32_t sum = 0; uint64_t r = 0, g = 0, b = 0, a = 0;
			for (int j = y0 >> 12; j << 12 < y1; j++) {
				int top = j << 12 > y0 ? j << 12 : y0, end = (j + 1) << 12 < y1 ? (j + 1) << 12 : y1;
				int jj = j < 0 ? 0 : j >= s->h ? s->h - 1 : j;
				for (int i = x0 >> 12; i << 12 < x1; i++) {
					int l = i << 12 > x0 ? i << 12 : x0, e = (i + 1) << 12 < x1 ? (i + 1) << 12 : x1;
					int ii = i < 0 ? 0 : i >= s->w ? s->w - 1 : i;
					uint32_t k = ((end - top) >> 4) * ((e - l) >> 4), ka;
					const uint8_t *p = s->rgba + (jj * s->w + ii) * 4;
					sum += k; ka = k * p[3]; a += ka;
					r += (uint64_t)ka * p[0]; g += (uint64_t)ka * p[1]; b += (uint64_t)ka * p[2];
				}
			}
			uint8_t *d = im->rgba + (y * w + x) * 4;
			if (a) { d[0] = r / a; d[1] = g / a; d[2] = b / a; }
			d[3] = sum ? a / sum : 0;
		}
	}
	return im;
}
static image_t *image_cover(const image_t *s, int w, int h)
{
	int cw = s->w, ch = (long)s->w * h / w;
	if (ch > s->h) { ch = s->h; cw = (long)s->h * w / h; }
	return image_scale(s, (s->w - cw) / 2, (s->h - ch) / 2, cw ? cw : 1, ch ? ch : 1, w, h);
}
static image_t *image_fit(const image_t *s, int w, int h)
{
	int dw = w, dh = (long)s->h * w / s->w;
	if (dh > h) { dh = h; dw = (long)s->w * h / s->h; }
	return image_scale(s, 0, 0, s->w, s->h, dw ? dw : 1, dh ? dh : 1);
}

/* RGB565 with the rounding spread over neighbouring pixels */
static uint16_t dither(const uint8_t *p, int x, int y)
{
	static const uint8_t m[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
	int k = m[y & 3][x & 3], r = p[0] + (k >> 1), g = p[1] + (k >> 2), b = p[2] + (k >> 1);
	return RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
}
static tex_t *to_tex(const image_t *im, bool columns, bool alpha)
{
	tex_t *t = im ? tex_new(im->w, im->h, alpha) : 0;
	for (int y = 0; t && y < im->h; y++) for (int x = 0; x < im->w; x++) {
		const uint8_t *p = im->rgba + (y * im->w + x) * 4;
		int i = columns ? x * im->h + y : y * im->w + x;
		uint8_t q[3] = { p[0], p[1], p[2] };
		if (!alpha && p[3] < 255) for (int k = 0; k < 3; k++) q[k] = p[k] * p[3] / 255;
		t->px[i] = dither(q, x, y);
		if (alpha) t->a[i] = p[3];
	}
	return t;
}

/* The strongest hue of a picture, bright and clear: it has to work on dark ground */
static uint16_t accent_of(const image_t *im)
{
	enum { BINS = 18 };
	float sum[BINS][3] = { { 0 } }, weight[BINS] = { 0 }, all = 0;
	int step = im->w * im->h / 3000 + 1, best = 0;
	for (int i = 0; i < im->w * im->h; i += step) {
		const uint8_t *p = im->rgba + i * 4;
		int hi = p[0] > p[1] ? p[0] : p[1], lo = p[0] < p[1] ? p[0] : p[1];
		if (p[2] > hi) hi = p[2];
		if (p[2] < lo) lo = p[2];
		int d = hi - lo;
		if (p[3] < 128 || d < 24) continue;
		float h = hi == p[0] ? (float)(p[1] - p[2]) / d : hi == p[1] ? 2 + (float)(p[2] - p[0]) / d : 4 + (float)(p[0] - p[1]) / d;
		if (h < 0) h += 6;
		int bin = (int)(h * BINS / 6) % BINS;
		float w = (float)d * d * hi / 1e6f;	/* loud colours count, large dark areas do not */
		weight[bin] += w; all += w;
		for (int k = 0; k < 3; k++) sum[bin][k] += p[k] * w;
	}
	for (int i = 1; i < BINS; i++) if (weight[i] > weight[best]) best = i;
	if (all < 40) return RGB(150, 170, 200);
	int c[3], hi = 1, lo = 255;
	for (int k = 0; k < 3; k++) { c[k] = (int)(sum[best][k] / weight[best]); if (c[k] > hi) hi = c[k]; if (c[k] < lo) lo = c[k]; }
	for (int k = 0; k < 3; k++) { c[k] = hi - (hi - c[k]) * 6 / 5; if (c[k] < 0) c[k] = 0; c[k] = c[k] * 250 / hi; }
	while (c[0] * 3 + c[1] * 6 + c[2] < 1250) for (int k = 0; k < 3; k++) c[k] += (255 - c[k]) / 8 + 1;
	return RGB(c[0] > 255 ? 255 : c[0], c[1] > 255 ? 255 : c[1], c[2] > 255 ? 255 : c[2]);
}

/* ---------------------------------------------------------------- made-up pictures */
static uint32_t hash_of(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }

static void hue(int h, float light, uint8_t *c)
{
	for (int k = 0; k < 3; k++) {
		float v = fabsf(fmodf(h / 60.0f + (k == 0 ? 0 : k == 1 ? 4 : 2), 6) - 3) - 1;
		c[k] = (uint8_t)(255 * light * (0.18f + 0.82f * clampf(v, 0, 1)));
	}
}

/* Slanted colour stripes, always the same ones for the same title */
static image_t *invent(const char *title, int w, int h)
{
	image_t *im = image_new(w, h);
	uint32_t n = hash_of(title);
	int base = n % 360, turn = 25 + n / 360 % 50;
	if (!im) return 0;
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		uint8_t *p = im->rgba + (y * w + x) * 4;
		int at = (x * 2 + y) * 100 / (w * 2 + h), stripe = at / 14;
		hue((base + stripe * turn / 3) % 360, 0.30f + 0.45f * at / 100 + (at % 14 < 1 ? 0.12f : 0), p);
		p[3] = 255;
	}
	return im;
}

/* The title in white, drawn onto a picture. Text drawing is shared with the other thread: lock. */
static void write_title(image_t *im, const char *title)
{
	canvas_t c = { calloc(im->w * im->h, 2), im->w, im->w, im->h };
	int size = im->h > 200 * U ? 34 : 19, line = size, lines, w = im->w / U, h = im->h / U;	/* units */
	if (!c.px) return;
	art_lock();
	lines = text_wrap(0, FONT_TITLE, size, 0, 0, line, w - 16, 4, 0, 0, title);
	if (lines > 4) lines = 4;
	text_wrap(&c, FONT_TITLE, size, 8, h - 10 - (lines - 1) * line, line, w - 16, 4, 0, 0xffff, title);
	art_unlock();
	for (int i = 0; i < im->w * im->h; i++) {
		int a = c.px[i] >> 5 & 63, y = i / im->w; uint8_t *p = im->rgba + i * 4;
		int shade = y > im->h / 3 ? 256 - 150 * (y - im->h / 3) / (im->h * 2 / 3) : 256;
		for (int k = 0; k < 3; k++) p[k] = ((p[k] * shade >> 8) * (63 - a) + 255 * a) / 63;
	}
	free(c.px);
}

/* A logo made of the title: slanted letters, white running into the colour of the game */
static image_t *title_logo(const char *title, uint16_t accent)
{
	enum { W = ART_LOGO_W / U, H = ART_LOGO_H / U };
	int size = 40, line, lines, w = 0;
	art_lock();
	for (;; size -= 2) {
		line = size * 9 / 10;
		int max = size > 30 ? 1 : 2;
		lines = text_wrap(0, FONT_TITLE, size, 0, 0, line, W - 8, max, 0, 0, title);
		if (lines <= max || size <= 20) break;
	}
	if (lines > 2) lines = 2;
	canvas_t c = { calloc(ART_LOGO_W * ART_LOGO_H, 2), ART_LOGO_W, ART_LOGO_W, ART_LOGO_H };
	int top = (H - lines * line) / 2;
	if (c.px) text_wrap(&c, FONT_TITLE, size, 4, top + size * 8 / 10, line, W - 8, 2, 0, 0xffff, title);
	art_unlock();
	if (!c.px) return 0;
	for (int i = 0; i < ART_LOGO_W * ART_LOGO_H; i++) if (c.px[i] && i % ART_LOGO_W + 2 * U > w) w = i % ART_LOGO_W + 2 * U;
	if (w < 8 * U) w = 8 * U;
	line *= U; top *= U;
	if (w > ART_LOGO_W) w = ART_LOGO_W;
	image_t *im = image_new(w, ART_LOGO_H);
	int r = accent >> 11 << 3, g = (accent >> 5 & 63) << 2, b = (accent & 31) << 3;
	for (int y = 0; im && y < ART_LOGO_H; y++) for (int x = 0; x < w; x++) {
		uint8_t *p = im->rgba + (y * w + x) * 4;
		int k = (y - top + line) % line * 256 / line; k = k < 90 ? 0 : (k - 90) * 256 / 166;
		p[0] = 255 - (255 - r) * k / 256; p[1] = 255 - (255 - g) * k / 256; p[2] = 255 - (255 - b) * k / 256;
		p[3] = (c.px[y * ART_LOGO_W + x] >> 5 & 63) * 255 / 63;
	}
	free(c.px);
	return im;
}

/* A soft shadow lifts the logo off any picture; dark logos get a light one */
static image_t *with_shadow(const image_t *s)
{
	enum { PAD = 8 * U, R = 3 * U, N = 2 * R + 1 };
	int w = s->w + 2 * PAD, h = s->h + 2 * PAD;
	image_t *im = image_new(w, h);
	uint8_t *a = calloc(w * h, 2), *t = a ? a + w * h : 0;
	uint64_t lum = 0, sum = 1;
	if (!im || !a) { image_free(im); free(a); return 0; }
	for (int y = 0; y < s->h; y++) for (int x = 0; x < s->w; x++) {
		const uint8_t *p = s->rgba + (y * s->w + x) * 4;
		a[(y + PAD + U) * w + x + PAD] = p[3];
		lum += (p[0] * 3 + p[1] * 6 + p[2]) / 10 * p[3]; sum += p[3];
	}
	int tone = lum / sum < 56 ? 255 : 0;
	for (int pass = 0; pass < 2; pass++) {	/* blur across, then down */
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int n = 0; for (int k = -R; k <= R; k++) if (x + k >= 0 && x + k < w) n += a[y * w + x + k]; t[y * w + x] = n / N; }
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int n = 0; for (int k = -R; k <= R; k++) if (y + k >= 0 && y + k < h) n += t[(y + k) * w + x]; a[y * w + x] = n / N; }
	}
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		uint8_t *d = im->rgba + (y * w + x) * 4;
		int sx = x - PAD, sy = y - PAD, k = a[y * w + x] * 5 / 4;
		const uint8_t *p = sx >= 0 && sy >= 0 && sx < s->w && sy < s->h ? s->rgba + (sy * s->w + sx) * 4 : 0;
		int pa = p ? p[3] : 0;
		k = (k > 190 ? 190 : k) * (255 - pa) / 255;
		d[3] = pa + k;
		for (int c = 0; c < 3; c++) d[c] = pa + k ? ((p ? p[c] : 0) * pa + tone * k) / (pa + k) : tone;
	}
	free(a);
	return im;
}

/* ---------------------------------------------------------------- loading */
typedef struct { char magic[4]; int16_t w, h; uint16_t accent, alpha; } head_t;

static void cache_name(char *s, size_t n, const game_t *g, int kind)
{
	/* What the picture is made of: any change gives a new name */
	const char *from[] = { g->box, g->logo, g->screenshot };
	char key[1600]; int len = U == 1 ? snprintf(key, sizeof(key), "%d|%d|%s", FORMAT, kind, g->title) : snprintf(key, sizeof(key), "%d|%d|%d|%s", FORMAT, kind, PX_H, g->title);
	for (int i = 0; i < 3 && len < (int)sizeof(key); i++) {
		struct stat st;
		if (from[i] && *from[i] && !stat(from[i], &st)) len += snprintf(key + len, sizeof(key) - len, "|%s|%ld|%ld", from[i], (long)st.st_size, (long)st.st_mtime);
	}
	snprintf(s, n, "%s/%08x.tex", cache, hash_of(key));
}

static tex_t *cache_read(const char *path, uint16_t *accent)
{
	head_t h; tex_t *t = 0;
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	if (fread(&h, sizeof(h), 1, f) == 1 && !memcmp(h.magic, "RPT", 3) && h.magic[3] == FORMAT && h.w > 0 && h.h > 0 && h.w <= BG_W && h.h <= BG_H && (t = tex_new(h.w, h.h, h.alpha))) {
		size_t n = h.w * h.h;
		if (fread(t->px, 2, n, f) != n || (h.alpha && fread(t->a, 1, n, f) != n)) { tex_free(t); t = 0; }
		*accent = h.accent;
	}
	fclose(f);
	return t;
}

static void cache_write(const char *path, const tex_t *t, uint16_t accent)
{
	head_t h = { { 'R', 'P', 'T', FORMAT }, t->w, t->h, accent, t->a != 0 };
	size_t n = t->w * t->h;
	FILE *f = fopen(path, "wb");
	if (!f) return;
	bool ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(t->px, 2, n, f) == n && (!t->a || fwrite(t->a, 1, n, f) == n);
	if (fclose(f) || !ok) unlink(path);
}

/* The accent belongs to the box; the made-up logo needs it, too */
static tex_t *make(const game_t *g, int kind, uint16_t *accent)
{
	image_t *src = 0, *im = 0;
	tex_t *t;
	if (kind == BOX) {
		src = image_open(g->box);
		if (src) im = image_fit(src, ART_BOX, ART_BOX);
		else {
			if ((src = image_open(g->screenshot))) im = image_cover(src, 92 * U, ART_BOX);
			else im = invent(g->title, 92 * U, ART_BOX);
			if (im) write_title(im, g->title);
		}
		if (im) *accent = accent_of(im);
		t = to_tex(im, true, false);
	} else if (kind == LOGO) {
		if ((src = image_open(g->logo))) im = image_fit(src, ART_LOGO_W, ART_LOGO_H);
		else im = title_logo(g->title, *accent);
		image_free(src);
		src = im; im = src ? with_shadow(src) : 0;
		t = to_tex(im, false, true);
	} else {
		if ((src = image_open(g->screenshot))) im = image_cover(src, BG_W, BG_H);
		else {	/* the box, far out of focus */
			image_t *box = image_open(g->box), *tiny;
			if (!box) box = invent(g->title, 160, 120);
			tiny = box ? image_cover(box, 11, 8) : 0;
			image_free(box);
			im = tiny ? image_scale(tiny, 0, 0, tiny->w, tiny->h, BG_W, BG_H) : 0;
			image_free(tiny);
		}
		t = to_tex(im, false, false);
	}
	image_free(src); image_free(im);
	return t;
}

/* Large pictures take as long to read as to make where the processor is fast */
#define CACHED(kind) (U == 1 || (kind) != BG)

static tex_t *load(int i, int kind, uint16_t *accent)
{
	if (!CACHED(kind)) return make(&games[i], kind, accent);
	char path[600];
	cache_name(path, sizeof(path), &games[i], kind);
	tex_t *t = cache_read(path, accent);
	if (!t && (t = make(&games[i], kind, accent))) cache_write(path, t, *accent);
	return t;
}

static tex_t **slot(int i, int kind) { return kind == BOX ? &art[i].box : kind == LOGO ? &art[i].logo : &art[i].bg; }
static int at(int d)	/* the game d places from the middle */
{
	int i = focus + d;
	if (ring) i = ((i % shelf) + shelf) % shelf;
	return i < 0 || i >= shelf ? -1 : order[i];
}
static bool within(int game, int reach) { for (int d = -reach; d <= reach; d++) if (at(d) == game) return true; return false; }

/* With the lock held: unloads what is far away and picks what to load next */
static bool next_job(int *game, int *kind)
{
	static const struct { uint8_t kind, from, to; } order[] = { { BOX, 0, 0 }, { LOGO, 0, 0 }, { BG, 0, 0 }, { BOX, 1, 4 }, { LOGO, 1, 1 }, { BG, 1, 1 }, { BOX, 5, 8 }, { LOGO, 2, 2 } };
	if (focus < 0 || !shelf) return false;
	for (int i = 0; i < count; i++) for (int k = 0; k < KINDS; k++)
		if (*slot(i, k) && !(k == BG && i == kept) && !within(i, far[k])) { tex_free(*slot(i, k)); *slot(i, k) = 0; }
	for (unsigned o = 0; o < sizeof(order) / sizeof(order[0]); o++)
		for (int d = order[o].from; d <= order[o].to && d <= near[order[o].kind]; d++)
			for (int sign = 1; sign >= -1; sign -= 2) {
				int i = at(d * sign);
				if (i >= 0 && !*slot(i, order[o].kind)) { *game = i; *kind = order[o].kind; return true; }
			}
	return false;
}

/* Does one piece of work; false if there was none */
static bool work(void)
{
	int i, kind;
	art_lock();
	if (next_job(&i, &kind)) {
		uint16_t accent = art[i].accent;
		art_unlock();
		tex_t *t = load(i, kind, &accent);
		if (!t) { usleep(50000); t = tex_new(8, 8, kind == LOGO); }	/* short of memory */
		if (t && kind == BG && (t->w != BG_W || t->h != BG_H)) { tex_free(t); t = tex_new(BG_W, BG_H, false); }
		art_lock();
		*slot(i, kind) = t;
		if (kind == BOX) { art[i].accent = accent; art[i].since_box = now(); }
		else if (kind == LOGO) art[i].since_logo = now();
		else art[i].since_bg = now();
		art_unlock();
		return true;
	}
	art_unlock();
	/* Nothing urgent: prepare the pictures of all other games once, so that they appear at once later */
	if (warm < count * KINDS) {
		char path[600]; uint16_t accent = RGB(150, 170, 200);
		i = warm / KINDS; kind = warm % KINDS; warm++;
		cache_name(path, sizeof(path), &games[i], kind);
		if (CACHED(kind) && access(path, F_OK)) {
			if (kind == LOGO) { char box[600]; cache_name(box, sizeof(box), &games[i], BOX); tex_free(cache_read(box, &accent)); }
			tex_free(load(i, kind, &accent));
		}
		return true;
	}
	return false;
}

/* Earlier versions kept their cache in *.img files */
static void sweep(void)
{
	DIR *d = opendir(cache);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		size_t n = strlen(e->d_name); char path[800];
		if (n == 12 && !strcmp(e->d_name + 8, ".img")) { snprintf(path, sizeof(path), "%s/%s", cache, e->d_name); unlink(path); }
	}
	if (d) closedir(d);
}

#ifndef HOST
static void *loader(void *arg)
{
	(void)arg;
	setpriority(PRIO_PROCESS, 0, 12);	/* on Linux this thread only: the picture moves on */
	sweep();
	for (;;) if (!work()) { art_lock(); pthread_cond_wait(&wake, &lock); art_unlock(); }
	return 0;
}
#endif

void art_open(const game_t *g, int n, const char *cache_dir)
{
	games = g; count = n;
	art = calloc(n, sizeof(*art));
	for (int i = 0; i < n; i++) art[i].accent = RGB(150, 170, 200);
	snprintf(cache, sizeof(cache), "%s", cache_dir);
#ifdef HOST
	sweep();
#else
	run_aside(loader, 0);
#endif
}

void art_shelf(const int *o, int n, bool r)
{
	art_lock();
	order = o; shelf = n; ring = r; focus = -1;
	art_unlock();
}

void art_focus(int sel, int keep)
{
	art_lock();
	bool changed = sel != focus || keep != kept;
	focus = sel; kept = keep;
	if (changed) pthread_cond_signal(&wake);
	art_unlock();
#ifdef HOST
	(void)work();	/* one picture per frame, the same in every run */
#endif
}
