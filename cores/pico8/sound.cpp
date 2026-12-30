/* Sound for PICO-8 carts without a floating-point unit. FAKE-08 (after zepto8) works out pitch,
 * volume and effects of every note for every single sample. Here that happens every 32 samples,
 * and only the waves themselves are made sample by sample, in whole numbers.
 * GPL-2.0-or-later; waveforms after zepto8 by Sam Hocevar (WTFPL) */
#include <cstdint>
#include <cstring>
static float key_frequency(int key);
#include "Audio.cpp"
#include "pico8.h"

static float key_frequency(int key)
{
	static float table[256];
	if (!table[key & 255]) table[key & 255] = 440.f * std::exp2(((key & 255) - 33.f) / 12.f);
	return table[key & 255];
}

enum { BLOCK = 32, FULL = 16384 };	/* a wave between -1 and 1 is -FULL..FULL */

typedef struct { uint64_t phase; int32_t noise; int32_t gain; } osc_t;	/* phase: 32 bits behind the point; gain: 15 bits */
static struct {
	osc_t now, old;
	z8::synth_param sound, old_sound;
	int32_t fade;			/* 16 bits: share of the old sound */
	int note;			/* changes with every new note */
	int32_t x1, x2, y1, y2, u1, u2, v1, v2;	/* the two dampening filters */
	int16_t echo[1024];
} chan[4];
static unsigned echo_at;
static uint32_t dice = 1;

static inline int32_t iabs(int32_t v) { return v < 0 ? -v : v; }

/* t: position in the wave, 0..65535 */
static inline int32_t tilted(uint32_t t, bool steep)
{
	if (steep) return t < 63897 ? (int32_t)(t * 33608 >> 16) - FULL : (int32_t)((65536 - t) * 20) - FULL;
	return t < 57344 ? (int32_t)(t * 37449 >> 16) - FULL : (int32_t)((65536 - t) * 4) - FULL;
}

/* Adds one wave to `mix`. `gain` goes from g0 to g1, 15 bits */
static void wave(int32_t *mix, int n, uint64_t phase, uint32_t step, int shape, bool buzz, int32_t g0, int32_t g1)
{
	int32_t g = g0 << 8, dg = ((g1 - g0) << 8) / n, v;
#define EACH(expr) for (int i = 0; i < n; i++, phase += step, g += dg) { uint32_t t = (uint32_t)phase >> 16; expr; mix[i] += v * (g >> 8) >> 14; }
	switch (shape) {
	case z8::synth::INST_TRIANGLE:
		if (buzz) EACH(v = ((FULL - iabs((int32_t)t - 32768)) * 3 + tilted(t, false)) >> 3)
		else EACH(v = (FULL - iabs((int32_t)t - 32768)) >> 1)
		break;
	case z8::synth::INST_TILTED_SAW:
		EACH(v = tilted(t, buzz) >> 1)
		break;
	case z8::synth::INST_SAW:
		if (buzz) EACH(v = (int16_t)t >> 2; v = v * 13599 >> 14; uint32_t u = (uint32_t)(phase >> 17) & 0xffff; if (u > 16384 && u < 49152) v -= 1393; v = v * 10699 >> 14)
		else EACH(v = ((int16_t)t >> 2) * 10699 >> 14)
		break;
	case z8::synth::INST_SQUARE: case z8::synth::INST_PULSE: {
		const uint32_t high = shape == z8::synth::INST_SQUARE ? (buzz ? 26214 : 32768) : (buzz ? 16712 : 20709);
		EACH(v = t < high ? FULL / 4 : -FULL / 4)
		break;
	}
	case z8::synth::INST_ORGAN:
		EACH(v = t < 32768 ? 3 * FULL - iabs(6 * (int32_t)t - 6 * FULL) : FULL - iabs(4 * (int32_t)t - 12 * FULL);
			if (buzz) { if (t < 32768) v = 2 * v + 3 * FULL; v = t < 32768 && v > -30720 ? v / 5 - FULL : v + FULL / 2; }
			v = v * 7282 >> 16)
		break;
	case z8::synth::INST_PHASER: {
		uint64_t other = phase - phase / 110;
		const uint32_t slower = step - step / 110;
		EACH(uint32_t s = (uint32_t)other >> 16; other += slower;
			v = 2 * FULL - iabs(2 * (int32_t)t - 4 * FULL) + FULL - iabs((int32_t)s - 2 * FULL);
			if (buzz) { v += FULL / 4 - iabs((int32_t)((2 * t + 32768) & 0xffff) - 32768) / 4; v += FULL / 8 - iabs((int32_t)(4 * t & 0xffff) - 32768) / 8; }
			v = v * 10923 >> 16)
		break;
	}
	}
#undef EACH
}

static void noise(int32_t *mix, int n, osc_t *o, uint32_t step, const z8::synth_param &p, int32_t g0, int32_t g1)
{
	const uint32_t scale = (uint32_t)((uint64_t)step * 580578 >> 32);	/* 8.858923 per turn, 16 bits */
	const int32_t keep = (int32_t)(0xffffffffu / (65536 + scale)), fresh = 65536 - keep;
	const int32_t f = 256 - p.key * 256 / 63, loud = 384 + (384 * f * f >> 16);
	const bool rough = p.filters & 2;
	int32_t g = g0 << 8, dg = ((g1 - g0) << 8) / n;
	uint64_t phase = o->phase;
	for (int i = 0; i < n; i++, phase += step, g += dg) {
		dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5;
		o->noise += (int32_t)(((int64_t)(((int32_t)dice >> 17) - o->noise) * fresh) >> 16);
		int32_t v = o->noise * loud >> 8;
		if (rough) v = v * ((int16_t)((uint32_t)phase >> 16) >> 1) >> 14;
		mix[i] += v * (g >> 8) >> 14;
	}
}

static void play(int32_t *mix, int n, osc_t *o, const z8::synth_param &p, float rate, int32_t gain, bool jump)
{
	using s = z8::synth;
	const uint32_t step = (uint32_t)(p.freq * rate * (4294967296.f / 22050.f));
	const int32_t g0 = jump ? gain : o->gain;
	if (g0 || gain) {
		if (p.instrument == s::INST_NOISE) noise(mix, n, o, step, p, g0, gain);
		else {
			const bool buzz = p.filters & 4;
			wave(mix, n, o->phase, step, p.instrument, buzz, g0, gain);
			if (int detune = p.filters / 8 % 3) {	/* a second wave, a little off */
				uint32_t f = detune == 1 ? 65865 : 131731;	/* 200/199 and 400/199, 16 bits */
				int shape = p.instrument;
				if (shape == s::INST_TRIANGLE) f = detune == 1 ? 49152 : 98304;
				else if (shape == s::INST_ORGAN) { if (detune == 2) { f = 263461; shape = s::INST_TRIANGLE; } }
				else if (shape == s::INST_PHASER && detune == 1) f = 64225;
				wave(mix, n, (o->phase >> 16) * f, (uint32_t)((uint64_t)step * f >> 16), shape, buzz, g0 / 2, gain / 2);
			}
		}
	}
	o->phase = (o->phase + (uint64_t)step * n) & 0xfffffffffffull;	/* 4096 turns */
	o->gain = gain;
}

/* High shelf filters as in FAKE-08, 12 bits */
static int32_t shelf(const int32_t *c, int32_t in, int32_t *x1, int32_t *x2, int32_t *y1, int32_t *y2)
{
	int32_t out = (int32_t)(((int64_t)c[0] * in + (int64_t)c[1] * *x1 + (int64_t)c[2] * *x2 - (int64_t)c[3] * *y1 - (int64_t)c[4] * *y2) >> 16);
	*x2 = *x1; *x1 = in; *y2 = *y1; *y1 = out;
	return out;
}

void sound_reset() { memset((void *)chan, 0, sizeof(chan)); }
size_t sound_state(void *to, const void *from)
{
	if (to) memcpy(to, chan, sizeof(chan));
	if (from) memcpy((void *)chan, from, sizeof(chan));
	return sizeof(chan);
}

static void block(Audio *a, int16_t *out, int n)
{
	PicoRam *m = a->_memory;
	audioState_t &st = a->_audioState;
	musicChannel &music = st._musicChannel;
	static int32_t damp[2][5];
	int32_t sum[BLOCK] = { 0 };
	const bool pause = m->drawState.soundPauseState == 1;

	if (!damp[0][0]) for (int k = 0; k < 2; k++) {
		z8::filter f(z8::filter::type::highshelf, k ? 1000.f : 2400.f, 1.f, k ? -12.f : -6.f);
		const float c[5] = { f.c1, f.c2, f.c3, f.c4, f.c5 };
		for (int i = 0; i < 5; i++) damp[k][i] = (int32_t)(c[i] * 65536.f);
	}
	for (int c = 0; c < 4; c++) {
		auto &v = chan[c];
		sfxChannel &s = st._sfxChannels[c];
		const float rate = m->hwState.half_rate & (1 << c) ? 0.5f : 1.f;
		const double time = rate * n / 22050.0;

		if (c == 0 && music.pattern != -1 && !pause) {	/* the first channel moves the music on */
			music.offset += 22050.0 / 183.0 * time;
			if (music.fade_volume_step != 0) music.fade_volume = std::clamp(music.fade_volume + (float)(music.fade_volume_step * time), 0.f, 1.f);
			if (music.fade_volume_step < 0 && music.fade_volume <= 0) a->set_music_pattern(-1);
			else if (music.offset >= music.length) {
				int16_t next = music.pattern + 1, count = music.count + 1;
				if (m->songs[music.pattern].getStop()) next = count = -1;
				else if (m->songs[music.pattern].getLoop()) while (--next > 0 && !m->songs[next].getStart()) {}
				const double over = music.offset - music.length;
				music.count = count;
				a->set_music_pattern(next);
				if (next >= 0 && next < 64) music.offset = over;	/* keep time over many patterns */
			}
		}
		if (s.main_sfx.sfx == -1 && s.sfx_music != -1 && !pause) {	/* the music comes back after a sound effect */
			struct sfx const &d = m->sfx[s.sfx_music & 63];
			double at = music.offset / std::max(1, (int)d.speed);
			const float loop = (float)(d.loopRangeEnd - d.loopRangeStart);
			bool want = true;
			if (loop > 0 && s.can_loop) { if (at > d.loopRangeStart) at = std::fmod(at - d.loopRangeStart, loop) + d.loopRangeStart; }
			else want = at <= 32;
			if (want) a->launch_sfx(s.sfx_music & 63, c, (float)at, 0, true);
			s.sfx_music = -1;
		}

		z8::synth_param p;
		int note = -1;
		if (!pause && s.main_sfx.sfx != -1) {
			const double before = s.main_sfx.offset;
			const bool half = m->hwState.half_rate & (1 << (c + 4));
			note = s.main_sfx.sfx << 16 | (int)before << 8;
			a->update_sfx_state(s.main_sfx, p, 1.f, s.length, s.is_music, s.can_loop, half, time);
			bool restart = p.instrument != s.last_main_instrument || p.key != s.last_main_key;
			s.last_main_instrument = p.instrument; s.last_main_key = p.key;
			if (p.volume > 0 && p.custom) {
				if (s.main_sfx.offset < before || (s.custom_sfx.sfx == -1 && (int)before != (int)s.main_sfx.offset)) restart = true;
				if (restart) { s.custom_sfx.sfx = p.instrument; s.custom_sfx.offset = s.custom_sfx.time = 0; }
				const float volume = p.volume, factor = p.freq / key_frequency(24);
				note |= (int)s.custom_sfx.offset;
				if (s.custom_sfx.sfx == -1) p.volume = 0;
				else {
					p.volume = 0;
					a->update_sfx_state(s.custom_sfx, p, factor, 0, false, true, half, time);
					p.is_music = s.is_music;
				}
				p.volume *= volume;
			}
		}
		if (p.volume <= 0) { p.volume = 0; p.freq = 0; }
		int32_t gain = 0;
		if (p.volume > 0) gain = (int32_t)(32768.f * p.volume * (p.is_music ? music.fade_volume * music.volume_music : music.volume_sfx));

		/* A sudden change clicks: blend from the old sound into the new one */
		if (note != v.note) {
			const float d = std::fabs(p.volume - v.sound.volume), f = std::fabs(p.freq - v.sound.freq);
			if (d > 0.1f || f > std::min(p.freq, v.sound.freq) * 0.01f || p.instrument != v.sound.instrument) {
				if (v.fade <= 0) { v.old = v.now; v.old_sound = v.sound; }
				v.fade = 65536;
				v.now.phase &= 0xffffffff;
				v.now.gain = gain;
			}
			v.note = note;
		}
		v.sound = p;

		int32_t mix[BLOCK] = { 0 };
		play(mix, n, &v.now, p, rate, gain, false);
		uint8_t reverb = p.filters / 24 % 3, dampen = p.filters / 72 % 3;
		if (v.fade > 0) {
			int32_t old[BLOCK] = { 0 };
			play(old, n, &v.old, v.old_sound, rate, v.old.gain, false);
			for (int i = 0; i < n && v.fade > 0; i++, v.fade -= rate < 1 ? 193 : 386) mix[i] += (int32_t)((int64_t)(old[i] - mix[i]) * v.fade >> 16);
			if (!reverb) reverb = v.old_sound.filters / 24 % 3;
			if (!dampen) dampen = v.old_sound.filters / 72 % 3;
		}
		const bool near = reverb == 1 || m->hwState.reverb & (1 << (c + 4)), far = reverb == 2 || m->hwState.reverb & (1 << c);
		const bool soft = dampen == 1 || m->hwState.lowpass & (1 << (c + 4)), dull = dampen == 2 || m->hwState.lowpass & (1 << c);
		const bool rough = m->hwState.distort & (0x11 << c);
		for (int i = 0; i < n; i++) {
			int32_t x = mix[i];
			const unsigned e = echo_at + i;
			if (near) x += v.echo[(e - 366) & 1023] >> 1;
			if (far) x += v.echo[(e - 732) & 1023] >> 1;
			x = std::clamp(x, -32440, 32440);
			v.echo[e & 1023] = x;
			if (soft) x = shelf(damp[0], x, &v.x1, &v.x2, &v.y1, &v.y2);
			if (dull) x = shelf(damp[1], x, &v.u1, &v.u2, &v.v1, &v.v2);
			if (rough) x = m->hwState.distort & (1 << c) ? x / 0x1000 * 0x1249 : (x - (x < 0 ? 0x1000 : 0)) / 0x1000 * 0x1249;
			sum[i] += x;
		}
	}
	echo_at += n;
	for (int i = 0; i < n; i++) out[2 * i] = out[2 * i + 1] = std::clamp(sum[i], -32767, 32767);
}

void sound_make(Audio *a, int16_t *out, int n)	/* pairs of samples, both the same */
{
	if (a->_paused) { memset(out, 0, n * 4); return; }
	while (n > 0) { const int k = n < BLOCK ? n : BLOCK; block(a, out, k); out += 2 * k; n -= k; }
}
