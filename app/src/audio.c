/* Sound output with a small rate correction that keeps the buffer half full. GPL-2.0-or-later */
#include "audio.h"
#include "board.h"
#ifdef HOST
bool audio_open(double r) { (void)r; return false; }
void audio_close(void) {}
void audio_volume(int l) { (void)l; }
void audio_push(const int16_t *s, size_t n) { (void)s; (void)n; }
int audio_fill(void) { return -1; }
void audio_pause(void) {}
int audio_gaps(void) { return 0; }
void audio_wake(void) {}
void audio_follow(double r) { (void)r; }
#else
#include <stdio.h>
#include <unistd.h>
#include <tinyalsa/mixer.h>
#include <tinyalsa/pcm.h>

#define RATE 48000
#define PERIOD 512
#define PERIODS 8
static struct pcm *pcm;
static uint32_t step, pos;	/* 16.16 source frames per output frame */
static double base_rate, follow = 1;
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
#ifdef BOARD_RG_SP
	/* The line output feeds the amplifier and the headphones, in steps of 1.5 dB. A switch on the board chooses between them. */
	set_ctl(m, "DAC Playback Volume", 63);
	set_ctl(m, "DAC Playback Switch", level > 0);
	set_ctl(m, "Line Out Source Playback Route", 0);	/* stereo */
	set_ctl(m, "Line Out Playback Volume", level ? 9 + level * 22 / 10 : 0);
	set_ctl(m, "Line Out Playback Switch", level > 0);
	set_ctl(m, "Speaker Switch", 1);
#else
	set_ctl(m, "DAC Playback Volume", 63);
	set_ctl(m, "Headphone Source Playback Route", 0);
	set_ctl(m, "Headphone Playback Volume", level ? 23 + level * 4 : 0);
	set_ctl(m, "Headphone Playback Switch", level > 0);
#endif
	mixer_close(m);
}

/* A display whose refresh cannot be changed: games run with it, if it is close enough for nobody to hear it */
void audio_follow(double ratio) { follow = ratio > 0.98 && ratio < 1.02 ? ratio : 1; }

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

/* The end of the sound that has been written, and what comes after it */
static int16_t out_last[2];
static int fade;		/* frames until the sound is there in full, after a start or a gap */
static bool resting = true;	/* it has ended on purpose, a gap is nothing to worry about */
static int gaps;
#define FADE 240		/* 5 ms: long enough for no click, too short to be noticed */

static void put(int16_t *out, size_t n)
{
	for (size_t i = 0; i < n && fade; i += 2) {	/* from the level at which the output stood still */
		int k = --fade;
		if (k >= FADE) { out[i] = out_last[0]; out[i + 1] = out_last[1]; continue; }
		out[i] = (out[i] * (FADE - k) + out_last[0] * k) / FADE;
		out[i + 1] = (out[i + 1] * (FADE - k) + out_last[1] * k) / FADE;
		if (!k) break;
	}
	if (n && !fade) { out_last[0] = out[n - 2]; out_last[1] = out[n - 1]; }
	if (pcm_writei(pcm, out, n / 2) < 0) return;	/* it has run dry; the next call starts it again */
}

int audio_fill(void)
{
	if (!pcm) return -1;
	long queued = pcm_get_delay(pcm);	/* fails after an underrun */
	return queued < 0 ? 0 : queued * 100 / (PERIOD * PERIODS);
}
int audio_gaps(void) { int n = gaps; gaps = 0; return n; }

void audio_push(const int16_t *s, size_t frames)
{
	static int16_t out[2048];
	size_t n = 0;
	if (!pcm || !frames) return;
	if (resting || pcm_get_delay(pcm) < 0) { if (!resting) gaps++; fade = FADE; resting = false; }
	/* Up to 0.5 % faster or slower, inaudible, to follow the display */
	double corr = follow + (audio_fill() - 50) / 50.0 * 0.005;
	step = (uint32_t)(base_rate * corr / RATE * 65536);
	for (;;) {
		uint32_t i = pos >> 16, f = (pos & 0xffff) >> 2;
		if (i >= frames) break;
		const int16_t *b = s + i * 2, *a = i ? b - 2 : last;
		out[n++] = a[0] + ((b[0] - a[0]) * (int)f >> 14);
		out[n++] = a[1] + ((b[1] - a[1]) * (int)f >> 14);
		pos += step;
		if (n == 2048) { put(out, n); n = 0; }
	}
	pos -= frames << 16;
	last[0] = s[frames * 2 - 2]; last[1] = s[frames * 2 - 1];
	if (n) put(out, n);
}

/* Lets the sound die away. The rest of the buffer still plays, and then there is silence. */
void audio_pause(void)
{
	static int16_t out[2 * (FADE + PERIOD)];
	if (!pcm || resting) return;
	for (int i = 0; i < FADE; i++) {
		out[2 * i] = out_last[0] * (FADE - 1 - i) / FADE;
		out[2 * i + 1] = out_last[1] * (FADE - 1 - i) / FADE;
	}
	if (pcm_get_delay(pcm) >= 0) { fade = 0; put(out, 2 * (FADE + PERIOD)); }
	last[0] = last[1] = 0;
	resting = true;
}

void audio_close(void)
{
	if (!pcm) return;
	audio_pause();
	long before = -1;
	for (int i = 0; i < 40; i++) {	/* until it has been played; one that never started does not get shorter */
		long left = pcm_get_delay(pcm);
		if (left <= 0 || left == before) break;
		before = left;
		usleep(12000);
	}
	pcm_close(pcm);
	pcm = 0;
}

/* The converter goes on with the first sound and stays on, see /init. Doing that once at the start, with
 * silence, spares every game the click; and an amplifier behind a converter that is off picks up noise. */
void audio_wake(void)
{
	static const int16_t silence[2 * 2400];
	if (!audio_open(RATE)) return;
	audio_push(silence, 2400);
	audio_close();
}
#endif
