/* Pictures in motion. GPL-2.0-or-later */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"

static uint16_t pixels[PX_W * PX_H] __attribute__((aligned(32)));
canvas_t screen = { pixels, PX_W, PX_W, PX_H };

void screen_show(void)
{
	uint16_t *d = display_back();
	if (display_stride == PX_W) memcpy(d, pixels, sizeof(pixels));
	else for (int y = 0; y < PX_H; y++) memcpy(d + y * display_stride, pixels + y * PX_W, PX_W * 2);
	display_flip(true);
}

tex_t *tex_new(int w, int h, bool alpha)
{
	tex_t *t = calloc(1, sizeof(*t));
	if (!t) return 0;
	t->w = w; t->h = h;
	t->px = calloc(w * h, 2);
	if (alpha) t->a = calloc(w * h, 1);
	if (!t->px || (alpha && !t->a)) { tex_free(t); return 0; }
	return t;
}
void tex_free(tex_t *t) { if (t) { free(t->px); free(t->a); free(t); } }

float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float ease_out(float t) { t = 1 - clampf(t, 0, 1); return 1 - t * t * t; }
float ease_in(float t) { t = clampf(t, 0, 1); return t * t * t; }
float ease_both(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }
float ease_back(float t) { t = clampf(t, 0, 1) - 1; return 1 + 2.4f * t * t * t + 1.4f * t * t; }
float approach(float v, float goal, float step) { return v < goal ? (v + step > goal ? goal : v + step) : (v - step < goal ? goal : v - step); }

/* All three channels of a pixel in one word, with room to multiply by up to 32 */
#define MASK 0x07e0f81fu
#define SPREAD(p) (((p) | (uint32_t)(p) << 16) & MASK)
#define JOIN(x) ((uint16_t)((x) | (x) >> 16))
#define MIX(a, b, t) (((a) * (32 - (t)) + (b) * (t)) >> 5 & MASK)	/* spread values, t 0..32 */

/* The same for two pixels in one word: M1 holds red and blue of the first and green of the second,
 * M2 the rest, moved down by 5 so that a product stays inside the word */
#define M1 0x07e0f81fu
#define M2 0x07c0f83fu
#define PART1(w) ((w) & M1)
#define PART2(w) ((w) >> 5 & M2)
#define PAIR(a, b) (((a) >> 5 & M1) | ((b) & ~M1))	/* of two sums of products */
typedef uint32_t __attribute__((may_alias)) pair_t;

/* n pixels towards one colour, t 0..32 */
void gfx_span(uint16_t *d, int n, uint16_t color, uint32_t t)
{
	uint32_t c = color | (uint32_t)color << 16, k = 32 - t, c1 = PART1(c) * t, c2 = PART2(c) * t;
	if (n > 0 && (uintptr_t)d & 2) { uint32_t m = MIX(SPREAD(*d), SPREAD(color), t); *d++ = JOIN(m); n--; }
	pair_t *w = (pair_t *)d;
	for (int i = n >> 1; i > 0; i--, w++) { uint32_t p = *w; *w = PAIR(PART1(p) * k + c1, PART2(p) * k + c2); }
	if (n > 0 && n & 1) { d += n - 1; uint32_t m = MIX(SPREAD(*d), SPREAD(color), t); *d = JOIN(m); }
}

uint16_t colour_mix(uint16_t a, uint16_t b, int t)
{
	uint32_t x = MIX(SPREAD(a), SPREAD(b), (uint32_t)t >> 3);
	return JOIN(x);
}
uint16_t colour_scale(uint16_t c, int percent)
{
	int r = (c >> 11) * percent / 100, g = (c >> 5 & 63) * percent / 100, b = (c & 31) * percent / 100;
	if (r > 31) r = 31;
	if (g > 63) g = 63;
	if (b > 31) b = 31;
	return r << 11 | g << 5 | b;
}

/* The next two pixels of a row that may start at an odd address */
#define NEXT(p, odd, rest) ({ uint32_t w_ = *p++; odd ? (w_ = rest >> 16 | w_ << 16, rest = p[-1], w_) : w_; })

void gfx_background(const tex_t *a, int ax, int ay, const tex_t *b, int bx, int by, int t, const uint8_t *dark, uint16_t floor)
{
	uint32_t f = floor | (uint32_t)floor << 16, g1 = PART1(f), g2 = PART2(f), tb = t, ta = 32 - t;
	if (b && t >= 32) { a = b; ax = bx; ay = by; b = 0; }
	if (t <= 0) b = 0;
	for (int y = 0; y < PX_H; y++) {
		pair_t *d = (pair_t *)(pixels + y * PX_W);
		const uint16_t *pa = a->px + (y + ay) * a->w + ax, *pb = b ? b->px + (y + by) * b->w + bx : pa;
		bool oa = (uintptr_t)pa & 2, ob = (uintptr_t)pb & 2;
		const pair_t *p = (const pair_t *)(pa - oa), *q = (const pair_t *)(pb - ob);
		uint32_t ra = oa ? *p++ : 0, rb = ob ? *q++ : 0;
		/* The darkness has quarter steps: neighbouring parts share them out, which hides the bands */
		uint32_t t1 = (dark[y / U] + (y & 1 ? 3 : 0)) >> 2, t2 = (dark[y / U] + (y & 1 ? 1 : 2)) >> 2;
		uint32_t f1 = g1 * t1, f2 = g2 * t2, k1 = 32 - t1, k2 = 32 - t2;
		if (!b) {
			for (int x = 0; x < PX_W / 2; x++) {
				uint32_t w = NEXT(p, oa, ra);
				d[x] = PAIR(PART1(w) * k1 + f1, PART2(w) * k2 + f2);
			}
		} else {
			for (int x = 0; x < PX_W / 2; x++) {
				uint32_t w = NEXT(p, oa, ra), v = NEXT(q, ob, rb);
				uint32_t u1 = (PART1(w) * ta + PART1(v) * tb) >> 5 & M1, u2 = (PART2(w) * ta + PART2(v) * tb) >> 5 & M2;
				d[x] = PAIR(u1 * k1 + f1, u2 * k2 + f2);
			}
		}
	}
}

void gfx_glow(int cx, int cy, int rx, int ry, uint16_t color, int strength)
{
	static uint8_t fall[257];
	cx *= U; cy *= U; rx *= U; ry *= U;
	if (!fall[0]) for (int i = 0; i <= 256; i++) { float v = 1 - i / 256.0f; fall[i] = (uint8_t)(255 * v * v * v); }
	if (strength <= 0 || rx < 1 || ry < 1) return;
	uint32_t c = color | (uint32_t)color << 16, c1 = PART1(c), c2 = PART2(c);
	int kx = (256 << 20) / (rx * rx), ky = (256 << 20) / (ry * ry);
	int x0 = (cx - rx < 0 ? 0 : cx - rx) & ~1, x1 = cx + rx > PX_W ? PX_W : cx + rx;
	for (int y = cy - ry < 0 ? 0 : cy - ry; y < cy + ry && y < PX_H; y++) {
		uint16_t *d = pixels + y * PX_W;
		int dy = (y - cy) * (y - cy) * ky >> 20;
		if (dy > 255) continue;
		for (int x = x0; x < x1; x += 2) {
			int q = dy + ((x - cx) * (x - cx) * kx >> 20);
			if (q > 255) continue;
			/* 0..32 with the remainder shared out between neighbours */
			uint32_t t = (fall[q] * strength + (((x >> 1 ^ y) & 1) << 10) + ((y & 1) << 9)) >> 11, k = 32 - t;
			if (!t) continue;
			pair_t *w = (pair_t *)(d + x);
			*w = PAIR(PART1(*w) * k + c1 * t, PART2(*w) * k + c2 * t);
		}
	}
}

void gfx_fade(uint16_t color, int alpha) { if (alpha > 0) shade(&screen, 0, 0, SCREEN_W, SCREEN_H, color, alpha > 256 ? 256 : alpha); }

void gfx_sprite(canvas_t *c, const tex_t *t, float cx, float cy, float scale, int alpha)
{
	if (!t || alpha <= 0 || scale <= 0.02f) return;
	if (alpha > 256) alpha = 256;
	cx *= U; cy *= U;
	int w = (int)(t->w * scale + 0.5f), h = (int)(t->h * scale + 0.5f);
	int x0 = (int)floorf(cx - w * 0.5f + 0.5f), y0 = (int)floorf(cy - h * 0.5f + 0.5f);
	if (w < 1 || h < 1) return;
	bool same = w == t->w && h == t->h;
	int step = same ? 65536 : (int)(65536 / scale), first = same ? 0 : step / 2 - 32768;
	int i0 = x0 < 0 ? -x0 : 0, i1 = x0 + w > c->w ? c->w - x0 : w;
	for (int j = y0 < 0 ? -y0 : 0; j < h && y0 + j < c->h; j++) {
		uint16_t *d = c->px + (y0 + j) * c->stride + x0;
		int v = first + j * step;
		if (v < 0) v = 0;
		int iy = v >> 16, fy = v >> 11 & 31, iy1 = iy + 1;
		if (iy >= t->h) iy = t->h - 1;
		if (iy1 >= t->h) iy1 = t->h - 1;
		const uint16_t *p = t->px + iy * t->w, *q = t->px + iy1 * t->w;
		const uint8_t *pa = t->a ? t->a + iy * t->w : 0, *qa = t->a ? t->a + iy1 * t->w : 0;
		if (same) {
			for (int i = i0; i < i1; i++) {
				uint32_t a = pa ? (pa[i] * alpha + 1024) >> 11 : alpha >> 3;
				if (a >= 32) d[i] = p[i];
				else if (a) { uint32_t m = MIX(SPREAD(d[i]), SPREAD(p[i]), a); d[i] = JOIN(m); }
			}
			continue;
		}
		for (int i = i0; i < i1; i++) {
			int u = first + i * step;
			if (u < 0) u = 0;
			int ix = u >> 16, fx = u >> 11 & 31, ix1 = ix + 1;
			if (ix >= t->w) ix = t->w - 1;
			if (ix1 >= t->w) ix1 = t->w - 1;
			uint32_t a = 256;
			if (pa) {
				a = (pa[ix] * (32 - fx) + pa[ix1] * fx) * (32 - fy) + (qa[ix] * (32 - fx) + qa[ix1] * fx) * fy;
				if (!a) continue;
				a = a >> 10;
			}
			a = (a * alpha + 1024) >> 11;
			if (!a) continue;
			uint32_t m = MIX(SPREAD(p[ix]), SPREAD(p[ix1]), (uint32_t)fx), n = MIX(SPREAD(q[ix]), SPREAD(q[ix1]), (uint32_t)fx);
			m = MIX(m, n, (uint32_t)fy);
			if (a < 32) m = MIX(SPREAD(d[i]), m, a);
			d[i] = JOIN(m);
		}
	}
}

void gfx_picture(const uint16_t *px, int pw, int ph, float fx, float fy, float fw, float fh)
{
	int x0 = (int)floorf(fx * U + 0.5f), y0 = (int)floorf(fy * U + 0.5f), w = (int)(fw * U + 0.5f), h = (int)(fh * U + 0.5f);
	if (w < 1 || h < 1) return;
	int sx = (pw << 16) / w, sy = (ph << 16) / h;
	for (int j = y0 < 0 ? -y0 : 0; j < h && y0 + j < PX_H; j++) {
		int v = j * sy + sy / 2 - 32768; if (v < 0) v = 0;
		int iy = v >> 16; uint32_t ty = v >> 11 & 31;
		const uint16_t *p = px + iy * pw, *q = iy + 1 < ph ? p + pw : p;
		uint16_t *d = pixels + (y0 + j) * PX_W + x0;
		for (int i = x0 < 0 ? -x0 : 0; i < w && x0 + i < PX_W; i++) {
			int u = i * sx + sx / 2 - 32768; if (u < 0) u = 0;
			int ix = u >> 16, more = ix + 1 < pw; uint32_t tx = u >> 11 & 31;
			uint32_t m = MIX(SPREAD(p[ix]), SPREAD(p[ix + more]), tx), n = MIX(SPREAD(q[ix]), SPREAD(q[ix + more]), tx);
			m = MIX(m, n, ty); d[i] = JOIN(m);
		}
	}
}

void gfx_round(canvas_t *c, int x, int y, int w, int h, int r, uint16_t color, int alpha)
{
	x *= U; y *= U; w *= U; h *= U; r *= U;
	if (r * 2 > h) r = h / 2;
	if (r * 2 > w) r = w / 2;
	for (int j = 0; j < h; j++) {
		int k = j < r ? r - j : j >= h - r ? j - (h - r) + 1 : 0;
		if (!k) { shade_px(c, x, y + j, w, 1, color, alpha); continue; }
		float in = r - sqrtf((float)(r * r) - (k - 0.5f) * (k - 0.5f));
		int full = (int)ceilf(in), part = (int)((full - in) * alpha);
		shade_px(c, x + full, y + j, w - 2 * full, 1, color, alpha);
		if (full) { shade_px(c, x + full - 1, y + j, 1, 1, color, part); shade_px(c, x + w - full, y + j, 1, 1, color, part); }
	}
}

void gfx_frost(uint16_t *dst, const uint16_t *src)
{
	enum { S = FROST * U, STEP = S / 8, W = PX_W / S, H = PX_H / S };	/* 8 x 8 samples of each field */
	static uint32_t small[H + 2][W + 2];
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		uint32_t r = 0, g = 0, b = 0;
		for (int j = 0; j < 8 * STEP; j += STEP) for (int i = 0; i < 8 * STEP; i += STEP) {
			uint16_t p = src[(y * S + j) * PX_W + x * S + i];
			r += p >> 11; g += p >> 5 & 63; b += p & 31;
		}
		small[y + 1][x + 1] = SPREAD((r >> 6) << 11 | (g >> 6) << 5 | b >> 6);
	}
	for (int y = 1; y <= H; y++) { small[y][0] = small[y][1]; small[y][W + 1] = small[y][W]; }
	memcpy(small[0], small[1], sizeof(small[0])); memcpy(small[H + 1], small[H], sizeof(small[0]));
	for (int y = 0; y < PX_H; y++) {
		int v = y + S / 2, iy = v / S, fy = v % S * 32 / S;
		for (int x = 0; x < PX_W; x++) {
			int u = x + S / 2, ix = u / S;
			uint32_t fx = u % S * 32 / S;
			uint32_t m = MIX(small[iy][ix], small[iy][ix + 1], fx), n = MIX(small[iy + 1][ix], small[iy + 1][ix + 1], fx);
			m = MIX(m, n, (uint32_t)fy);
			dst[y * PX_W + x] = JOIN(m);
		}
	}
}

/* ---------------------------------------------------------------- boxes */
#define FOCUS (420.0f * U)	/* distance of the eye */
#define DEPTH (15.0f * U)	/* of a box */
#define MIRROR (30 * U)	/* lines of the reflection */

/* One upright side of a box, from (x0, z0) to (x1, z1) seen from above, origin in the middle of the box */
static void side(const box_t *b, const tex_t *tex, float x0, float z0, float x1, float z1, float height, int bright, bool shine)
{
	float s0 = FOCUS / (FOCUS + z0), s1 = FOCUS / (FOCUS + z1), left = b->x + x0 * s0, right = b->x + x1 * s1;
	float mid = b->bottom - height * 0.5f, dx = x1 - x0, dz = z1 - z0;
	if (right - left < 0.3f || right <= 0 || left >= PX_W || bright <= 0) return;
	int c0 = left < 0 ? 0 : (int)floorf(left), c1 = right > PX_W ? PX_W : (int)ceilf(right);
	const uint32_t plain = SPREAD(b->spine);
	const bool fine = b->scale > 0.8f;	/* small boxes are squeezed so much that it makes no difference */
	for (int col = c0; col < c1; col++) {
		float px = clampf(col + 0.5f, left, right) - b->x;
		float t = clampf((px * (FOCUS + z0) - x0 * FOCUS) / (dx * FOCUS - px * dz), 0, 1);
		float half = height * 0.5f * FOCUS / (FOCUS + z0 + t * dz);
		int top = (int)((mid - half) * 65536), end = (int)((mid + half) * 65536);
		/* How much of this column the side covers, for smooth edges */
		float cover = (right < col + 1 ? right : col + 1) - (left > col ? left : col);
		int edge = cover > 0.97f ? 32 : (int)(cover * 32);
		int y0 = top >> 16, y1 = (end + 65535) >> 16;
		const uint16_t *p = 0, *q = 0;
		int fx = 0, step = 0, limit = 0;
		if (end - top < 65536) continue;
		if (tex) {
			int u = (int)(t * tex->w * 65536) - 32768;
			if (u < 0) u = 0;
			int ix = u >> 16; fx = u >> 11 & 31;
			if (ix > tex->w - 1) ix = tex->w - 1;
			p = tex->px + ix * tex->h; q = ix + 1 < tex->w ? p + tex->h : p;
			step = (int)(((int64_t)tex->h << 32) / (end - top)); limit = (tex->h - 1) << 16;
		}
		uint32_t light = bright;
		if (!tex && (col == c0 || col == c1 - 1)) light = light * 3 / 4;
		int y = y0 < 0 ? 0 : y0, stop = y1 > PX_H ? PX_H : y1;
		uint16_t *d = pixels + y * PX_W + col;
		int v = tex ? (int)((int64_t)(y * 65536 + 32768 - top) * step >> 16) - 32768 : 0;
		if (!tex && edge == 32) {
			uint32_t m = plain * light >> 5 & MASK; uint16_t c = JOIN(m);
			for (; y < stop; y++, d += PX_W) {
				if (y > y0 && y < y1 - 1) { *d = c; continue; }
				int k = y == y0 ? (65536 - (top & 65535)) >> 11 : end & 65535 ? (end & 65535) >> 11 : 32;
				uint32_t n = MIX(SPREAD(*d), m, (uint32_t)k); *d = JOIN(n);
			}
		}
		for (; y < stop; ) {
			/* The middle part, where nothing needs checking */
			if (tex && edge == 32 && y > y0 && v >= 0) {
				int n = (y1 - 1 < stop ? y1 - 1 : stop) - y, m = (limit - 1 - v) / step + 1;
				if (m < n) n = m;
				if (n > 0) y += n;
				if (fine && fx) for (; n > 0; n--, d += PX_W, v += step) {
					int iy = v >> 16; uint32_t fy = v >> 11 & 31;
					uint32_t a = MIX(SPREAD(p[iy]), SPREAD(p[iy + 1]), fy), c = MIX(SPREAD(q[iy]), SPREAD(q[iy + 1]), fy);
					a = MIX(a, c, (uint32_t)fx) * light >> 5 & MASK;
					*d = JOIN(a);
				} else for (; n > 0; n--, d += PX_W, v += step) {
					int iy = v >> 16; uint32_t fy = v >> 11 & 31;
					uint32_t a = MIX(SPREAD(p[iy]), SPREAD(p[iy + 1]), fy) * light >> 5 & MASK;
					*d = JOIN(a);
				}
				if (y >= stop) break;
			}
			uint32_t m = plain;
			if (tex) {
				int w = v < 0 ? 0 : v > limit ? limit : v, iy = w >> 16, more = iy < tex->h - 1;
				uint32_t fy = w >> 11 & 31;
				uint32_t m0 = MIX(SPREAD(p[iy]), SPREAD(p[iy + more]), fy), m1 = MIX(SPREAD(q[iy]), SPREAD(q[iy + more]), fy);
				m = MIX(m0, m1, (uint32_t)fx);
			}
			m = m * light >> 5 & MASK;
			int k = edge;
			if (y == y0) k = k * (65536 - (top & 65535)) >> 16;
			if (y == y1 - 1 && (end & 65535)) k = k * (end & 65535) >> 16;
			if (k < 32) m = MIX(SPREAD(*d), m, (uint32_t)k);
			*d = JOIN(m);
			y++; d += PX_W; v += step;
		}
		if (shine) {	/* a slanted band of light */
			float at = (b->shine * 2.2f - 0.6f - t) * 2 * half * 1.3f + mid - half;
			int r = (int)(half * 0.42f);
			for (int j = -r; j <= r; j++) {
				int k = 11 - 11 * abs(j) / (r + 1);
				y = (int)at + j;
				if (y <= y0 || y >= y1 - 1 || y < 0 || y >= PX_H) continue;
				uint16_t *e = pixels + y * PX_W + col;
				uint32_t m = MIX(SPREAD(*e), SPREAD(0xffff), (uint32_t)k); *e = JOIN(m);
			}
		}
		if (b->reflect > 0 && edge > 8) {
			int w = limit - step / 2;
			for (int j = 0; j < MIRROR; j++, w -= step) {
				y = y1 + j;
				if (y >= PX_H || y < 0) break;
				uint32_t m = tex ? SPREAD(p[(w < 0 ? 0 : w) >> 16]) : plain, k = b->reflect * (MIRROR - j) / MIRROR;
				m = m * light >> 5 & MASK;
				uint16_t *e = pixels + y * PX_W + col;
				/* the last bits of k alternate, otherwise the few steps show */
				if ((uint32_t)(j ^ col) & 1 && k) k--;
				m = MIX(SPREAD(*e), m, k); *e = JOIN(m);
			}
		}
	}
}

void gfx_box(const box_t *units)
{
	box_t px = *units; const box_t *b = &px;
	px.x *= U; px.bottom *= U;	/* the pictures are made for the screen already */
	if (!b->front || b->scale <= 0.02f) return;
	float w = b->front->w * b->scale * 0.5f, h = b->front->h * b->scale, d = DEPTH * b->scale * 0.5f;
	float c = cosf(b->turn), s = sinf(b->turn);
	/* Corners seen from above; z grows away from the eye */
	float x[4], z[4]; const float cx[4] = { -w, w, w, -w }, cz[4] = { -d, -d, d, d };
	for (int i = 0; i < 4; i++) { x[i] = cx[i] * c - cz[i] * s; z[i] = cx[i] * s + cz[i] * c; }
	int front = (int)(b->bright * (0.62f + 0.38f * fabsf(c)) + 0.5f), across = (int)(b->bright * (0.35f + 0.5f * fabsf(s)) + 0.5f);
	side(b, 0, x[3], z[3], x[0], z[0], h, across, false);			/* spine, seen from the left */
	side(b, 0, x[1], z[1], x[2], z[2], h, across, false);			/* opening side */
	if (c < 0) side(b, b->back, x[2], z[2], x[3], z[3], h, front, false);
	else side(b, b->front, x[0], z[0], x[1], z[1], h, front, b->shine >= 0 && b->shine <= 1);
}

/* A button with its letter; returns where the words after it end */
int hint(int x, int y, const char *key, const char *what, uint16_t accent, int alpha)
{
	int w = text_width(FONT_BOLD, 12, key);
	gfx_round(&screen, x, y - 11, 14, 14, 7, accent, alpha);
	text_alpha = alpha;
	text(&screen, FONT_BOLD, 12, x + (15 - w) / 2, y, RGB(14, 15, 20), key);
	x = text(&screen, FONT_TEXT, 13, x + 18, y, C_TEXT, what);
	text_alpha = 256;
	return x + 9;
}
