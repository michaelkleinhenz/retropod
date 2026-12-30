/*
 * Starfall: a tiny Game Boy Advance game to test RetroPod with. GPL-2.0-or-later
 * Steer with the D-pad, collect stars, avoid rocks. Uses sprites, a bitmap
 * background, the tone and noise channels and battery backed memory.
 */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
#define REG(a) (*(volatile u16 *)(0x04000000 + (a)))
#define VRAM ((volatile u16 *)0x06000000)
#define OBJ ((volatile u16 *)0x06014000)
#define OAM ((volatile u16 *)0x07000000)
#define PAL ((volatile u16 *)0x05000200)
#define SRAM ((volatile u8 *)0x0e000000)
#define RGB5(r, g, b) ((r) | (g) << 5 | (b) << 10)
#include "font8x8.h"

enum { N = 14 };
static struct { int x, y, speed, kind; } o[N];
static u32 seed = 12345;
static int score, best, lives, frame, hurt;

static u32 rnd(void) { seed = seed * 1103515245 + 12345; return seed >> 16; }
static void vsync(void) { while (REG(6) >= 160) ; while (REG(6) < 160) ; }

static u16 sky(int x, int y)
{
	u32 h = (x * 7919 + y * 104729) * 2654435761u;
	int v = y / 14;
	if (h >> 23 == 5) return RGB5(20 + (h & 7), 20 + (h & 7), 28);
	return RGB5(2 + v / 2, 1 + v / 4, 7 + v);
}
static void text(int x, int y, const char *s, u16 c)
{
	for (; *s; s++, x += 8)
		for (int j = 0; j < 8; j++) for (int i = 0; i < 8; i++)
			VRAM[(y + j) * 240 + x + i] = font8x8[(u8)*s * 8 + j] & 0x80 >> i ? c : sky(x + i, y + j);
}
static void number(int x, int y, int v, u16 c)
{
	char s[6]; for (int i = 4; i >= 0; i--) { s[i] = '0' + v % 10; v /= 10; } s[5] = 0; text(x, y, s, c);
}

static const char ship[16][17] = {
	".......11.......", ".......11.......", "......1221......", "......1221......", ".....122221.....", ".....123321.....",
	"....12333321....", "....12333321....", "...1223333221...", "..122223322221..", ".12222222222221.", "1222112222112221",
	"121..122221..121", "1.....1441.....1", "......4554......", ".......55......." };
static const char star[16][17] = {
	"................", ".......55.......", ".......55.......", "......5665......", "......5665......", ".55555666655555.",
	"..566666666665..", "...5666666665...", "....56666665....", "....56666665....", "...5666556665...", "...565....565...",
	"..55........55..", "................", "................", "................" };
static const char rock[16][17] = {
	"................", ".....77777......", "...7788888777...", "..788889988887..", "..788899988887..", ".78888888888887.",
	".78899888889887.", ".78898888889987.", ".78888888888887.", ".77888899888877.", "..788889988877..", "..77888888887...",
	"...778888877....", ".....77777......", "................", "................" };

static void sprite(int index, const char (*p)[17])	/* 4 bit tiles, 1D mapping */
{
	for (int t = 0; t < 4; t++) for (int y = 0; y < 8; y++) for (int w = 0; w < 2; w++) {
		u16 v = 0;
		for (int i = 0; i < 4; i++) { char c = p[(t >> 1) * 8 + y][(t & 1) * 8 + w * 4 + i]; v |= (c == '.' ? 0 : c - '0') << i * 4; }
		OBJ[index * 64 + t * 16 + y * 2 + w] = v;
	}
}
static void put(int i, int x, int y, int tile)
{
	OAM[i * 4] = (y & 255) | (y > 159 ? 0x200 : 0); OAM[i * 4 + 1] = (x & 511) | 0x4000; OAM[i * 4 + 2] = 512 + tile * 4;
}
static void beep(int hz) { REG(0x60) = 0; REG(0x62) = 0xa280; REG(0x64) = 0x8000 | (2048 - 131072 / hz); }
static void crash(void) { REG(0x78) = 0xf300; REG(0x7c) = 0x8063; }
static void place(int i, int y) { o[i].x = rnd() % 224; o[i].y = y * 16; o[i].speed = 14 + rnd() % 18 + score / 8; o[i].kind = rnd() % 5 < 2 ? 1 : 2; }

int main(void)
{
	int x = 112, y = 136, over = 1;

	REG(0x204) = 0x4317;
	REG(0) = 0x1443;
	for (int j = 0; j < 160; j++) for (int i = 0; i < 240; i++) VRAM[j * 240 + i] = sky(i, j);
	static const u16 pal[] = { 0, RGB5(10, 14, 22), RGB5(20, 24, 30), RGB5(8, 26, 31), RGB5(31, 14, 4), RGB5(31, 24, 6),
		RGB5(31, 31, 16), RGB5(9, 7, 9), RGB5(17, 13, 14), RGB5(24, 19, 18) };
	for (int i = 0; i < 10; i++) PAL[i] = pal[i];
	sprite(0, ship); sprite(1, star); sprite(2, rock);
	for (int i = 0; i < 128; i++) OAM[i * 4] = 0x200;
	REG(0x84) = 0x80; REG(0x80) = 0xff77; REG(0x82) = 2;
	best = SRAM[0] == 'S' && SRAM[1] == 'F' ? SRAM[2] | SRAM[3] << 8 : 0;
	text(8, 4, "STARS", RGB5(31, 28, 12)); text(152, 4, "BEST", RGB5(18, 20, 26)); number(188, 4, best, RGB5(18, 20, 26));
	for (int i = 0; i < N; i++) place(i, -(int)(rnd() % 160));

	for (;; frame++) {
		u16 k = ~REG(0x130);
		vsync();
		if (over) {
			if (frame % 64 == 0) text(56, 76, over == 2 ? "GAME OVER - START" : "   PRESS START   ", RGB5(31, 31, 31));
			if (frame % 64 == 40) text(56, 76, "                 ", 0);
			if (k & 9) {	/* Start or A */
				text(56, 76, "                 ", 0);
				over = score = 0; lives = 3; seed += frame;
				for (int i = 0; i < N; i++) place(i, -(int)(rnd() % 160));
			}
		} else {
			int v = k & 2 ? 4 : 2;	/* B: faster */
			if (k & 32 && x > 0) x -= v;
			if (k & 16 && x < 224) x += v;
			if (k & 64 && y > 24) y -= v;
			if (k & 128 && y < 144) y += v;
			for (int i = 0; i < N; i++) {
				o[i].y += o[i].speed;
				int oy = o[i].y >> 4, dx = o[i].x - x, dy = oy - y;
				if (oy > 160) place(i, -16);
				if (dx > -11 && dx < 11 && dy > -11 && dy < 11) {
					if (o[i].kind == 1) { score++; beep(660 + (score & 7) * 110); place(i, -16); }
					else if (!hurt) {
						crash(); hurt = 60; place(i, -16);
						if (!--lives) {
							over = 2;
							if (score > best) { best = score; SRAM[2] = best; SRAM[3] = best >> 8; SRAM[0] = 'S'; SRAM[1] = 'F'; number(188, 4, best, RGB5(18, 20, 26)); }
						}
					}
				}
			}
			number(56, 4, score, RGB5(31, 31, 31));
			static const char *l[] = { "   ", "\3  ", "\3\3 ", "\3\3\3" };
			text(112, 4, l[lives], RGB5(31, 8, 8));
		}
		if (hurt) hurt--;
		put(0, x, hurt & 4 ? 200 : y, 0);
		for (int i = 0; i < N; i++) put(i + 1, o[i].x, o[i].y >> 4, o[i].kind);
	}
}
