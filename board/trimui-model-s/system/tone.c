/* tone FREQUENCY MILLISECONDS: square-ish tone on card 0. GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <tinyalsa/pcm.h>

int main(int argc, char **argv)
{
	struct pcm_config c = { .channels = 2, .rate = 48000, .period_size = 1024,
		.period_count = 4, .format = PCM_FORMAT_S16_LE };
	int freq = argc > 1 ? atoi(argv[1]) : 440, ms = argc > 2 ? atoi(argv[2]) : 1000;
	short buf[2048];
	unsigned phase = 0, step = (unsigned)((unsigned long long)freq * 4294967296ull / 48000);
	struct pcm *pcm = pcm_open(0, 0, PCM_OUT, &c);

	if (!pcm || !pcm_is_ready(pcm)) { fprintf(stderr, "tone: %s\n", pcm ? pcm_get_error(pcm) : "open"); return 1; }
	for (int n = 48 * ms; n > 0; n -= 1024) {
		for (int i = 0; i < 1024; i++, phase += step) {
			int tri = (int)(phase >> 16) - 32768;	/* triangle, a quarter of full scale */
			tri = (tri < 0 ? -tri : tri) - 16384;
			buf[2 * i] = buf[2 * i + 1] = tri / 2;
		}
		if (pcm_writei(pcm, buf, 1024) < 0) { fprintf(stderr, "tone: %s\n", pcm_get_error(pcm)); return 1; }
	}
	/* Push the last periods out with silence before closing */
	for (int i = 0; i < 2048; i++) buf[i] = 0;
	for (int i = 0; i < 4; i++) pcm_writei(pcm, buf, 1024);
	pcm_close(pcm);
	return 0;
}
