/* What the YM2610 sound chip needs around it: its two timers and the ports. GPL-2.0-or-later */
#include <string.h>
#include "neo.h"
#include "memory.h"
#include "emu.h"
#include "timer.h"
#include "ym2610/2610intf.h"
#include "ym2610/ym2610.h"

static uint32_t clock_now;		/* in cycles of the 4 MHz sound processor; runs over after 18 minutes */
static struct { uint32_t due; bool on; } timers[2];

double timer_get_time(void) { return clock_now * (1 / 4e6); }

static void timer_handler(int n, int count, double step)
{
	if (!count) timers[n].on = false;
	else if (!timers[n].on) { timers[n].due = clock_now + (uint32_t)(count * step * 4e6); timers[n].on = true; }
}

void sound_advance(unsigned cycles)
{
	clock_now += cycles;
	for (int i = 0; i < 2; i++)
		if (timers[i].on && (int32_t)(clock_now - timers[i].due) >= 0) { timers[i].on = false; YM2610TimerOver(i); }
}

void sound_reset(void)
{
	GAME_ROMS *r = &memory.rom;
	timers[0].on = timers[1].on = false;
	YM2610Init(8000000, conf.sample_rate, r->adpcma.p, r->adpcma.size, r->adpcmb.p, r->adpcmb.size, timer_handler, neogeo_sound_irq);
}

Uint32 YM2610_status_port_A_r(Uint32 offset) { (void)offset; return YM2610Read(0); }
Uint32 YM2610_status_port_B_r(Uint32 offset) { (void)offset; return YM2610Read(2); }
Uint32 YM2610_read_port_r(Uint32 offset) { (void)offset; return YM2610Read(1); }
void YM2610_control_port_A_w(Uint32 offset, Uint32 data) { (void)offset; YM2610Write(0, data); }
void YM2610_control_port_B_w(Uint32 offset, Uint32 data) { (void)offset; YM2610Write(2, data); }
void YM2610_data_port_A_w(Uint32 offset, Uint32 data) { (void)offset; YM2610Write(1, data); }
void YM2610_data_port_B_w(Uint32 offset, Uint32 data) { (void)offset; YM2610Write(3, data); }

void ym2610_mkstate(cursor_t *c, int mode);
void sound_state(cursor_t *c, int mode)
{
	STATE(clock_now); STATE(timers);
	STATE(sound_code); STATE(pending_command); STATE(result_code);
	ym2610_mkstate(c, mode);
	STATE(timers);	/* loading writes to the chip's registers, and that starts timers */
}
