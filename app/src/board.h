/* What differs between the devices. GPL-2.0-or-later */
#ifndef BOARD_H
#define BOARD_H

/* Everything on the screen is laid out in units: 240 of them from top to bottom on every device.
 * U pixels make one unit, so letters and boxes have the same size in relation to the screen. */
#if defined(BOARD_RG_SP)		/* Anbernic RG SP: 720x480, four fast processors, 1 GB */
#define SCREEN_W 360
#define U 2
#define FROST 20			/* fields of the frosted glass; both sides of the screen are multiples */
#define GOVERNOR_BUSY "schedutil"	/* fast enough to follow the load on the shelf; a game gets full speed */
#define GOVERNOR_IDLE "schedutil"
#define WITH_KMS			/* display through /dev/dri */
#define WITH_KEYS			/* volume keys, a key for on and off, a lid, a battery */
#define PRINTED_BUTTONS			/* the letters are on the buttons, nothing to learn */
#define MAX_PICTURE 16000000		/* pixels of a picture file that still fits into memory */
#else					/* TrimUI Model S: 320x240, one slow processor, 64 MB */
#define SCREEN_W 320
#define U 1
#define GOVERNOR_BUSY "performance"
#define GOVERNOR_IDLE "ondemand"
#define FROST 16
#define MAX_PICTURE 4000000
#endif
#define SCREEN_H 240

#define PX_W (SCREEN_W * U)
#define PX_H (SCREEN_H * U)
#define MID (SCREEN_W / 2)
#define WIDER (SCREEN_W - 320)		/* room that the first device does not have */
#endif
