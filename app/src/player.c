/*
 * Runs one game in a libretro core, with the in-game menu. GPL-2.0-or-later
 *
 * retropod-play GAMES_DIR CORE ROM TITLE [OPTION=VALUE ...]
 * Starts the launcher again when the game ends.
 */
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include "audio.h"
#include "libretro.h"
#include "gfx.h"
#include "menu.h"
#include "power.h"
#include "resume.h"
#include "stretch.h"
#include "ui.h"

static struct {
	void (*init)(void), (*deinit)(void), (*run)(void), (*unload_game)(void);
	void (*get_system_info)(struct retro_system_info *);
	void (*get_system_av_info)(struct retro_system_av_info *);
	void (*set_environment)(retro_environment_t);
	void (*set_video_refresh)(retro_video_refresh_t);
	void (*set_audio_sample)(retro_audio_sample_t);
	void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
	void (*set_input_poll)(retro_input_poll_t);
	void (*set_input_state)(retro_input_state_t);
	bool (*load_game)(const struct retro_game_info *);
	size_t (*serialize_size)(void);
	bool (*serialize)(void *, size_t), (*unserialize)(const void *, size_t);
	void *(*get_memory_data)(unsigned);
	size_t (*get_memory_size)(unsigned);
} core;

static struct retro_system_av_info av;
static enum retro_pixel_format format = RETRO_PIXEL_FORMAT_0RGB1555;
static retro_audio_buffer_status_callback_t buffer_status;
static const char *games_dir, *rom, *game_title;
static char save_base[512];	/* GAMES_DIR/saves/ROM file name */
static char **options;
static int noptions;
static bool in_menu;

static void sys_text(const char *path, const char *v) { FILE *f = fopen(path, "w"); if (f) { fputs(v, f); fclose(f); } }
#define GOVERNOR "/sys/devices/system/cpu/cpufreq/policy0/scaling_governor"
#define LOG "/tmp/retropod.log"

static void leave(const char *error)
{
#ifndef HOST
	char path[600]; size_t len; void *log;
#endif
	resume_end();
	power_rumble(0);
	volume_keep();
	if (error) {
		fprintf(stderr, "%s\n", error);
		FILE *f = fopen("/tmp/retropod.error", "w");
		if (f) { fputs(error, f); fclose(f); }
	}
	display_refresh(0);
#ifndef HOST
	cpu_fast(false);
	sys_text(GOVERNOR, GOVERNOR_IDLE);
	snprintf(path, sizeof(path), "%s/.retropod/log.txt", games_dir);
	if ((log = read_file(LOG, &len))) write_file(path, log, len);
	display_settle();
	execl("/bin/retropod", "retropod", games_dir, (char *)0);
#endif
	exit(!!error);
}

/* ---------------------------------------------------------------- picture */
static uint16_t *frame; static int fw, fh;	/* copy of the last frame, for menu and thumbnails */
static size_t frame_size;
static const void *core_px; static size_t core_pitch;	/* last frame as the core delivered it */
static int clear_left, shown;

static struct { int sw, sh, scaling, smooth, dx, dy, dw, dh, ox, oy; } geo;
static uint16_t sx[PX_W], sy[PX_H];
static uint8_t wx[PX_W], wy[PX_H];

static void axis(int src, int dst, bool smooth, uint16_t *pos, uint8_t *w)
{
	for (int i = 0; i < dst; i++) {
		if (!smooth) { pos[i] = (2 * i + 1) * src / (2 * dst); w[i] = 0; continue; }
#if U > 1
		if (dst >= src) {
			/* There are pixels enough to keep those of the game sharp: each one on the screen takes the
			 * colour of the one it lies on, and only where it lies across an edge, the share of both */
			int from = i * src, to = from + src, p = from / dst, edge = (p + 1) * dst;
			pos[i] = p; w[i] = to > edge && p + 1 < src ? (4 * (to - edge) + src / 2) / src : 0;
			if (w[i] == 4) { pos[i]++; w[i] = 0; }
			continue;
		}
#endif
		int q = (4 * (2 * i + 1) * src / dst - 4 + 1) / 2;	/* source position in quarters */
		if (q < 0) q = 0;
		if (q > (src - 1) * 4) q = (src - 1) * 4;
		pos[i] = q >> 2; w[i] = q & 3;
	}
}

static void layout(int w, int h)
{
	if (geo.sw == w && geo.sh == h && geo.scaling == settings.scaling && geo.smooth == settings.smooth) return;
	float aspect = av.geometry.aspect_ratio > 0 ? av.geometry.aspect_ratio : (float)w / h;
	geo.sw = w; geo.sh = h; geo.scaling = settings.scaling; geo.smooth = settings.smooth;
	geo.ox = geo.oy = 0;
	int times = 1;
	if (settings.scaling == SCALE_ORIGINAL) {
		/* Every pixel of the game as large as all others: once, twice, three times ... */
		times = PX_W / w < PX_H / h ? PX_W / w : PX_H / h;
		if (times < 1) times = 1;
		geo.dw = w * times < PX_W ? w * times : PX_W; geo.dh = h * times < PX_H ? h * times : PX_H;
		geo.ox = (w - geo.dw / times) / 2; geo.oy = (h - geo.dh / times) / 2;
	} else if (settings.scaling == SCALE_FULL) { geo.dw = PX_W; geo.dh = PX_H; }
	else {
		geo.dw = PX_W; geo.dh = (int)(PX_W / aspect + 0.5f);
		if (geo.dh > PX_H) { geo.dh = PX_H; geo.dw = (int)(PX_H * aspect + 0.5f) & ~1; }
	}
	geo.dx = (PX_W - geo.dw) / 2 & ~1; geo.dy = (PX_H - geo.dh) / 2;
	bool one = settings.scaling == SCALE_ORIGINAL;
	axis(one ? geo.dw / times : w, geo.dw, !one && settings.smooth, sx, wx);
	axis(one ? geo.dh / times : h, geo.dh, !one && settings.smooth, sy, wy);
	stretch_prepare(sx, wx, geo.dw);
	clear_left = 4;	/* as many as there are buffers, at most */
}

static void scale(const uint16_t *src, int pitch, uint16_t *dst, int stride)
{
	static uint32_t la[PX_W / 2 + 1], lb[PX_W / 2 + 1];
	uint32_t *a = la, *b = lb;
	int have_a = -1, have_b = -1;

	src += geo.oy * pitch + geo.ox;
	dst += geo.dy * stride + geo.dx;
	for (int y = 0; y < geo.dh; y++, dst += stride) {
		int s = sy[y], w = wy[y];
		if (have_a != s) {
			if (have_b == s) { uint32_t *t = a; a = b; b = t; have_a = s; have_b = -1; }
			else { stretch_line(src + s * pitch, (uint16_t *)a); have_a = s; }
		}
		if (!w) { memcpy(dst, a, geo.dw * 2); continue; }
		if (have_b != s + 1) { stretch_line(src + (s + 1) * pitch, (uint16_t *)b); have_b = s + 1; }
		stretch_mix(dst, (uint16_t *)a, (uint16_t *)b, geo.dw, w);	/* dx is even, so dst is on a word boundary */
	}
}

static const uint16_t *to_565(const void *data, unsigned w, unsigned h, size_t *pitch)
{
	if (format == RETRO_PIXEL_FORMAT_RGB565) return data;
	static uint16_t *buf; static size_t size;
	if (size < w * h) { free(buf); size = w * h; buf = malloc(size * 2); }
	for (unsigned y = 0; y < h; y++) {
		uint16_t *d = buf + y * w;
		if (format == RETRO_PIXEL_FORMAT_XRGB8888) {
			const uint32_t *s = (const uint32_t *)((const char *)data + y * *pitch);
			for (unsigned x = 0; x < w; x++) d[x] = (s[x] >> 8 & 0xf800) | (s[x] >> 5 & 0x7e0) | (s[x] >> 3 & 0x1f);
		} else {
			const uint16_t *s = (const uint16_t *)((const char *)data + y * *pitch);
			for (unsigned x = 0; x < w; x++) d[x] = (s[x] << 1 & 0xffc0) | (s[x] & 0x1f);
		}
	}
	*pitch = w * 2;
	return buf;
}

static void clear(uint16_t *d, int stride) { for (int y = 0; y < PX_H; y++) memset(d + y * stride, 0, PX_W * 2); }

static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data || in_menu) return;	/* repeated or skipped frame */
	const uint16_t *px = to_565(data, w, h, &pitch);
	core_px = px; core_pitch = pitch; fw = w; fh = h;
	layout(w, h);
	uint16_t *back = display_back();
	if (clear_left) { clear(back, display_stride); clear_left--; }
	scale(px, pitch / 2, back, display_stride);
	canvas_t c = { back, display_stride, PX_W, PX_H };
	static bool over;
	if (volume_draw(&c)) over = true; else if (over) { over = false; clear_left = 4; }	/* it may have been on the black border */
	/* Wait for the display only when ahead. A frame that has taken a little too long would otherwise
	 * wait for almost another whole one, and a game that needs 17 ms ran at half the speed.
	 * Without waiting, the picture still changes between two refreshes: there are three buffers. */
	int f = audio_fill();
	display_flip(f < 0 || f > 45);
	shown++;
}

static void keep_frame(void)
{
	size_t n = fw * fh * 2;
	if (n > frame_size) { free(frame); frame = malloc(n); frame_size = n; }
	for (int y = 0; y < fh && core_px; y++) memcpy(frame + y * fw, (const char *)core_px + y * core_pitch, fw * 2);
}

static void render_frame(uint16_t *dst, int stride)
{
	clear(dst, stride);
	if (!core_px) return;
	layout(fw, fh);
	scale(frame, fw, dst, stride);
}

/* ---------------------------------------------------------------- sound and buttons */
static size_t audio_batch(const int16_t *d, size_t n) { if (!in_menu) audio_push(d, n); return n; }
static void audio_one(int16_t l, int16_t r)
{
	static int16_t buf[512]; static int n;
	buf[n++] = l; buf[n++] = r;
	if (n == 512) { audio_batch(buf, 256); n = 0; }
}
/* Buttons carry the same numbers and names as in libretro, unless systems.yaml translates them */
static uint8_t translate[B_MENU] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static int button_named(const char *s, size_t n)
{
	static const char *names[B_MENU] = { "B", "Y", "SELECT", "START", "UP", "DOWN", "LEFT", "RIGHT", "A", "X", "L", "R" };
	for (int i = 0; i < B_MENU; i++) if (strlen(names[i]) == n && !strncasecmp(names[i], s, n)) return i;
	return -1;
}
static void translate_buttons(const char *s)	/* "A:Y,B:B," */
{
	while (*s) {
		size_t a = strcspn(s, ":"), b = s[a] ? strcspn(s + a + 1, ",") : 0;
		int from = button_named(s, a), to = b ? button_named(s + a + 1, b) : -1;
		if (from < 0 || to < 0) fprintf(stderr, "buttons in systems.yaml: unknown name in \"%.*s\"\n", (int)(a + b + 1), s);
		else translate[from] = to;
		s += a + (s[a] != 0) + b;
		while (*s == ',') s++;
	}
}
static void poll_buttons(void) {}
static int16_t button_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)index;
	if (port || device != RETRO_DEVICE_JOYPAD) return 0;
	unsigned pad = 0;
	for (int i = 0; i < B_MENU; i++) if (held & BTN(i)) pad |= 1u << translate[i];
	return id == RETRO_DEVICE_ID_JOYPAD_MASK ? pad : id < 16 ? pad >> id & 1 : 0;
}

/* ---------------------------------------------------------------- core services */
static void core_log(enum retro_log_level level, const char *fmt, ...)
{
	va_list ap;
	if (level < RETRO_LOG_INFO) return;
	va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}

static bool core_stops;		/* the core has nothing more to play */
static char core_error[256];	/* what the core itself has to say when it cannot start a game */

/* A core that has long work to do before the game starts shows how far it is */
static void show_progress(const char *what, int percent)
{
	const char *title = game_title, *a = getenv("RETROPOD_ACCENT");
	uint16_t accent = a ? atoi(a) : RGB(255, 176, 46);
	fill(&screen, 0, 0, SCREEN_W, SCREEN_H, C_BG);
	gfx_glow(MID, 250, 240, 130, accent, 70);
	text_wrap(&screen, FONT_TITLE, 26, 28, 88, 28, SCREEN_W - 56, 2, 0, C_TEXT, title);
	text_wrap(&screen, FONT_TEXT, 16, 28, 150, 19, SCREEN_W - 56, 2, 0, C_DIM, what);
	gfx_round(&screen, 28, 190, SCREEN_W - 56, 8, 4, C_PANEL, 256);
	if (percent > 2) gfx_round(&screen, 28, 190, (SCREEN_W - 56) * (percent > 100 ? 100 : percent) / 100, 8, 4, accent, 256);
	screen_show();
}

#ifdef WITH_KEYS
static bool rumble(unsigned port, enum retro_rumble_effect effect, uint16_t strength)
{
	static uint16_t both[2];
	if (port || in_menu) return false;
	both[effect == RETRO_RUMBLE_WEAK] = strength;
	power_rumble(both[0] > both[1] ? both[0] : both[1]);
	return true;
}
#endif

static bool environment(unsigned cmd, void *data)
{
	static char saves[512], system_dir[512], cache_dir[512];
	switch (cmd) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: format = *(enum retro_pixel_format *)data; return format <= RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:	/* BIOS files, if a core wants them */
		snprintf(system_dir, sizeof(system_dir), "%s/bios", games_dir); *(const char **)data = system_dir; return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		snprintf(saves, sizeof(saves), "%s/saves", games_dir); *(const char **)data = saves; return true;
	case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:	/* what a core has prepared; may be deleted at any time */
		snprintf(cache_dir, sizeof(cache_dir), "%s/cache", games_dir); *(const char **)data = cache_dir; return true;
	case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION: *(unsigned *)data = 1; return true;
	case RETRO_ENVIRONMENT_SET_MESSAGE_EXT: {
		const struct retro_message_ext *m = data;
		if (m->type != RETRO_MESSAGE_TYPE_PROGRESS) fprintf(stderr, "%s\n", m->msg);
		if (m->type == RETRO_MESSAGE_TYPE_PROGRESS) show_progress(m->msg, m->progress);
		else if (m->level == RETRO_LOG_ERROR) snprintf(core_error, sizeof(core_error), "%s", m->msg);
		return true;
	}
#ifdef WITH_KEYS
	case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE: ((struct retro_rumble_interface *)data)->set_rumble_state = rumble; return true;
#endif
	case RETRO_ENVIRONMENT_SHUTDOWN: core_stops = true; return true;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = core_log; return true;
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		size_t n = strlen(v->key);
		v->value = 0;
		for (int i = 0; i < noptions; i++)
			if (!strncmp(options[i], v->key, n) && options[i][n] == '=') v->value = options[i] + n + 1;
		return v->value != 0;
	}
	case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK:
		buffer_status = data ? ((struct retro_audio_buffer_status_callback *)data)->callback : 0; return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY: av.geometry = *(struct retro_game_geometry *)data; geo.sw = 0; return true;
	case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
		double rate = av.timing.sample_rate;
		av = *(struct retro_system_av_info *)data; geo.sw = 0;
		if (av.timing.sample_rate != rate) { audio_close(); audio_open(av.timing.sample_rate); }
		return true;
	}
	}
	return false;
}

static void load_core(const char *path)
{
	static char err[300];
	void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (!h) { snprintf(err, sizeof(err), "Emulator does not start: %s", dlerror()); leave(err); }
#define SYM(n) do { *(void **)&core.n = dlsym(h, "retro_" #n); if (!core.n) leave("Emulator is not usable: retro_" #n " missing"); } while (0)
	SYM(init); SYM(deinit); SYM(run); SYM(unload_game); SYM(get_system_info); SYM(get_system_av_info);
	SYM(set_environment); SYM(set_video_refresh); SYM(set_audio_sample); SYM(set_audio_sample_batch);
	SYM(set_input_poll); SYM(set_input_state); SYM(load_game); SYM(serialize_size); SYM(serialize);
	SYM(unserialize); SYM(get_memory_data); SYM(get_memory_size);
}

/* ---------------------------------------------------------------- saves inside the game (battery) */
static uint8_t *sram_seen, *sram_writing;
static bool sram_pending;
static volatile bool sram_busy;
static size_t sram_len;
static char sram_path[540];

static void *sram_writer(void *arg) { (void)arg; write_file(sram_path, sram_writing, sram_len); sram_busy = false; return 0; }

static void sram_open(void)
{
	size_t len; uint8_t *d;
	void *mem = core.get_memory_data(RETRO_MEMORY_SAVE_RAM);
	sram_len = mem ? core.get_memory_size(RETRO_MEMORY_SAVE_RAM) : 0;
	if (!sram_len) return;
	snprintf(sram_path, sizeof(sram_path), "%s.sav", save_base);
	if ((d = read_file(sram_path, &len))) { memcpy(mem, d, len < sram_len ? len : sram_len); free(d); }
	sram_seen = malloc(sram_len); sram_writing = malloc(sram_len);
	memcpy(sram_seen, mem, sram_len);
}

/* Called about once a second: writes once the game has finished changing its save */
static bool sram_check(bool now_please)	/* true: has been written */
{
	if (!sram_len) return false;
	void *mem = core.get_memory_data(RETRO_MEMORY_SAVE_RAM);
	bool changed = memcmp(sram_seen, mem, sram_len) != 0;
	if (changed) { memcpy(sram_seen, mem, sram_len); sram_pending = true; if (!now_please) return false; }
	if (!sram_pending) return false;
	if (now_please) {
		while (sram_busy) usleep(10000);
		write_file(sram_path, sram_seen, sram_len);
		sram_pending = false;
	} else if (!sram_busy) {
		memcpy(sram_writing, sram_seen, sram_len);
		sram_busy = true; sram_pending = false;
		if (run_aside(sram_writer, 0)) return true;
		sram_busy = false;	/* no thread: then right here, with a short pause of the picture */
		write_file(sram_path, sram_seen, sram_len);
		return true;
	}
	return false;
}

/* ---------------------------------------------------------------- save states */
typedef struct { char magic[4]; uint32_t size; uint16_t thumb[THUMB_W * THUMB_H]; } state_head_t;

static const char *state_path(int slot)
{
	static char p[540];
	snprintf(p, sizeof(p), "%s.state%d", save_base, slot + 1);
	return p;
}

static bool state_save(int slot)
{
	size_t n = core.serialize_size();
	state_head_t *h = calloc(1, sizeof(*h) + n);
	if (!h) return false;
	memcpy(h->magic, "RPS1", 4); h->size = n;
	for (int y = 0; y < THUMB_H && fw; y++) for (int x = 0; x < THUMB_W; x++) h->thumb[y * THUMB_W + x] = frame[y * fh / THUMB_H * fw + x * fw / THUMB_W];
	bool ok = core.serialize(h + 1, n) && write_file(state_path(slot), h, sizeof(*h) + n);
	free(h);
	return ok;
}

static bool state_load(int slot)
{
	size_t len; state_head_t *h = read_file(state_path(slot), &len);
	bool ok = h && len > sizeof(*h) && !memcmp(h->magic, "RPS1", 4) && len == sizeof(*h) + h->size && core.unserialize(h + 1, h->size);
	free(h);
	return ok;
}

static bool state_thumb(int slot, uint16_t *px)
{
	state_head_t h; FILE *f = fopen(state_path(slot), "rb");
	bool ok = f && fread(&h, sizeof(h), 1, f) == 1 && !memcmp(h.magic, "RPS1", 4);
	if (f) fclose(f);
	if (ok) memcpy(px, h.thumb, sizeof(h.thumb));
	return ok;
}

/* ---------------------------------------------------------------- continue after the power switch */
static double snapped;		/* when the last snapshot was taken */
static bool played;		/* a button was used since then */
static bool overdue;		/* the game has saved, but no snapshot shows it yet */
static size_t state_size;

static double snap_cost;	/* seconds the last one held up the game */

static bool snapshot(void)
{
	const double start = now();
	void *state; snap_t *s = core_px && fw ? resume_next(&state) : 0;
	if (!s) return false;
	if (core.serialize_size() > state_size) return false;
	memset(state, 0, state_size);
	if (!core.serialize(state, state_size)) { snapped = now(); return false; }	/* not in every frame again */
	for (int y = 0; y < SNAP_H; y++) {
		const uint16_t *p = (const uint16_t *)((const char *)core_px + (y * fh / SNAP_H) * core_pitch);
		for (int x = 0; x < SNAP_W; x++) s->picture[y * SNAP_W + x] = p[x * fw / SNAP_W];
	}
	s->x = geo.dx; s->y = geo.dy; s->w = geo.dw; s->h = geo.dh;
	resume_write();
	snapped = now(); played = overdue = false;
	snap_cost = snapped - start;
	return true;
}

/*
 * Often enough, but not all the time: when the player lets go of the buttons, as one does before
 * switching off, and now and then in between
 */
static void snapshot_check(void)
{
	static double touched;
	double t = now(), since = t - snapped;
	if (held) { touched = t; played = true; }
	const int lazy = snap_cost > 0.04 ? 3 : 1;	/* one that can be felt comes less often */
	if (overdue || since > (played ? 15 : 60) * lazy || (played && since > 4 * lazy && t - touched > lazy)) snapshot();
}

/* The device is about to sleep, or to switch off: everything goes to the card first */
static void before_power(bool off)
{
	sram_check(true);
	resume_wait();
	snapshot();
	resume_wait();
	audio_close();
	(void)off;
#ifndef HOST
	size_t len; char path[600]; void *log;
	snprintf(path, sizeof(path), "%s/.retropod/log.txt", games_dir);
	if (off && (log = read_file(LOG, &len))) write_file(path, log, len);
#endif
	sync();
}
static bool slept;
static void after_power(void) { audio_open(av.timing.sample_rate); slept = true; }

/* A game that goes on in the middle of the action holds its breath until the player is ready */
static void wait_for_player(uint16_t accent)
{
	static const char s[] = "Press a button";
	static uint16_t still[PX_W * PX_H];
	int w = text_width(FONT_BOLD, 16, s) + 32;
	double start = now();
	in_menu = false;
	core.run();
	if (!core_px) return;
	keep_frame();
	render_frame(still, PX_W);
	do {
		float t = (float)(now() - start), k = ease_out(t / 0.25f);
		memcpy(screen.px, still, sizeof(still));
		gfx_round(&screen, MID - w / 2, 188 + (int)((1 - k) * 12), w, 28, 14, accent, (int)(256 * k * (0.86f + 0.14f * cosf(t * 5))));
		text_alpha = (int)(256 * k);
		text(&screen, FONT_BOLD, 16, MID - w / 2 + 16, 207 + (int)((1 - k) * 12), RGB(12, 13, 18), s);
		text_alpha = 256;
		screen_show();
		input_poll();
	} while (!pressed || now() - start < 0.2);
	clear_left = 4;
	audio_pause();
}

static bool continue_snapshot(void)
{
	static snap_t s; void *state = 0;
	bool ok = resume_read(games_dir, &s, &state) && !strcmp(s.rom, rom) && s.size == state_size && core.unserialize(state, s.size);
	free(state);
	fprintf(stderr, ok ? "continued\n" : "the snapshot does not fit, starting anew\n");
	return ok;
}

/*
 * Saves are named after the whole file name, so that game.gba and game.md do not
 * share one. The first version, GBA only, left the extension out: rename those.
 */
static void adopt_old_saves(void)
{
	static const char *ext[] = { "sav", "state1", "state2", "state3", "state4", "state5" };
	char from[600], to[600];
	int n = strlen(save_base) - 4;
	bool renamed = false;
	if (n < 1 || strcasecmp(save_base + n, ".gba")) return;
	for (int i = 0; i < 6; i++) {
		snprintf(from, sizeof(from), "%.*s.%s", n, save_base, ext[i]);
		snprintf(to, sizeof(to), "%s.%s", save_base, ext[i]);
		if (access(to, F_OK) && !rename(from, to)) renamed = true;
	}
	if (renamed) sync();	/* see write_file(): FAT has size 0 on the card until then */
}

/* ---------------------------------------------------------------- main */
#ifndef HOST
/* A core that asks for too much memory should get NULL, not have the game killed later */
static void limit_memory(void)
{
	long avail = 0, data = 0; char line[128];
	FILE *f = fopen("/proc/meminfo", "r");
	while (f && fgets(line, sizeof(line), f)) sscanf(line, "MemAvailable: %ld", &avail);
	if (f) fclose(f);
	f = fopen("/proc/self/status", "r");
	while (f && fgets(line, sizeof(line), f)) sscanf(line, "VmData: %ld", &data);
	if (f) fclose(f);
	if (avail > 12288) {	/* while the game loads, hold back 3 MB for menu and saving */
		struct rlimit r = { (data + avail - 8192) * 1024, (data + avail - 5120) * 1024 };
		setrlimit(RLIMIT_DATA, &r);
	}
}
static int cpu_mhz(void)
{
#ifdef BOARD_RG_SP
	int khz = 0;
	cpu_fast(settings.speed);
	usleep(20000);
	FILE *f = fopen("/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq", "r");
	if (f) { if (fscanf(f, "%d", &khz) != 1) khz = 0; fclose(f); }
	return khz / 1000;
#else
	/* Measured, not asked: a loop of 4 cycles on this processor */
	double best = 1;
	cpu_fast(settings.speed);
	for (int i = 0; i < 4; i++) {
		unsigned n = 1000000; double t = now();
		__asm__ volatile("1: subs %0, %0, #1\n bne 1b" : "+r"(n) : : "cc");
		t = now() - t;
		if (t < best) best = t;
	}
	return (int)(4 / best + 0.5);
#endif
}
static void release_reserve(void) { struct rlimit r; if (!getrlimit(RLIMIT_DATA, &r)) { r.rlim_cur = r.rlim_max; setrlimit(RLIMIT_DATA, &r); } }
#endif

int main(int argc, char **argv)
{
	struct retro_system_info info = { 0 };
	struct retro_game_info game = { 0 };
	size_t len = 0;

	if (argc < 5) { fprintf(stderr, "usage: retropod-play GAMES_DIR CORE ROM TITLE [OPTION=VALUE ...]\n"); return 2; }
	games_dir = argv[1]; rom = argv[3]; game_title = argv[4]; options = argv + 5; noptions = argc - 5;
	for (int i = 0; i < noptions; i++) if (!strncmp(options[i], "retropod_buttons=", 17)) translate_buttons(options[i] + 17);
	settings_load(games_dir);
	if (!display_open()) return 1;
	input_open();
	const char *name = strrchr(rom, '/'); name = name ? name + 1 : rom;
	snprintf(save_base, sizeof(save_base), "%s/saves", games_dir); mkdir(save_base, 0755);
	snprintf(save_base, sizeof(save_base), "%s/saves/%s", games_dir, name);
	adopt_old_saves();
	settings_for_game(games_dir, name);

	load_core(argv[2]);
#ifndef HOST
	limit_memory();
	sys_text(GOVERNOR, "performance");
#endif
#ifndef HOST
	fprintf(stderr, "processor: %d MHz%s\n", cpu_mhz(), settings.speed ? ", fast" : "");
#endif
	core.get_system_info(&info);
	core.set_environment(environment);
	core.set_video_refresh(video); core.set_audio_sample(audio_one); core.set_audio_sample_batch(audio_batch);
	core.set_input_poll(poll_buttons); core.set_input_state(button_state);
	core.init();
	game.path = rom;
	if (!info.need_fullpath) { game.data = read_file(rom, &len); game.size = len; if (!game.data) leave("The game file cannot be read."); }
	if (!core.load_game(&game)) leave(core_error[0] ? core_error : "The emulator cannot open this game file.");
#ifndef HOST
	release_reserve();
#endif
	core.get_system_av_info(&av);
	fprintf(stderr, "%s: %s %s, %.3f frames per second, sound %.0f Hz\n", name, info.library_name, info.library_version, av.timing.fps, av.timing.sample_rate);
	sram_open();
	settings_apply();
	audio_open(av.timing.sample_rate);
	settings_apply();
	display_refresh((int)(av.timing.fps * 1000 + 0.5));
	if (display_hz() > 0 && av.timing.fps > 0) audio_follow(display_hz() / av.timing.fps);

	const char *accent = getenv("RETROPOD_ACCENT");
	menu_t menu = { .title = argv[4], .accent = accent ? atoi(accent) : 0, .render = render_frame, .save = state_save, .load = state_load, .thumb = state_thumb };
	state_size = core.serialize_size();
	for (int i = 0; i < noptions; i++)
		if (!strcmp(options[i], "retropod_continue=1") && state_size && continue_snapshot()) wait_for_player(menu.accent ? menu.accent : RGB(255, 176, 46));
	resume_start(games_dir, rom, state_size);
	snapped = now();
	power_before = before_power; power_after = after_power; power_hold = false;
	double next = now(), second = next + 1, stats = next + 10; int frames = 0, low = 0;
	for (;;) {
		input_poll();
		if (slept) { slept = false; next = now(); stats = next + 10; frames = low = shown = 0; clear_left = 4; }
		if (pressed & BTN(B_MENU)) {
			power_rumble(0);
			audio_pause();
			sram_check(true);
			snapshot();
			keep_frame();
			in_menu = true;
			bool quit = menu_run(&menu);
			in_menu = false;
			if (quit) break;
			held = 0; geo.sw = 0; next = now(); stats = next + 10; frames = low = shown = 0;
			settings_apply();
			played = true;	/* the menu may have loaded a state */
		}
		int f = audio_fill();
		if (buffer_status) buffer_status(f >= 0, f < 0 ? 0 : f, f >= 0 && f < 25);
		core.run();
		if (core_stops) break;
		frames++; low += f >= 0 && f < 25;
		double t = now();
		if (f < 0) {	/* no sound device: keep time with the clock */
			next += 1 / av.timing.fps;
			if (next < t - 0.1) next = t;
#ifndef HOST
			else if (next > t) usleep((next - t) * 1e6);
#endif
		}
		if (t >= second) { second = t + 1; if (sram_check(false)) overdue = true; }
		snapshot_check();
		if (t >= stats) { fprintf(stderr, "%.1f frames per second, %.1f shown, sound buffer %d %%, %d frames behind, %d gaps in the sound\n", frames / (t - stats + 10), shown / (t - stats + 10), f, low, audio_gaps()); stats = t + 10; frames = low = shown = 0; }
	}
	sram_check(true);
	audio_close();
	core.unload_game();
	core.deinit();
	leave(core_stops && core_error[0] ? core_error : 0);
}
