/* Enlarging pictures. On ARM the code for a line is written for the size at hand: without a table
 * to look at for every pixel it takes a third of the time. GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include "stretch.h"
#ifdef __arm__
#include <sys/mman.h>
#endif

#include "board.h"
#define MAX PX_W
static const uint16_t *at; static const uint8_t *part; static int count;

/* Averages of RGB565 pixels, one or two at a time */
#define AVG1(a, b) (((a) & (b)) + ((((a) ^ (b)) & 0xf7de) >> 1))
#define AVG2(a, b) (((a) & (b)) + ((((a) ^ (b)) >> 1) & 0x7bef7bef))

static void line_c(const uint16_t *s, uint16_t *d)
{
	for (int i = 0; i < count; i++) {
		const uint16_t *p = s + at[i];
		unsigned a = p[0], b, m;
		if (!part[i]) { d[i] = a; continue; }
		b = p[1]; m = AVG1(a, b);
		d[i] = part[i] == 2 ? m : part[i] == 1 ? AVG1(a, m) : AVG1(b, m);
	}
}

static void mix_c(uint32_t *d, const uint32_t *a, const uint32_t *b, int words, int w)
{
	if (w == 2) for (int i = 0; i < words; i++) d[i] = AVG2(a[i], b[i]);
	else {
		const uint32_t *near = w == 1 ? a : b;
		for (int i = 0; i < words; i++) { uint32_t m = AVG2(a[i], b[i]); d[i] = AVG2(near[i], m); }
	}
}

#ifdef __arm__
static uint32_t *code, *pc;	/* NULL: could not be written, line_c() does it */

/*
 * r0 source, r1 destination, r2 0xf7de, ip temporary.
 * r3 and r4 hold two source pixels, r5 their average, lr a result, r6 to r9 the next eight pixels.
 */
enum { SRC, DST, MASK, PIX0, PIX1, HALF, OUT0, IP = 12, LR = 14 };
static void op(uint32_t i) { *pc++ = 0xe0000000u | i; }
static void average(int d, int a, int b)	/* d is neither of the other two */
{
	op(a << 16 | d << 12 | b);			/* and d, a, b */
	op(0x0200000 | a << 16 | IP << 12 | b);		/* eor ip, a, b */
	op(IP << 16 | IP << 12 | MASK);			/* and ip, ip, mask */
	op(0x0800000 | d << 16 | d << 12 | 1 << 7 | 1 << 5 | IP);	/* add d, d, ip, lsr #1 */
}

static bool write_code(void)
{
	enum { ROOM = MAX * 40 + 4096 };	/* 10 instructions a pixel at most */
	int base = 0, have[2] = { -1, -1 }, half = -1, out = 0;
	if (count > MAX) return false;
	if (!code) {
		code = mmap(0, ROOM, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (code == MAP_FAILED) { code = 0; return false; }
	}
	pc = code;
	op(0x92d43f0);					/* push {r4-r9, lr} */
	for (int i = 0; i < count; i++) {
		int p = at[i], w = part[i], r[2];
		for (int k = 0; k < (w ? 2 : 1); k++) {	/* the source pixels this one needs */
			int want = p + k, reg = have[0] == want ? 0 : have[1] == want ? 1 : -1;
			if (reg < 0) {
				reg = have[0] == (k ? p : p + 1) ? 1 : 0;	/* not over the other one */
				int off = (want - base) * 2;
				if (off > 254) { op(0x2800000 | SRC << 16 | SRC << 12 | 252); base += 126; off -= 252; }	/* add r0, r0, #252 */
				if (off > 254 || off < 0) return false;
				op(0x1d000b0 | SRC << 16 | (PIX0 + reg) << 12 | (off >> 4) << 8 | (off & 15));	/* ldrh reg, [r0, #off] */
				have[reg] = want;
			}
			r[k] = PIX0 + reg;
		}
		int v = r[0], word = OUT0 + out / 2;
		if (w) {
			if (half != p) { average(HALF, r[0], r[1]); half = p; }
			v = HALF;
			if (w != 2) { v = i & 1 ? LR : word; average(v, r[w == 3], HALF); }
		}
		if (i & 1) op(0x1800000 | word << 16 | word << 12 | 16 << 7 | v);	/* orr word, word, v, lsl #16 */
		else if (v != word) op(0x1a00000 | word << 12 | v);			/* mov word, v */
		if (++out == 8) { op(0x8a00000 | DST << 16 | 0xf << OUT0); out = 0; }	/* stmia r1!, {r6-r9} */
	}
	for (int k = 0; k + 1 < out; k += 2) op(0x4800004 | DST << 16 | (OUT0 + k / 2) << 12);	/* str word, [r1], #4 */
	if (out & 1) op(0x1c000b0 | DST << 16 | (OUT0 + out / 2) << 12);	/* strh word, [r1] */
	op(0x8bd83f0);					/* pop {r4-r9, pc} */
	if ((char *)pc - (char *)code > ROOM) return false;	/* cannot be, see MAX */
	__builtin___clear_cache((char *)code, (char *)pc);
	return true;
}

/* n is a multiple of 4 words */
void mix_half(uint32_t *d, const uint32_t *a, const uint32_t *b, int n);
void mix_quarter(uint32_t *d, const uint32_t *near, const uint32_t *far, int n);
#define AVG(d, a, b) "	eor lr, " a ", " b "\n	and " d ", " a ", " b "\n	and lr, ip, lr, lsr #1\n	add " d ", " d ", lr\n"
__asm__(
	"	.text\n	.arm\n	.align 5\n"
	"mix_half:\n	push {r4-r11, lr}\n	ldr ip, 9f\n"
	"1:	ldmia r1!, {r4-r7}\n	ldmia r2!, {r8-r11}\n"
	AVG("r4", "r4", "r8") AVG("r5", "r5", "r9") AVG("r6", "r6", "r10") AVG("r7", "r7", "r11")
	"	subs r3, r3, #4\n	stmia r0!, {r4-r7}\n	bgt 1b\n	pop {r4-r11, pc}\n"
	"9:	.word 0x7bef7bef\n	.align 5\n"
	"mix_quarter:\n	push {r4-r11, lr}\n	ldr ip, 9b\n"
	"1:	ldmia r1!, {r4-r7}\n	ldmia r2!, {r8-r11}\n"
	AVG("r8", "r4", "r8") AVG("r4", "r4", "r8") AVG("r9", "r5", "r9") AVG("r5", "r5", "r9")
	AVG("r10", "r6", "r10") AVG("r6", "r6", "r10") AVG("r11", "r7", "r11") AVG("r7", "r7", "r11")
	"	subs r3, r3, #4\n	stmia r0!, {r4-r7}\n	bgt 1b\n	pop {r4-r11, pc}\n");
#endif

static bool ready;
void stretch_prepare(const uint16_t *pos, const uint8_t *w, int n)
{
	at = pos; part = w; count = n; ready = false;
#ifdef __arm__
	ready = write_code();
#endif
}

void stretch_line(const uint16_t *s, uint16_t *d)
{
#ifdef __arm__
	if (ready) { ((void (*)(const uint16_t *, uint16_t *, unsigned))code)(s, d, 0xf7de); return; }
#endif
	line_c(s, d);
}

void stretch_mix(uint16_t *d, const uint16_t *a, const uint16_t *b, int n, int w)
{
	uint32_t *dw = (uint32_t *)d; const uint32_t *aw = (const uint32_t *)a, *bw = (const uint32_t *)b;
	int words = n / 2, done = 0;
#ifdef __arm__
	done = words & ~3;
	if (done) { if (w == 2) mix_half(dw, aw, bw, done); else if (w == 1) mix_quarter(dw, aw, bw, done); else mix_quarter(dw, bw, aw, done); }
#endif
	mix_c(dw + done, aw + done, bw + done, words - done, w);
	if (n & 1) d[n - 1] = a[n - 1];
}
