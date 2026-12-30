/* Sound output with a small rate correction that keeps the buffer half full. GPL-2.0-or-later */
#include "audio.h"
#ifdef HOST
bool audio_open(double r) { (void)r; return false; }
void audio_close(void) {}
void audio_volume(int l) { (void)l; }
void audio_push(const int16_t *s, size_t n) { (void)s; (void)n; }
int audio_fill(void) { return -1; }
void audio_pause(void) {}
#else
#include <stdio.h>
#include <tinyalsa/mixer.h>
#include <tinyalsa/pcm.h>

#define RATE 48000
#define PERIOD 512
#define PERIODS 8
static struct pcm *pcm;
static uint32_t step, pos;	/* 16.16 source frames per output frame */
static double base_rate;
static int16_t last[2];

static void set_ctl(struct mixer *m, const char *name, int value)
{
	struct mixer_ctl *c = mixer_get_ctl_by_name(m, name);
	for (unsigned i = 0; c && i < mixer_ctl_get_num_values(c); i++) mixer_ctl_set_value(c, i, value);
}

void audio_volume(int level)
{
	/* Headphone amplifier steps are 1 dB: 0 is mute, 63 is full */
	struct mixer *m = mixer_open(0);
	if (!m) return;
	set_ctl(m, "DAC Playback Volume", 63);
	set_ctl(m, "Headphone Source Playback Route", 0);
	set_ctl(m, "Headphone Playback Volume", level ? 23 + level * 4 : 0);
	set_ctl(m, "Headphone Playback Switch", level > 0);
	mixer_close(m);
}

bool audio_open(double source_rate)
{
	struct pcm_config c = { .channels = 2, .rate = RATE, .period_size = PERIOD, .period_count = PERIODS,
		.format = PCM_FORMAT_S16_LE, .start_threshold = PERIOD * PERIODS / 2 };
	pcm = pcm_open(0, 0, PCM_OUT, &c);
	if (!pcm || !pcm_is_ready(pcm)) {
		fprintf(stderr, "sound: %s\n", pcm ? pcm_get_error(pcm) : "no device");
		if (pcm) pcm_close(pcm);
		pcm = 0;
		return false;
	}
	base_rate = source_rate;
	return true;
}

int audio_fill(void)
{
	if (!pcm) return -1;
	long queued = pcm_get_delay(pcm);	/* fails after an underrun */
	return queued < 0 ? 0 : queued * 100 / (PERIOD * PERIODS);
}

void audio_push(const int16_t *s, size_t frames)
{
	static int16_t out[2048];
	size_t n = 0;
	if (!pcm || !frames) return;
	/* Up to 0.5 % faster or slower, inaudible, to follow the display */
	double corr = 1.0 + (audio_fill() - 50) / 50.0 * 0.005;
	step = (uint32_t)(base_rate * corr / RATE * 65536);
	for (;;) {
		uint32_t i = pos >> 16, f = (pos & 0xffff) >> 2;
		if (i >= frames) break;
		const int16_t *b = s + i * 2, *a = i ? b - 2 : last;
		out[n++] = a[0] + ((b[0] - a[0]) * (int)f >> 14);
		out[n++] = a[1] + ((b[1] - a[1]) * (int)f >> 14);
		pos += step;
		if (n == 2048) { pcm_writei(pcm, out, n / 2); n = 0; }
	}
	pos -= frames << 16;
	last[0] = s[frames * 2 - 2]; last[1] = s[frames * 2 - 1];
	if (n) pcm_writei(pcm, out, n / 2);
}

void audio_pause(void) { if (pcm) { pcm_stop(pcm); pcm_prepare(pcm); } }
void audio_close(void) { if (pcm) pcm_close(pcm); pcm = 0; }
#endif
