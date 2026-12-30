/* The main processor: Cyclone, and a table of what is behind every 64 KB of its address space.
 * Program memory holds 16-bit words in ARM order. GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>
#include "neo.h"
#include "memory.h"
#include "emu.h"
#include "Cyclone.h"

static struct Cyclone cpu;
static uint8_t *rd[256];	/* what the processor reads directly */
static uint8_t *pcs[256];	/* where it can run code */
static uint16_t nowhere[0x8000];
static unsigned pending;	/* interrupts, one bit per level */

static void map(uint8_t **t, int page, int n, uint8_t *p, size_t size)
{
	for (int i = 0; i < n; i++) t[page + i] = p && ((size_t)i + 1) << 16 <= size ? p + (i << 16) : 0;
}

void cpu68k_map_bank(void)
{
	ROM_REGION *r = &memory.rom.cpu_m68k;
	size_t left = bankaddress < r->size ? r->size - bankaddress : 0;
	map(rd, 0x20, 16, r->p + bankaddress, left);
	map(pcs, 0x20, 16, r->p + bankaddress, left);
	if (memory.bksw_unscramble) rd[0x2f] = 0;	/* protection chip */
}

static unsigned io_read16(unsigned a)
{
	switch (a >> 16) {
	case 0x2f: return memory.bksw_unscramble && bankaddress + 0x100000 <= memory.rom.cpu_m68k.size ? mem68k_fetch_bk_normal_word(a) : 0xffff;
	case 0x30: return mem68k_fetch_ctl1_byte(a) << 8 | mem68k_fetch_ctl1_byte(a + 1);
	case 0x32: return mem68k_fetch_coin_byte(a) << 8 | mem68k_fetch_coin_byte(a + 1);
	case 0x34: return mem68k_fetch_ctl2_byte(a) << 8 | 0xff;
	case 0x38: return mem68k_fetch_ctl3_byte(a) << 8 | 0xff;
	case 0x3c: case 0x3d: return mem68k_fetch_video_word(a);
	case 0x40 ... 0x7f: return mem68k_fetch_pal_word(a & 0x1fff);
	case 0x80 ... 0xbf: return mem68k_fetch_memcrd_word(a);
	case 0xd0: return mem68k_fetch_sram_word(a);
	}
	return 0xffff;
}

unsigned neo_read16(unsigned a)
{
	const uint8_t *p = rd[a >> 16 & 0xff];
	return p ? *(const uint16_t *)(p + (a & 0xfffe)) : io_read16(a & 0xfffffe) & 0xffff;
}
unsigned neo_read8(unsigned a)
{
	const uint8_t *p = rd[a >> 16 & 0xff];
	if (p) return p[(a & 0xffff) ^ 1];
	a &= 0xffffff;
	switch (a >> 16) {	/* reading twice would lose a sound command, or a random number */
	case 0x2f: return memory.bksw_unscramble ? mem68k_fetch_bk_normal_byte(a) : 0xff;
	case 0x32: return mem68k_fetch_coin_byte(a);
	}
	return io_read16(a & 0xfffffe) >> (a & 1 ? 0 : 8) & 0xff;
}
unsigned neo_read32(unsigned a)
{
	const uint8_t *p = rd[a >> 16 & 0xff];
	if (p && (a & 0xffff) < 0xfffd) {
		const uint16_t *w = (const uint16_t *)(p + (a & 0xfffe));
		return w[0] << 16 | w[1];
	}
	unsigned h = neo_read16(a);
	return h << 16 | neo_read16(a + 2);
}

void neo_write16(unsigned a, unsigned short d)
{
	a &= 0xfffffe;
	if (a >> 20 == 1) { *(uint16_t *)(memory.ram + (a & 0xfffe)) = d; return; }
	switch (a >> 16) {
	case 0x20 ... 0x2f: mem68k_store_bk_normal_word(a, d); break;
	case 0x30: memory.watchdog = 0; break;
	case 0x32: mem68k_store_z80_word(a & 0xfffffe, d); break;
	case 0x38: if ((a & 0x70) == 0x50) mem68k_store_pd4990_word(a, d); break;	/* the others are lamps and coin locks */
	case 0x3a: mem68k_store_setting_byte(a | 1, d); break;
	case 0x3c: case 0x3d: mem68k_store_video_word(a, d); break;
	case 0x40 ... 0x7f: mem68k_store_pal_word(a & 0x1fff, d); break;
	case 0x80 ... 0xbf: mem68k_store_memcrd_word(a, d); break;
	case 0xd0: mem68k_store_sram_word(a, d); break;
	}
}
void neo_write8(unsigned a, unsigned char d)
{
	a &= 0xffffff;
	if (a >> 20 == 1) { memory.ram[(a & 0xffff) ^ 1] = d; return; }
	switch (a >> 16) {
	case 0x20 ... 0x2f: mem68k_store_bk_normal_byte(a, d); break;
	case 0x30: if (a & 1) memory.watchdog = 0; break;
	case 0x32: mem68k_store_z80_byte(a, d); break;
	case 0x38: if ((a & 0x71) == 0x51) mem68k_store_pd4990_byte(a, d); break;
	case 0x3a: mem68k_store_setting_byte(a, d); break;
	case 0x3c: case 0x3d: mem68k_store_video_byte(a, d); break;
	case 0x40 ... 0x7f: mem68k_store_pal_byte(a & 0x1fff, d); break;
	case 0x80 ... 0xbf: if (a & 1) mem68k_store_memcrd_byte(a, d); break;
	case 0xd0: mem68k_store_sram_byte(a, d); break;
	}
}
void neo_write32(unsigned a, unsigned d) { neo_write16(a, d >> 16); neo_write16(a + 2, d); }
unsigned neo_fetch8(unsigned a) { return neo_read8(a); }
unsigned neo_fetch16(unsigned a) { return neo_read16(a); }
unsigned neo_fetch32(unsigned a) { return neo_read32(a); }

unsigned neo_checkpc(unsigned pc)
{
	pc = (pc - cpu.membase) & 0xffffff;
	uint8_t *p = pcs[pc >> 16];
	if (!p) { p = (uint8_t *)nowhere; fprintf(stderr, "Neo Geo: the program jumped to %06x\n", pc); }
	cpu.membase = (int)(p - (pc & 0xff0000));
	return cpu.membase + pc;
}

static int acknowledge(int level)
{
	pending &= ~(1u << level);
	cpu.irq = pending & 4 ? 2 : pending & 2 ? 1 : 0;
	return CYCLONE_INT_ACK_AUTOVECTOR;
}

void cpu_68k_init(void)
{
	memset(&cpu, 0, sizeof(cpu));
	for (int i = 0; i < 0x8000; i++) nowhere[i] = 0x60fe;	/* wait here until the watchdog restarts the machine */
	CycloneInit();
	cpu.IrqCallback = acknowledge;
	bankaddress = memory.rom.cpu_m68k.size > 0x100000 ? 0x100000 : 0;
	map(rd, 0, 16, memory.rom.cpu_m68k.p, memory.rom.cpu_m68k.size);
	map(pcs, 0, 16, memory.rom.cpu_m68k.p, memory.rom.cpu_m68k.size);
	for (int i = 0x10; i < 0x20; i++) rd[i] = pcs[i] = memory.ram;
	for (int i = 0xc0; i < 0xd0; i++) rd[i] = pcs[i] = memory.rom.bios_m68k.p + ((size_t)i << 16 & (memory.rom.bios_m68k.size - 1));
	cpu68k_map_bank();
}

void cpu_68k_reset(void)
{
	pending = 0;
	CycloneReset(&cpu);
}

int cpu_68k_run(Uint32 cycles)	/* returns how many it ran too long */
{
	cpu.cycles = cycles;
	CycloneRun(&cpu);
	return -cpu.cycles;
}
void cpu_68k_interrupt(int level) { pending |= 1u << level; if (level > cpu.irq) cpu.irq = level; }
void cpu_68k_bankswitch(Uint32 address) { bankaddress = address; cpu68k_map_bank(); }
Uint32 cpu_68k_getpc(void) { return cpu.pc - cpu.membase; }
int cpu_68k_getcycle(void) { return 0; }

void cpu68k_state(cursor_t *c, int mode)
{
	uint32_t s[32];
	if (mode == STREAD) cpu68k_map_bank();
	else CyclonePack(&cpu, s);
	STATE(s); STATE(pending);
	if (mode == STREAD) CycloneUnpack(&cpu, s);
}
