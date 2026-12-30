/* PICO-8 core of RetroPod, around FAKE-08's machine. GPL-2.0-or-later */
#ifndef PICO8_H
#define PICO8_H
#include <cstddef>
#include <cstdint>
class Audio;
void sound_reset();
void sound_make(Audio *a, int16_t *out, int n);
size_t sound_state(void *to, const void *from);	/* returns the size; either may be 0 */
extern int pico8_skip;	/* the device is late: leave out drawing this frame */
#endif
