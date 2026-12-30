/* Neo Geo as a libretro core: the machine's frame, buttons, sound, states. Uses GnGeo's video,
 * memory, sound chip and protection code, Cyclone and DrZ80. GPL-2.0-or-later */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "neo.h"
#include "emu.h"
#include "memory.h"
#include "pd4990a.h"
#include "video.h"
#include "screen.h"
#include "state.h"
#include "ym2610/ym2610.h"

#define LINES 264
#define FPS (24000000.0 / 4 / (384 * LINES))	/* 59.19 */
#define PITCH 352				/* fixed in GnGeo's ARM code */
#define WIDTH 320
#define HEIGHT 224

/* What GnGeo's files expect from its other parts */
extern struct pd4990a_s pd4990a;
Uint32 convert_pal(Uint16 c);
struct _conf_t conf;
Uint16 play_buffer[16384];
int current_line, frame;
char fps_str[32];
Uint8 state_version = ST_VER3;
SDL_Rect visible_area = { 16, 16, WIDTH, HEIGHT };
static Uint16 pixels[PITCH * 272];
static SDL_Surface surface = { PITCH, 256, PITCH * 2, pixels };
SDL_Surface *buffer = &surface;
void screen_update(void) {}
void SDL_textout(SDL_Surface *s, int x, int y, const char *t) { (void)s; (void)x; (void)y; (void)t; }
int SDL_FillRect(SDL_Surface *s, const SDL_Rect *r, Uint32 c)
{
	int from = r ? r->y : 16, to = r ? r->y + r->h : 16 + HEIGHT;	/* only what is seen */
	if (from < 16) from = 16;
	if (to > 16 + HEIGHT) to = 16 + HEIGHT;
	c = (c & 0xffff) * 0x10001u;
	for (int y = from; y < to; y++) { Uint32 *p = (Uint32 *)((Uint16 *)s->pixels + y * PITCH + 16); for (int x = 0; x < WIDTH / 2; x += 4) p[x] = p[x + 1] = p[x + 2] = p[x + 3] = c; }
	return 0;
}
int mkstate_data(gzFile f, void *data, int size, int mode)
{
	cursor_t *c = (cursor_t *)f;
	if (c->end - c->at < size) { c->at = c->end; return 0; }
	if (mode == STREAD) memcpy(data, c->at, size); else memcpy(c->at, data, size);
	c->at += size;
	return size;
}
void cpuz80_line(int cycles);

static retro_environment_t env;
static retro_video_refresh_t video_out;
static retro_audio_sample_batch_t audio_out;
static retro_input_poll_t input_poll;
static retro_input_state_t input_state;
static bool loaded, home, started, skipping, buffer_low;
static uint8_t battery[0x10000 + 0x800];	/* the board's memory and the memory card */
static size_t state_bytes;
static int cpu_debt;
static unsigned sample_debt, frames, skipped;
static int fc, last_line;

void say(int percent, const char *fmt, ...)
{
	char text[256];
	va_list ap;
	va_start(ap, fmt); vsnprintf(text, sizeof(text), fmt, ap); va_end(ap);
	struct retro_message_ext m = { text, 3000, 1, percent < 0 ? RETRO_LOG_ERROR : RETRO_LOG_INFO, RETRO_MESSAGE_TARGET_ALL,
		percent < 0 ? RETRO_MESSAGE_TYPE_NOTIFICATION : RETRO_MESSAGE_TYPE_PROGRESS, percent };
	if (env) env(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &m);
	if (percent < 0) fprintf(stderr, "Neo Geo: %s\n", text);
}

/* ---------------------------------------------------------------- one frame of the machine */
static void raster_line(void)	/* update_scanline() of GnGeo's emu.c */
{
	VIDEO *v = &memory.vid;
	if (v->irq2control & 0x10 && current_line == (int)v->irq2start) {
		if (v->irq2control & 0x80) v->irq2start += (v->irq2pos + 3) / 0x180;
		if (!skipping && last_line >= 21 && current_line >= 20) draw_screen_scanline(last_line - 21, current_line - 20, 0);
		last_line = current_line;
		current_line++;
		cpu_68k_interrupt(2);
		return;
	}
	current_line++;
}

static void end_of_picture(void)
{
	VIDEO *v = &memory.vid;
	v->irq2start = v->irq2control & 0x40 ? (v->irq2pos + 3) / 0x180 : 1000;	/* ridhero gives 0x17d */
	if (!skipping) {
		if (last_line < 21) draw_screen();	/* the picture did not change while the beam was in it */
		else draw_screen_scanline(last_line - 21, 262, 1);
	}
	last_line = 0;
	pd4990a_addretrace();
	if (fc >= (int)neogeo_frame_counter_speed) { fc = 0; neogeo_frame_counter++; }
	fc++;
}

static void reset(void)
{
	sram_lock = sound_code = pending_command = result_code = 0;
	memory.vid.modulo = 1; memory.vid.irq2start = 1000; memory.vid.irq2control = 0;
	memory.vid.currentpal = memory.vid.currentfix = 0; memory.current_vector = 0; memory.watchdog = 0;
	current_pal = memory.vid.pal_neo[0]; current_pc_pal = (Uint32 *)memory.vid.pal_host[0];
	current_fix = memory.rom.bios_sfix.p; fix_usage = memory.fix_board_usage;
	memcpy(memory.rom.cpu_m68k.p, memory.rom.bios_m68k.p, 0x80);
	current_line = last_line = fc = 0; cpu_debt = sample_debt = 0;
	cpu_68k_init(); cpu_z80_init(); sound_reset(); pd4990a_init();
	cpu_68k_reset();
}

static void buttons(void)
{
	static const struct { uint8_t id, bit; } map[] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, 0x01 }, { RETRO_DEVICE_ID_JOYPAD_DOWN, 0x02 }, { RETRO_DEVICE_ID_JOYPAD_LEFT, 0x04 }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, 0x08 },
		{ RETRO_DEVICE_ID_JOYPAD_A, 0x10 }, { RETRO_DEVICE_ID_JOYPAD_B, 0x20 }, { RETRO_DEVICE_ID_JOYPAD_X, 0x40 }, { RETRO_DEVICE_ID_JOYPAD_Y, 0x80 },
	};
	uint8_t pad = 0xff;
	input_poll();
	unsigned held = (uint16_t)input_state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
	for (size_t i = 0; i < sizeof(map) / sizeof(*map); i++) if (held >> map[i].id & 1) pad &= ~map[i].bit;
	if (!(pad & 0x03)) pad |= 0x03;
	if (!(pad & 0x0c)) pad |= 0x0c;
	bool start = held >> RETRO_DEVICE_ID_JOYPAD_START & 1, select = held >> RETRO_DEVICE_ID_JOYPAD_SELECT & 1;
	memory.intern_p1 = pad; memory.intern_p2 = 0xff;
	memory.intern_start = (home ? 0x0f : 0x8f) & ~(start ? 1 : 0) & ~(home && select ? 2 : 0);
	memory.intern_coin = 7 & ~(!home && select ? 1 : 0);
}

void retro_run(void)
{
	if (!started) {		/* the frontend has filled in the battery memory by now */
		started = true;
		memcpy(memory.sram, battery, 0x10000); memcpy(memory.memcard, battery + 0x10000, 0x800);
	}
	buttons();
	game_read_ahead();
	skipping = buffer_low && skipped < 3;
	skipped = skipping ? skipped + 1 : 0;

	current_line = 0;
	for (int i = 0; i < LINES; i++) {
		cpu_debt = cpu_68k_run(768 - cpu_debt);
		raster_line();
		cpuz80_line(256);
		sound_advance(256);
		if ((i & 63) == 63 || i == LINES - 1) {	/* registers change during the frame */
			unsigned lines = i == LINES - 1 ? LINES % 64 : 64;
			sample_debt += conf.sample_rate * lines * 384;
			unsigned n = sample_debt / 6000000;
			sample_debt %= 6000000;
			YM2610Update_stream(n);
			audio_out((const int16_t *)play_buffer, n);
		}
	}
	end_of_picture();
	if (++memory.watchdog > 8) { fprintf(stderr, "Neo Geo: watchdog\n"); memory.watchdog = 0; cpu_68k_reset(); }
	cpu_68k_interrupt(1);

	video_out(skipping ? 0 : pixels + 16 * PITCH + 16, WIDTH, HEIGHT, PITCH * 2);
	if (!(++frames & 31)) { memcpy(battery, memory.sram, 0x10000); memcpy(battery + 0x10000, memory.memcard, 0x800); }
}

/* ---------------------------------------------------------------- states */
static void state(cursor_t *c, int mode)
{
	VIDEO *v = &memory.vid;
	uint32_t version = 1;
	uint32_t counter = neogeo_frame_counter, speed = neogeo_frame_counter_speed;
	STATE(version);
	STATE(memory.ram); STATE(memory.sram); STATE(memory.memcard);
	STATE(v->ram); STATE(v->pal_neo); STATE(v->currentpal); STATE(v->currentfix); STATE(v->rbuf);
	STATE(v->vptr); STATE(v->modulo); STATE(v->irq2control); STATE(v->irq2start); STATE(v->irq2pos);
	STATE(memory.current_vector); STATE(memory.watchdog);
	STATE(bankaddress); STATE(sram_lock); STATE(counter); STATE(speed); STATE(fc); STATE(cpu_debt);
	STATE(pd4990a);
	if (mode == STREAD) {
		neogeo_frame_counter = counter; neogeo_frame_counter_speed = speed;
		memcpy(memory.rom.cpu_m68k.p, memory.current_vector ? memory.game_vector : memory.rom.bios_m68k.p, 0x80);
		current_pal = v->pal_neo[v->currentpal & 1]; current_pc_pal = (Uint32 *)v->pal_host[v->currentpal & 1];
		current_fix = v->currentfix ? memory.rom.game_sfix.p : memory.rom.bios_sfix.p;
		fix_usage = v->currentfix ? memory.fix_game_usage : memory.fix_board_usage;
		update_all_pal();
		for (int i = 0; i < 0x1000; i += 16) ((Uint32 *)v->pal_host[0])[i] = ((Uint32 *)v->pal_host[1])[i] = 0xf81f;
		for (int i = 0; i < 2; i++) ((Uint32 *)v->pal_host[i])[0xfff] = convert_pal(((Uint16 *)v->pal_neo[i])[0xfff]);
	}
	cpu68k_state(c, mode);
	sound_state(c, mode);
	cpuz80_state(c, mode);	/* last: loading the sound chip touches its interrupt */
}
size_t retro_serialize_size(void) { return state_bytes; }
bool retro_serialize(void *data, size_t size)
{
	cursor_t c = { data, (uint8_t *)data + size };
	if (!loaded || size < state_bytes) return false;
	state(&c, STWRITE);
	return true;
}
bool retro_unserialize(const void *data, size_t size)
{
	cursor_t c = { (uint8_t *)data, (uint8_t *)data + size };
	if (!loaded || size < state_bytes || *(const uint32_t *)data != 1) return false;
	state(&c, STREAD);
	started = true;
	return true;
}

/* ---------------------------------------------------------------- libretro */
static void buffer_status(bool active, unsigned occupancy, bool underrun_likely) { (void)occupancy; buffer_low = active && underrun_likely; }
static const char *option(const char *key)
{
	struct retro_variable v = { key, 0 };
	return env(RETRO_ENVIRONMENT_GET_VARIABLE, &v) && v.value ? v.value : "";
}

unsigned retro_api_version(void) { return RETRO_API_VERSION; }
void retro_set_environment(retro_environment_t e)
{
	static const struct retro_variable vars[] = {
		{ "neogeo_machine", "Machine; arcade|console" },
		{ "neogeo_sound_rate", "Sound rate; 32000|22050|44100" },
		{ 0, 0 },
	};
	env = e;
	env(RETRO_ENVIRONMENT_SET_VARIABLES, (void *)vars);
}
void retro_set_video_refresh(retro_video_refresh_t f) { video_out = f; }
void retro_set_audio_sample(retro_audio_sample_t f) { (void)f; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t f) { audio_out = f; }
void retro_set_input_poll(retro_input_poll_t f) { input_poll = f; }
void retro_set_input_state(retro_input_state_t f) { input_state = f; }
void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
void retro_init(void) {}
void retro_deinit(void) {}
void retro_get_system_info(struct retro_system_info *i)
{
	memset(i, 0, sizeof(*i));
	i->library_name = "RetroPod Neo Geo"; i->library_version = "1"; i->valid_extensions = "zip";
	i->need_fullpath = i->block_extract = true;
}
void retro_get_system_av_info(struct retro_system_av_info *i)
{
	memset(i, 0, sizeof(*i));
	i->geometry.base_width = i->geometry.max_width = WIDTH;
	i->geometry.base_height = i->geometry.max_height = HEIGHT;
	i->geometry.aspect_ratio = 4 / 3.f;
	i->timing.fps = FPS; i->timing.sample_rate = conf.sample_rate;
}

bool retro_load_game(const struct retro_game_info *g)
{
	enum retro_pixel_format f = RETRO_PIXEL_FORMAT_RGB565;
	const char *system = 0, *cache = 0;
	char near[512];
	if (!g || !g->path || !env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &f)) return false;
	env(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system);
	if (!env(RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY, &cache) || !cache) {
		const char *slash = strrchr(g->path, '/');
		snprintf(near, sizeof(near), "%.*s/neogeo-cache", slash ? (int)(slash - g->path) : 1, slash ? g->path : ".");
		cache = near;
	}
	int rate = atoi(option("neogeo_sound_rate"));
	conf.sample_rate = rate >= 11025 && rate <= 55555 ? rate : 32000;
	conf.sound = 1; conf.raster = 1;
	home = !strcmp(option("neogeo_machine"), "console");
	if (!game_load(g->path, system ? system : ".", cache, home)) return false;
	init_video();
	memset(battery, 0, sizeof(battery));
	reset();
	uint8_t *scratch = malloc(0x80000);
	if (!scratch) return false;
	cursor_t c = { scratch, scratch + 0x80000 };
	state(&c, STWRITE);
	state_bytes = (size_t)(c.at - scratch + 15) & ~(size_t)15;
	free(scratch);
	struct retro_audio_buffer_status_callback cb = { buffer_status };
	env(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &cb);
	started = false; loaded = true;
	return true;
}
bool retro_load_game_special(unsigned t, const struct retro_game_info *g, size_t n) { (void)t; (void)g; (void)n; return false; }
void retro_unload_game(void) { if (loaded) game_unload(); loaded = false; }
void retro_reset(void) { reset(); }
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void *retro_get_memory_data(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? battery : 0; }
size_t retro_get_memory_size(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? sizeof(battery) : 0; }
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned i, bool e, const char *c) { (void)i; (void)e; (void)c; }
