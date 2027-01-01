#ifndef AUDIO_H
#define AUDIO_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
bool audio_open(double source_rate);
void audio_close(void);
void audio_volume(int level);	/* 0..10 */
void audio_push(const int16_t *stereo, size_t frames);
int audio_fill(void);		/* percent of the buffer in use, -1 without sound */
void audio_follow(double ratio);	/* plays faster by this much, to stay with the display */
void audio_pause(void);
int audio_gaps(void);		/* how often the sound has run dry since the last call */
void audio_wake(void);		/* once after switching on */
#endif
