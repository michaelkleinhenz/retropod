#ifndef LIBRARY_H
#define LIBRARY_H
#include <stdbool.h>
typedef struct { char *title, *publisher, *year, *description, *logo, *box, *screenshot, *type, *rom; bool favorite; } game_t;
typedef struct { char *type, *aliases[8], *core, *options[24], *buttons; int naliases, noptions; } system_t;
/* Paths in the result are absolute. On failure returns -1 and explains it in error. */
int library_load(const char *dir, game_t **games, char *error, int error_size);
void systems_load(const char *file);	/* call for the card first, then for the built-in list */
const system_t *system_find(const char *type);
#endif
