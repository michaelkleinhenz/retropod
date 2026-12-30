/* regdump: read-only register snapshot for the TrimUI Model S (Allwinner F1C200s).
 * Maps /dev/mem PROT_READ only. Never writes a register. Skips FIFO/data registers,
 * where a read has side effects, and blocks whose clock is gated or held in reset.
 * GPL-2.0-or-later */
#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

struct skip { uint32_t from, to; };
struct blk {
	const char *name; uint32_t base, len;
	int gate, gbit;		/* CCU gate register offset / bit, -1 = always on */
	int rst, rbit;		/* CCU reset register offset / bit */
	struct skip s[2];
};
static const struct blk blks[] = {
	{ "CCU",    0x01c20000, 0x2e0, -1,0, -1,0, {{0,0},{0,0}} },
	{ "PIO",    0x01c20800, 0x2c8, -1,0, -1,0, {{0,0},{0,0}} },
	{ "PWM",    0x01c21000, 0x010, -1,0, -1,0, {{0,0},{0,0}} },
	{ "KEYADC", 0x01c23400, 0x010, -1,0, -1,0, {{0,0},{0,0}} },
	/* 0x64..0x6c are the CPU-interface data ports: reading them clocks the panel bus */
	{ "TCON",   0x01c0c000, 0x200, 0x64,4,  0x2c4,4,  {{0x64,0x6c},{0,0}} },
	{ "DEBE",   0x01e60800, 0x100, 0x64,12, 0x2c4,12, {{0,0},{0,0}} },
	/* TX/RX data FIFOs */
	{ "CODEC",  0x01c23c00, 0x080, 0x68,0,  0x2d0,0,  {{0x0c,0x0c},{0x18,0x18}} },
};

static int fd;
static volatile const uint32_t *map(uint32_t pa)
{
	void *p = mmap(0, 0x1000, PROT_READ, MAP_SHARED, fd, pa & ~0xfffu);
	return p == MAP_FAILED ? 0 : (volatile const uint32_t *)p;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/dev/mem";
	volatile const uint32_t *ccu;
	unsigned i, o, k;

	fd = open(path, O_RDONLY | O_SYNC);
	if (fd < 0) { perror(path); return 1; }
	ccu = map(0x01c20000);
	if (!ccu) { perror("mmap CCU"); return 1; }

	for (i = 0; i < sizeof(blks) / sizeof(blks[0]); i++) {
		const struct blk *b = &blks[i];
		volatile const uint32_t *p;
		if (b->gate >= 0 && !((ccu[b->gate / 4] >> b->gbit) & 1)) {
			printf("# %s skipped: clock gated\n", b->name); continue;
		}
		if (b->rst >= 0 && !((ccu[b->rst / 4] >> b->rbit) & 1)) {
			printf("# %s skipped: in reset\n", b->name); continue;
		}
		p = map(b->base);
		if (!p) { printf("# %s skipped: mmap failed\n", b->name); continue; }
		printf("# %s @ 0x%08x\n", b->name, b->base);
		for (o = 0; o < b->len; o += 4) {
			for (k = 0; k < 2; k++)
				if (b->s[k].to && o >= b->s[k].from && o <= b->s[k].to) break;
			if (k < 2) continue;
			printf("%08x %08x\n", b->base + o, p[((b->base & 0xfff) + o) / 4]);
		}
		fflush(stdout);
	}
	return 0;
}
