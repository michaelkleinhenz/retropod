/* Marked games. GPL-2.0-or-later */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "favorites.h"
#include "ui.h"

static char **keys; static int nkeys;	/* also those whose game is not in the list right now */
static char path[600];
static const char *dir;
static pthread_mutex_t text_lock = PTHREAD_MUTEX_INITIALIZER, write_lock = PTHREAD_MUTEX_INITIALIZER;
static char *pending;			/* waits to be written */
static bool settings_wait;

/* The game file as it stands in games.yaml, so the mark survives a new title or order */
static const char *key_of(const game_t *g)
{
	size_t n = strlen(dir);
	if (!*g->rom) return g->title;
	return !strncmp(g->rom, dir, n) && g->rom[n] == '/' ? g->rom + n + 1 : g->rom;
}

static int find(const char *key)
{
	for (int i = 0; i < nkeys; i++) if (!strcmp(keys[i], key)) return i;
	return -1;
}
static void add(const char *key) { keys = realloc(keys, (nkeys + 1) * sizeof(*keys)); keys[nkeys++] = strdup(key); }

void favorites_load(const char *games_dir, game_t *games, int count)
{
	dir = games_dir;
	snprintf(path, sizeof(path), "%s/.retropod/favorites.txt", dir);
	while (nkeys) free(keys[--nkeys]);
	char *d = read_file(path, 0);
	for (char *s = d; s && *s;) {
		size_t n = strcspn(s, "\r\n");
		char end = s[n];
		s[n] = 0;
		if (*s && find(s) < 0) add(s);
		s += n + (end != 0);
	}
	free(d);
	for (int i = 0; i < count; i++) games[i].favorite = find(key_of(&games[i])) >= 0;
}

static void *writer(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&write_lock);
	pthread_mutex_lock(&text_lock);
	char *t = pending; bool s = settings_wait;
	pending = 0; settings_wait = false;
	pthread_mutex_unlock(&text_lock);
	if (t && !write_file(path, t, strlen(t))) fprintf(stderr, "favorites could not be saved\n");
	if (s) settings_save();
	free(t);
	pthread_mutex_unlock(&write_lock);
	return 0;
}

static void write_soon(void)
{
#ifdef HOST
	writer(0);
#else
	pthread_t t;
	if (pthread_create(&t, 0, writer, 0)) writer(0); else pthread_detach(t);
#endif
}

void favorites_save(void)
{
	size_t n = 1;
	for (int i = 0; i < nkeys; i++) n += strlen(keys[i]) + 1;
	char *t = malloc(n), *p = t;
	if (!t) return;
	for (int i = 0; i < nkeys; i++) p += sprintf(p, "%s\n", keys[i]);
	*p = 0;
	pthread_mutex_lock(&text_lock);
	free(pending); pending = t;
	pthread_mutex_unlock(&text_lock);
	write_soon();
}

void favorites_save_settings(void)
{
	pthread_mutex_lock(&text_lock); settings_wait = true; pthread_mutex_unlock(&text_lock);
	write_soon();
}

void favorites_wait(void) { writer(0); }

void favorites_toggle(game_t *games, int count, int g)
{
	const char *key = key_of(&games[g]);
	int at = find(key);
	if (at < 0) add(key);
	else { free(keys[at]); memmove(keys + at, keys + at + 1, (--nkeys - at) * sizeof(*keys)); }
	for (int i = 0; i < count; i++) if (!strcmp(key_of(&games[i]), key)) games[i].favorite = at < 0;
	favorites_save();
}
