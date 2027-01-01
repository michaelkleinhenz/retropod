/* Snapshots of the running game. GPL-2.0-or-later */
#define _FILE_OFFSET_BITS 64
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>
#include "resume.h"
#include "ui.h"

static const char *const name[2] = { "resume.a", "resume.b" };

static uint32_t sum_of(const void *data, size_t n)
{
	const uint8_t *b = data; const uint32_t *w = data;	/* aligned in all uses */
	uint32_t a = 1, c = 0;
	for (size_t i = 0; i < n / 4; i++) { a += w[i]; c = (c << 5 | c >> 27) + a; }
	for (size_t i = n & ~(size_t)3; i < n; i++) { a += b[i]; c = (c << 5 | c >> 27) + a; }
	return c ^ a;
}

/* as if head_sum was 0 */
static uint32_t sum_of_head(const snap_t *h)
{
	static snap_t t;
	t = *h; t.head_sum = 0;
	return sum_of(&t, sizeof(t));
}

static bool head_ok(const snap_t *h) { return !memcmp(h->magic, "RPR1", 4) && h->head_sum == sum_of_head(h) && h->stored <= h->size && !h->rom[sizeof(h->rom) - 1]; }

/* All of it or nothing */
static bool moved(ssize_t (*f)(int, void *, size_t), int fd, void *p, size_t n)
{
	while (n) { ssize_t k = f(fd, p, n); if (k <= 0) return false; p = (char *)p + k; n -= k; }
	return true;
}
static ssize_t put(int fd, void *p, size_t n) { return write(fd, p, n); }

bool resume_read(const char *dir, snap_t *head, void **state)
{
	static snap_t h[2]; int fd[2]; bool ok[2], found = false;
	char path[600];
	for (int i = 0; i < 2; i++) {
		snprintf(path, sizeof(path), "%s/.retropod/%s", dir, name[i]);
		fd[i] = open(path, O_RDONLY | O_CLOEXEC);
		ok[i] = fd[i] >= 0 && moved(read, fd[i], &h[i], sizeof(h[i])) && head_ok(&h[i]);
	}
	for (int turn = 0; turn < 2 && !found; turn++) {
		int i = ok[0] && (!ok[1] || (int32_t)(h[0].number - h[1].number) > 0) ? 0 : 1;
		if (!ok[i]) break;
		ok[i] = false;		/* if its state is damaged, the other one is next */
		if (!*h[i].rom) break;	/* ended properly */
		char *d = calloc(1, h[i].size + 4);
		if (d && moved(read, fd[i], d, h[i].stored) && sum_of(d, h[i].stored) == h[i].sum) {
			*head = h[i]; found = true;
			if (state) { *state = d; d = 0; }
		}
		free(d);
	}
	for (int i = 0; i < 2; i++) if (fd[i] >= 0) close(fd[i]);
	return found;
}

/* ---------------------------------------------------------------- writing */
static int file[2] = { -1, -1 }, turn;
static snap_t snap; static char *buffer; static size_t length;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER, done = PTHREAD_COND_INITIALIZER;
static bool full, thread;

static bool write_slot(void)
{
	size_t n = length;
	int fd = file[turn];
	if (fd < 0) return false;
	while (n >= 4 && !*(uint32_t *)(buffer + ((n - 4) & ~(size_t)3))) n = (n - 4) & ~(size_t)3;
	snap.size = length; snap.stored = *snap.rom ? n : 0; snap.sum = sum_of(buffer, snap.stored);
	snap.head_sum = 0; snap.head_sum = sum_of(&snap, sizeof(snap));
	/* State first. Until the head follows, the old head does not match it any more, and the other file counts. */
	bool ok = lseek(fd, sizeof(snap), SEEK_SET) >= 0 && moved(put, fd, buffer, snap.stored) && !fdatasync(fd) &&
		  !lseek(fd, 0, SEEK_SET) && moved(put, fd, &snap, sizeof(snap)) && !fdatasync(fd);
	if (ok) { turn = !turn; snap.number++; }
	return ok;
}

static void *writer(void *arg)
{
	static bool told;
	(void)arg;
	setpriority(PRIO_PROCESS, 0, 10);	/* on Linux this thread only: the game goes first */
	pthread_mutex_lock(&lock);
	for (;;) {
		while (!full) pthread_cond_wait(&wake, &lock);
		pthread_mutex_unlock(&lock);
		if (!write_slot() && !told) { fprintf(stderr, "snapshot could not be written\n"); told = true; }
		pthread_mutex_lock(&lock);
		full = false;
		pthread_cond_signal(&done);
	}
	return 0;
}

void resume_start(const char *dir, const char *rom, size_t size)
{
	char path[600]; static snap_t old;
	uint32_t number = 0; bool have = false;
	if (!size || strlen(rom) >= sizeof(snap.rom)) return;
	for (int i = 0; i < 2; i++) {	/* go on counting, and overwrite the older one first */
		snprintf(path, sizeof(path), "%s/.retropod/%s", dir, name[i]);
		file[i] = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
		if (file[i] < 0 || !moved(read, file[i], &old, sizeof(old)) || !head_ok(&old)) continue;
		if (!have || (int32_t)(old.number - number) > 0) { number = old.number; turn = !i; have = true; }
	}
	buffer = calloc(1, size + 4);
	if (!buffer) return;
	length = size;
	memcpy(snap.magic, "RPR1", 4); snap.number = number + 1;
	snprintf(snap.rom, sizeof(snap.rom), "%s", rom);
	thread = run_aside(writer, 0);
}

snap_t *resume_next(void **state)
{
	if (!thread) return 0;
	pthread_mutex_lock(&lock); bool busy = full; pthread_mutex_unlock(&lock);
	*state = buffer;
	return busy ? 0 : &snap;
}

void resume_write(void)
{
	pthread_mutex_lock(&lock);
	full = true;
	pthread_cond_signal(&wake);
	pthread_mutex_unlock(&lock);
}

void resume_wait(void)
{
	if (!thread) return;
	pthread_mutex_lock(&lock);
	while (full) pthread_cond_wait(&done, &lock);
	pthread_mutex_unlock(&lock);
}

void resume_end(void)
{
	if (!thread) return;
	pthread_mutex_lock(&lock);
	while (full) pthread_cond_wait(&done, &lock);
	*snap.rom = 0;
	write_slot();
	thread = false;
	pthread_mutex_unlock(&lock);
}
