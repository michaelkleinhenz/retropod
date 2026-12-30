#ifndef SPLASH_H
#define SPLASH_H
#define SPLASH_TIME 2.4f	/* until everything has arrived */
/* One frame of the startup picture, t seconds after its start.
 * out 0..1: flies past the viewer, on top of what is on the screen already. */
void splash_frame(float t, float out, const char *status);
#endif
