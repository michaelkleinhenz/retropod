/* The sound processor: DrZ80, with a table of what is behind every KB of its address space. GPL-2.0-or-later */
#include <string.h>
#include "neo.h"
#include "memory.h"
#include "emu.h"
#include "drz80.h"

extern unsigned char DrZ80_ARM[], DrARM_Z80[];
static struct DrZ80 cpu;
static uintptr_t rd[64], wr[64];	/* half of (memory - address); the top bit marks a function */
static uint8_t waste[0x400];
static int ahead;			/* cycles run early, for a sound command */

static void map(uintptr_t *t, unsigned start, unsigned size, uint8_t *p)
{
	for (unsigned a = start; a < start + size; a += 0x400) t[a >> 10] = ((uintptr_t)p - start) >> 1;
}
static uint8_t *rom(unsigned offset)
{
	ROM_REGION *r = &memory.rom.cpu_z80;
	return r->p + (offset < r->size ? offset : offset % r->size);
}

static void bank(int n, unsigned page)
{
	static const struct { unsigned at, size, mask; } window[4] = { { 0x8000, 0x4000, 0x0f }, { 0xc000, 0x2000, 0x1f }, { 0xe000, 0x1000, 0x3f }, { 0xf000, 0x0800, 0x7f } };
	map(rd, window[n].at, window[n].size, rom((page & window[n].mask) * window[n].size));
}
void cpu_z80_switchbank(Uint8 n, Uint16 port) { if (n < 4) { z80_bank[n] = port; bank(n, port >> 8); } }

static unsigned rebase_pc(unsigned short pc) { (void)pc; cpu.Z80PC_BASE = rd[0] << 1; return cpu.Z80PC_BASE; }
static void acknowledged(void) {}	/* the sound chip holds its interrupt until the program clears it */
static unsigned char in(unsigned short port) { return z80_port_read(port); }
static void out(unsigned short port, unsigned char v) { z80_port_write(port, v); }

static void base(unsigned pc, unsigned sp)
{
	cpu.Z80PC_BASE = rd[pc >> 10 & 63] << 1;
	cpu.Z80PC = cpu.Z80PC_BASE + pc;
	cpu.Z80SP_BASE = 0; cpu.Z80SP = sp;
}

void cpu_z80_init(void)
{
	memset(&cpu, 0, sizeof(cpu));
	map(rd, 0, 0x8000, rom(0));
	for (int i = 0; i < 4; i++) cpu_z80_switchbank(i, (const uint16_t[]){ 0x0200, 0x0600, 0x0e00, 0x1e00 }[i]);
	map(rd, 0xf800, 0x800, memory.z80_ram);
	for (int i = 0; i < 64; i++) map(wr, i << 10, 0x400, waste);
	map(wr, 0xf800, 0x800, memory.z80_ram);
	cpu.z80_read8 = (void *)rd; cpu.z80_write8 = (void *)wr;
	cpu.z80_rebasePC = rebase_pc; cpu.z80_irq_callback = acknowledged;
	cpu.z80_in = in; cpu.z80_out = out;
	cpu.z80irqvector = 0xff0000;
	base(0, 0xffff);
	ahead = 0;
}

void cpu_z80_run(int cycles)
{
	ahead += cycles - DrZ80Run(&cpu, cycles);
}
/* The share of one line of the picture */
void cpuz80_line(int cycles)
{
	if (ahead >= cycles) { ahead -= cycles; return; }
	cycles -= ahead;
	ahead = 0;
	ahead = -DrZ80Run(&cpu, cycles);
}
void cpu_z80_nmi(void) { cpu.Z80IF |= 8; }
void cpu_z80_raise_irq(int l) { (void)l; cpu.Z80_IRQ = 1; }
void cpu_z80_lower_irq(void) { cpu.Z80_IRQ = 0; }

void cpuz80_state(cursor_t *c, int mode)
{
	uint16_t pc = cpu.Z80PC - cpu.Z80PC_BASE, sp = cpu.Z80SP - cpu.Z80SP_BASE;
	STATE(z80_bank); STATE(memory.z80_ram); STATE(pc); STATE(sp);
	STATE(cpu.Z80A); STATE(cpu.Z80F); STATE(cpu.Z80BC); STATE(cpu.Z80DE); STATE(cpu.Z80HL);
	STATE(cpu.Z80IX); STATE(cpu.Z80IY); STATE(cpu.Z80I);
	STATE(cpu.Z80A2); STATE(cpu.Z80F2); STATE(cpu.Z80BC2); STATE(cpu.Z80DE2); STATE(cpu.Z80HL2);
	STATE(cpu.Z80_IRQ); STATE(cpu.Z80IF); STATE(cpu.Z80IM); STATE(cpu.spare); STATE(ahead);
	if (mode == STREAD) { for (int i = 0; i < 4; i++) bank(i, z80_bank[i] >> 8); base(pc, sp); }
}
