#ifndef USB_H
#define USB_H
#include <stdbool.h>
bool usb_wants_question(void);	/* a computer has been connected, and nobody has been asked about it yet */
void usb_answered(void);
/* Shows the card to the computer until it is ejected there, then installs an update if one was
 * copied. GAMES is not available meanwhile: nothing may have a file open on it. */
void usb_run(const char *dir);
#endif
