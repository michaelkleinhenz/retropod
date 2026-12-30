/* Test cartridge for the Genesis core: scrolling, 60 sprites, FM and PSG sound, pad, SRAM. GPL-2.0-or-later */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
#define VDATA (*(volatile u16 *)0xc00000)
#define VCTRL (*(volatile u16 *)0xc00004)
#define VCTRL32 (*(volatile u32 *)0xc00004)
#define PSG (*(volatile u8 *)0xc00011)
#define Z80REQ (*(volatile u16 *)0xa11100)
#define Z80RES (*(volatile u16 *)0xa11200)
#define YM(n) (*(volatile u8 *)(0xa04000 + (n)))
#define PAD (*(volatile u8 *)0xa10003)
#define PADC (*(volatile u8 *)0xa10009)
#define SRAM ((volatile u8 *)0x200001)
#include "font8x8.h"
static void vram(u32 a, u32 cmd) { VCTRL32 = cmd | (a & 0x3fff) << 16 | a >> 14; }
static void ym(int r, int v) { while (YM(0) & 0x80) ; YM(0) = r; while (YM(0) & 0x80) ; YM(1) = v; }
static void text(int x, int y, const char *s) { vram(0xc000 + (y * 64 + x) * 2, 0x40000000); while (*s) VDATA = 0x8000 | *s++; }
int main(void)
{
	static const u8 regs[] = { 4, 0x74, 0x30, 0, 7, 0x78, 0, 0, 0, 0, 0xff, 0, 0x81, 0x3f, 0, 2, 1, 0, 0 };
	if (*(volatile u8 *)0xa10001 & 15) *(volatile u32 *)0xa14000 = 0x53454741;
	(void)VCTRL;
	for (int i = 0; i < 19; i++) VCTRL = 0x8000 | i << 8 | regs[i];
	Z80REQ = 0x100; Z80RES = 0x100; while (Z80REQ & 0x100) ;
	vram(0, 0x40000000); for (int i = 0; i < 32768; i++) VDATA = 0;
	vram(0, 0x40000000);
	for (int c = 0; c < 128; c++) for (int j = 0; j < 8; j++) { u32 v = 0; for (int i = 0; i < 8; i++) v = v << 4 | (font8x8[c * 8 + j] & 0x80 >> i ? 15 : 0); VDATA = v >> 16; VDATA = v; }
	for (int t = 0; t < 16; t++) for (int j = 0; j < 8; j++) { { u16 v = j == 0 ? 0 : 0x1111 * (t < 8 ? 1 + t % 5 : 7 + t % 5); VDATA = v; VDATA = v & 0xfff0; } }
	vram(0, 0xc0000000); static const u16 pal[] = { 0x200, 0x422, 0x642, 0x864, 0xa86, 0xca8, 0x48, 0x6a, 0x8c, 0xae, 0x2e, 0x4e, 0xc4, 0xe6, 0x888, 0xeee };
	for (int i = 0; i < 64; i++) VDATA = pal[i & 15];
	vram(0xe000, 0x40000000); for (int i = 0; i < 2048; i++) VDATA = 128 + ((i >> 6) + (i & 63)) % 5;
	int starts = SRAM[0] == 'R' ? SRAM[2] + 1 : 1; SRAM[2] = starts; SRAM[0] = 'R';
	char s[] = "GENESIS TEST  START NUMBER 000"; s[27] = '0' + starts / 100 % 10; s[28] = '0' + starts / 10 % 10; s[29] = '0' + starts % 10; text(4, 2, s);
	ym(0x22, 0); ym(0x27, 0); ym(0x28, 0); ym(0x2b, 0);
	for (int o = 0; o < 16; o += 4) { ym(0x30 + o, 0x71 - o * 4); ym(0x40 + o, o == 12 ? 8 : 0x26); ym(0x50 + o, 0x5f); ym(0x60 + o, 5); ym(0x70 + o, 2); ym(0x80 + o, 0x11); ym(0x90 + o, 0); }
	ym(0xb0, 0x32); ym(0xb4, 0xc0); PADC = 0x40;
	int px = 0, py = 0;
	for (u32 f = 0;; f++) {
		while (VCTRL & 8) ; while (!(VCTRL & 8)) ;
		PAD = 0x40; __asm__("nop;nop;nop;nop"); u8 k = ~PAD; PAD = 0; __asm__("nop;nop;nop;nop"); u8 k2 = ~PAD;
		if (k & 1) py--; if (k & 2) py++; if (k & 4) px--; if (k & 8) px++;
		vram(0xfc00, 0x40000000); VDATA = 0; VDATA = -(f + px * 4);
		vram(0, 0x40000010); VDATA = 0; VDATA = f / 2 + py * 4;
		vram(0xf000, 0x40000000);
		for (int i = 0; i < 60; i++) { VDATA = 140 + (i * 37 + f * (1 + (i & 3)) + py * 2) % 200; VDATA = 0x0500 | (i == 59 ? 0 : i + 1); VDATA = 0x8000 | (136 + (i & 7)); VDATA = 130 + (i * 53 + f + px * 2) % 310; }
		char b[] = "A B C S"; for (int i = 0; i < 7; i += 2) { int d = i == 0 ? k2 & 16 : i == 2 ? k & 16 : i == 4 ? k & 32 : k2 & 32; if (!d) b[i] = '-'; } text(4, 4, b);
		if (f % 24 == 0) { static const u16 n[] = { 644, 723, 811, 965, 1084, 965, 811, 723 }; u16 v = n[f / 24 % 8]; ym(0x28, 0); ym(0xa4, 0x20 | v >> 8); ym(0xa0, v); ym(0x28, 0xf0); PSG = 0x80 | (254 >> (f / 48 & 1)) % 16; PSG = 254 >> (f / 48 & 1) >> 4; PSG = 0x96; }
	}
}
/* The compiler's helpers for 32 bit arithmetic, which the 68000 lacks */
void *memcpy(void *d, const void *s, unsigned long n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
u32 __mulsi3(u32 a, u32 b) { u32 r = 0; for (; b; b >>= 1, a <<= 1) if (b & 1) r += a; return r; }
u32 __udivmod(u32 a, u32 b, int mod) { u32 q = 0, r = 0; for (int i = 31; i >= 0; i--) { r = r << 1 | (a >> i & 1); if (r >= b) { r -= b; q |= 1u << i; } } return mod ? r : q; }
u32 __udivsi3(u32 a, u32 b) { return __udivmod(a, b, 0); }
u32 __umodsi3(u32 a, u32 b) { return __udivmod(a, b, 1); }
int __divsi3(int a, int b) { u32 q = __udivmod(a < 0 ? -a : a, b < 0 ? -b : b, 0); return (a ^ b) < 0 ? -q : q; }
int __modsi3(int a, int b) { u32 r = __udivmod(a < 0 ? -a : a, b < 0 ? -b : b, 1); return a < 0 ? -r : r; }
