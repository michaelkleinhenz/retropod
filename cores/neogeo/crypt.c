/* GnGeo's decryption, and a replacement for the part that puts the pictures of the late games in
 * order. GnGeo reads four bytes here and four bytes there out of a copy of all pictures. That
 * needs 128 MB of memory, or days on a memory card. This one works out where each piece goes to
 * instead of where it comes from: it reads the pictures from start to end and collects the pieces
 * for 16 MB of the result, a few times over. GPL-2.0-or-later */
#include <sys/mman.h>
#include "big.h"
#include "SDL.h"
#include "roms.h"
static void neogeo_gfx_decrypt(GAME_ROMS *r, int extra_xor);
#include "neocrypt.inc"

/* The address steps of neogeo_gfx_decrypt_plain(), backwards */
static inline unsigned goes_to(unsigned b, int extra_xor)
{
	b ^= address_0_7_xor[b >> 8 & 0xff];
	b ^= address_16_23_xor2[b >> 8 & 0xff] << 16;
	b ^= address_16_23_xor1[b & 0xff] << 16;
	b ^= address_8_15_xor2[b & 0xff] << 8;
	b ^= address_8_15_xor1[b >> 16 & 0xff] << 8;
	return b ^ extra_xor;
}

static void neogeo_gfx_decrypt(GAME_ROMS *r, int extra_xor)
{
	const unsigned n = r->tiles.size / 4, all = 1 << 24;
	const uint8_t *from = r->tiles.p;
	unsigned window = 4 << 20;	/* pieces */
	uint32_t *part = MAP_FAILED;
	bool simple = !(n & (n - 1)), prehistoric = r->tiles.size == 0x3000000;

	if (n > all || (!simple && !prehistoric)) { neogeo_gfx_decrypt_plain(r, extra_xor); return; }
	while (window >= 1 << 19 && (part = mmap(0, window * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)) == MAP_FAILED) window /= 2;
	uint8_t *to = big_malloc(r->tiles.size);
	if (part == MAP_FAILED || !to) big_fail();
	madvise((void *)from, r->tiles.size, MADV_SEQUENTIAL);

	unsigned passes = (n + window - 1) / window;
	gn_init_pbar("", passes * 64);
	for (unsigned pass = 0; pass < passes; pass++) {
		const unsigned first = pass * window;
		for (unsigned b = 0; b < all; b++) {
			if (!(b & 0x3ffff)) gn_update_pbar(pass * 64 + (b >> 18));
			unsigned at = goes_to(b, extra_xor);
			if (at - first >= window || at >= n) continue;
			unsigned s = !prehistoric ? b & (n - 1) : at < 0x800000 ? b & 0x7fffff : 0x800000 + (b & 0x3fffff);
			const uint8_t *c = from + 4 * s;
			uint8_t *o = (uint8_t *)(part + (at - first));
			decrypt(o, o + 3, c[0], c[3], type0_t03, type0_t12, type1_t03, s, s >> 8 & 1);
			decrypt(o + 1, o + 2, c[1], c[2], type0_t12, type0_t03, type1_t12, s, (s >> 16 ^ address_16_23_xor2[s >> 8 & 0xff]) & 1);
		}
		unsigned count = n - first < window ? n - first : window;
		memcpy(to + 4 * first, part, count * 4);
	}
	gn_terminate_pbar();
	munmap(part, window * 4);
	big_free(r->tiles.p);
	r->tiles.p = to;
}
