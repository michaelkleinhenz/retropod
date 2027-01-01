/* Keys for volume and for on and off, the lid, the battery, the motor. GPL-2.0-or-later */
#ifndef POWER_H
#define POWER_H
#include <stdbool.h>
#include "ui.h"

/* While this is set the device neither sleeps nor switches off: something is being written, or a
 * computer uses the card. It is set from the start, so that an update can finish. */
extern bool power_hold;
/* Called before sleeping or switching off, to put everything in safety, and after sleeping. May be 0. */
extern void (*power_before)(bool off), (*power_after)(void);

void power_sleep(void);			/* asks for it; it happens in the next input_poll() */
bool power_battery(int *percent, bool *charging);	/* false: there is none */
void power_rumble(int strength);	/* 0..65535 */
/* Draw on top of the picture, if there is something to show */
void battery_draw(int alpha);
bool volume_draw(canvas_t *c);		/* true: has drawn; only writes, so c may be the display itself */
void volume_keep(void);			/* writes a volume that has just been set to the card */

/* For input_poll() */
bool power_event(int type, int code, int value);	/* true: was one of these keys */
bool power_check(void);			/* true: the device has slept */
void power_motor(int fd);
#endif
