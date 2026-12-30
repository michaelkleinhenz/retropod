#ifndef STRETCH_H
#define STRETCH_H
#include <stdbool.h>
#include <stdint.h>
/* Enlarging RGB565 pictures, the part of the work that comes with every frame of every game.
 * Horizontally: pixel i of n is made of the source pixels pos[i] and pos[i] + 1, the second one with a
 * weight of w[i] quarters. Prepared once for each size. */
void stretch_prepare(const uint16_t *pos, const uint8_t *w, int n);
void stretch_line(const uint16_t *s, uint16_t *d);	/* d on a word boundary */
/* Vertically: n pixels of two lines, the second with w quarters, 1 to 3 */
void stretch_mix(uint16_t *d, const uint16_t *a, const uint16_t *b, int n, int w);
#endif
