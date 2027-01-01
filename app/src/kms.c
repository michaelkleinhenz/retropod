/* The display through the kernel's mode setting interface (/dev/dri), without libdrm. GPL-2.0-or-later
 *
 * Four buffers: one is on the screen, one is on its way there, one may wait behind it, and one is
 * being drawn. The game never waits for the display unless it asks to, and the newest picture wins. */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "ui.h"
#if defined(WITH_KMS) && !defined(HOST)
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>

#define BUFFERS 4
int display_stride;
static int drm = -1;
static uint32_t crtc, connector;
static struct drm_mode_modeinfo mode;
static struct {
	uint32_t fb;
	void *all;		/* what the display shows */
	uint16_t *px;		/* where the picture goes: inside of that, or in ordinary memory */
} buffer[BUFFERS];
static int pitch;		/* bytes */
static bool deep;		/* a display that does not take 16 bits, as in an emulator: the picture is converted */
static int offset_x, offset_y;		/* a larger screen, as in an emulator, shows the picture in its middle */

/* All guarded by the lock */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int front = -1, flying = -1, ready = -1, back;
static unsigned long flips;		/* pictures that have reached the screen or were replaced before */
static bool no_events;			/* the driver cannot flip: set the buffer directly */

static int ctl(unsigned long request, void *arg)
{
	int r;
	do r = ioctl(drm, request, arg); while (r < 0 && (errno == EINTR || errno == EAGAIN));
	return r;
}
#define PTR(p) ((uint64_t)(uintptr_t)(p))

static bool set_mode(int i)
{
	struct drm_mode_crtc c = { .crtc_id = crtc, .fb_id = buffer[i].fb, .set_connectors_ptr = PTR(&connector), .count_connectors = 1, .mode = mode, .mode_valid = 1 };
	return !ctl(DRM_IOCTL_MODE_SETCRTC, &c);
}

static bool submit(int i)		/* with the lock held */
{
	struct drm_mode_crtc_page_flip f = { .crtc_id = crtc, .fb_id = buffer[i].fb, .flags = DRM_MODE_PAGE_FLIP_EVENT };
	if (!no_events && !ctl(DRM_IOCTL_MODE_PAGE_FLIP, &f)) { flying = i; return true; }
	/* Nobody tells when it is done; the picture is there with the next refresh */
	if (!set_mode(i)) return false;
	front = i;
	return true;
}

static void *events(void *arg)
{
	char b[1024];
	(void)arg;
	for (;;) {
		ssize_t n = read(drm, b, sizeof(b));
		if (n < 0 && errno != EINTR && errno != EAGAIN) { usleep(100000); continue; }
		for (ssize_t at = 0; at + (ssize_t)sizeof(struct drm_event) <= n;) {
			struct drm_event *e = (struct drm_event *)(b + at);
			if (e->length < sizeof(*e)) break;
			at += e->length;
			if (e->type != DRM_EVENT_FLIP_COMPLETE) continue;
			pthread_mutex_lock(&lock);
			if (flying >= 0) { front = flying; flying = -1; }
			if (ready >= 0) { int i = ready; ready = -1; submit(i); }
			pthread_cond_broadcast(&changed);
			pthread_mutex_unlock(&lock);
		}
	}
	return 0;
}

static bool find_screen(void);

static bool map_buffer(int i, uint32_t handle)
{
	struct drm_mode_map_dumb m = { .handle = handle };
	if (ctl(DRM_IOCTL_MODE_MAP_DUMB, &m)) return false;
	char *p = mmap(0, pitch * mode.vdisplay, PROT_READ | PROT_WRITE, MAP_SHARED, drm, m.offset);
	if (p == MAP_FAILED) return false;
	offset_x = (mode.hdisplay - PX_W) / 2 & ~1; offset_y = (mode.vdisplay - PX_H) / 2;
	buffer[i].all = p;
	if (deep) { buffer[i].px = calloc(PX_H, PX_W * 2); display_stride = PX_W; }
	else { buffer[i].px = (uint16_t *)(p + offset_y * pitch) + offset_x; display_stride = pitch / 2; }
	return buffer[i].px != 0;
}

static bool make_buffer(int i, uint32_t *handle)
{
	struct drm_mode_create_dumb d = { .width = mode.hdisplay, .height = mode.vdisplay, .bpp = deep ? 32 : 16 };
	struct drm_mode_fb_cmd2 f = { .width = mode.hdisplay, .height = mode.vdisplay, .pixel_format = deep ? DRM_FORMAT_XRGB8888 : DRM_FORMAT_RGB565 };
	if (ctl(DRM_IOCTL_MODE_CREATE_DUMB, &d)) return false;
	f.handles[0] = *handle = d.handle; f.pitches[0] = pitch = d.pitch;
	if (ctl(DRM_IOCTL_MODE_ADDFB2, &f)) return false;
	buffer[i].fb = f.fb_id;
	if (!map_buffer(i, d.handle)) return false;
	memset(buffer[i].all, 0, pitch * mode.vdisplay);
	return true;
}

static void convert(int i)
{
	for (int y = 0; y < PX_H; y++) {
		const uint16_t *p = buffer[i].px + y * PX_W;
		uint32_t *d = (uint32_t *)((char *)buffer[i].all + (y + offset_y) * pitch) + offset_x;
		for (int x = 0; x < PX_W; x++) { uint32_t c = p[x]; d[x] = (c & 0xf800) << 8 | (c & 0xe000) << 3 | (c & 0x7e0) << 5 | (c & 0x600) >> 1 | (c & 31) << 3 | (c & 28) >> 2; }
	}
}

/*
 * When the shelf becomes the player, or the other way round, the picture must stay. The kernel switches
 * the screen off as soon as nobody has the card open any more, and the panel needs a third of a second
 * to come back. So the next program gets the open card and the buffers.
 */
#define HEIR "RETROPOD_DISPLAY"

static bool inherit(void)
{
	const char *s = getenv(HEIR);
	uint32_t handle[BUFFERS]; int n = 0, bits;
	struct drm_mode_crtc c = { 0 };
	if (!s || sscanf(s, "%d %d %d%n", &drm, &pitch, &bits, &n) != 3) return false;
	deep = bits == 32;
	s += n;
	for (int i = 0; i < BUFFERS; i++, s += n) if (sscanf(s, " %u:%u%n", &buffer[i].fb, &handle[i], &n) != 2) return false;
	if (!find_screen()) { drm = -1; return false; }
	c.crtc_id = crtc;
	if (ctl(DRM_IOCTL_MODE_GETCRTC, &c)) return false;
	for (int i = 0; i < BUFFERS; i++) { if (!map_buffer(i, handle[i])) return false; if (buffer[i].fb == c.fb_id) front = i; }
	back = front == 0;
	return front >= 0;
}

/* A screen that is connected and large enough, the built-in one before any other */
static bool find_screen(void)
{
	static struct drm_mode_modeinfo modes[64];
	uint32_t crtcs[8], conns[8], encs[8];
	struct drm_mode_card_res r = { .crtc_id_ptr = PTR(crtcs), .connector_id_ptr = PTR(conns), .count_crtcs = 8, .count_connectors = 8 };
	bool found = false;
	if (ctl(DRM_IOCTL_MODE_GETRESOURCES, &r) || r.count_connectors > 8 || r.count_crtcs > 8) return false;
	for (unsigned i = 0; i < r.count_connectors; i++) {
		struct drm_mode_get_connector c = { .connector_id = conns[i], .modes_ptr = PTR(modes), .encoders_ptr = PTR(encs), .count_modes = 64, .count_encoders = 8 };
		struct drm_mode_get_connector ask = { .connector_id = conns[i] };
		ctl(DRM_IOCTL_MODE_GETCONNECTOR, &ask);	/* without room for modes: makes the kernel look what is there */
		if (ctl(DRM_IOCTL_MODE_GETCONNECTOR, &c)) continue;
		fprintf(stderr, "screen %u: type %u, %s, %u modes\n", conns[i], c.connector_type, c.connection == 1 ? "connected" : "not connected", c.count_modes);
		if (c.connection != 1 || !c.count_modes || c.count_modes > 64) continue;
		bool outside = c.connector_type == DRM_MODE_CONNECTOR_HDMIA || c.connector_type == DRM_MODE_CONNECTOR_HDMIB || c.connector_type == DRM_MODE_CONNECTOR_TV;
		if (found && outside) continue;
		int best = -1;
		for (unsigned k = 0; k < c.count_modes; k++) {
			if (modes[k].hdisplay < PX_W || modes[k].vdisplay < PX_H) continue;
			if (best < 0 || modes[k].hdisplay * modes[k].vdisplay < modes[best].hdisplay * modes[best].vdisplay) best = k;
		}
		if (best < 0) continue;
		uint32_t usable = 0;
		for (unsigned k = 0; k < c.count_encoders && k < 8; k++) {
			struct drm_mode_get_encoder e = { .encoder_id = encs[k] };
			if (!ctl(DRM_IOCTL_MODE_GETENCODER, &e)) usable |= e.possible_crtcs;
		}
		for (unsigned k = 0; k < r.count_crtcs; k++) if (usable & 1u << k) { crtc = crtcs[k]; connector = conns[i]; mode = modes[best]; found = true; break; }
	}
	return found;
}

static bool open_card(void)
{
	char path[32];
	for (int i = 0; i < 4; i++) {
		snprintf(path, sizeof(path), "/dev/dri/card%d", i);
		drm = open(path, O_RDWR);	/* stays open in the next program, see inherit() */
		if (drm < 0) continue;
		ctl(DRM_IOCTL_SET_MASTER, 0);	/* the process before this one may have held it */
		if (find_screen()) return true;
		close(drm); drm = -1;
	}
	return false;
}

static bool started, threaded;

bool display_open(void)
{
	if (inherit()) {
		started = threaded = true;
		if (!run_aside(events, 0)) no_events = true;
		return true;
	}
	/* The panel may be a moment later than this program */
	for (int i = 0; !open_card(); i++) { if (i == 50) return false; usleep(100000); }
	uint32_t handle[BUFFERS]; char s[200];
	int n = 0;
	if (!make_buffer(0, &handle[0])) { deep = true; if (!make_buffer(0, &handle[0])) { perror("display buffer"); return false; } }
	for (int i = 1; i < BUFFERS; i++) if (!make_buffer(i, &handle[i])) { perror("display buffer"); return false; }
	n = snprintf(s, sizeof(s), "%d %d %d", drm, pitch, deep ? 32 : 16);
	for (int i = 0; i < BUFFERS; i++) n += snprintf(s + n, sizeof(s) - n, " %u:%u", buffer[i].fb, handle[i]);
	setenv(HEIR, s, 1);
	fprintf(stderr, "display: %dx%d, %.3f Hz%s\n", mode.hdisplay, mode.vdisplay, display_hz(), deep ? ", 32 bits" : "");
	return true;
}

double display_hz(void) { return mode.htotal && mode.vtotal ? mode.clock * 1000.0 / mode.htotal / mode.vtotal : 0; }

uint16_t *display_back(void) { return buffer[back].px; }

void display_flip(bool wait)
{
	if (deep) convert(back);
	pthread_mutex_lock(&lock);
	if (!started) {		/* the mode is set with the first picture */
		started = true;
		front = back;
		if (!set_mode(back)) perror("display mode");
		if (!threaded && !run_aside(events, 0)) no_events = true;
		threaded = true;
	} else {
		if (flying >= 0) { ready = back; }	/* replaces one that has waited in vain */
		else if (!submit(back)) front = back;
	}
	const int mine = back;
	for (int i = 0; i < BUFFERS; i++) if (i != front && i != flying && i != ready) { back = i; break; }
	flips++;
	if (wait && !no_events) {
		struct timespec t;
		clock_gettime(CLOCK_REALTIME, &t);
		t.tv_nsec += 60000000;		/* a screen that is off does not answer */
		if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
		while (flying == mine || ready == mine) if (pthread_cond_timedwait(&changed, &lock, &t)) break;
	}
	pthread_mutex_unlock(&lock);
	if (wait && no_events) usleep(15000);
}

/* The refresh of the panel stays as it is. Changing it would make the screen dark for a moment; the sound follows it instead. */
void display_refresh(int millihertz) { (void)millihertz; }

/* After sleeping: the mode once more, and no waiting for what was on its way */
void display_restore(void)
{
	pthread_mutex_lock(&lock);
	started = false; flying = ready = -1;
	pthread_mutex_unlock(&lock);
}

void display_settle(void)
{
	pthread_mutex_lock(&lock);
	for (int i = 0; i < 10 && flying >= 0; i++) {
		struct timespec t;
		clock_gettime(CLOCK_REALTIME, &t);
		t.tv_nsec += 20000000;
		if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
		pthread_cond_timedwait(&changed, &lock, &t);
	}
	pthread_mutex_unlock(&lock);
}
#endif
