/* Included before GnGeo's decryption code: its copies of whole games go to the card */
#include <stdlib.h>
#include "neo.h"
#define malloc big_malloc
#define free big_free
#define exit(x) big_fail()		/* there is no way back from inside, but there is around it */
