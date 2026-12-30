/*
 * bench CORE ROM FRAMES [OPTION=VALUE ...]: time per emulated frame. GPL-2.0-or-later
 * Under "qemu-system-arm -icount shift=0" one nanosecond is one instruction.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include "libretro.h"
static char **opt; static int nopt; static retro_audio_buffer_status_callback_t status;
static unsigned frames_shown;
static void lg(enum retro_log_level l, const char *f, ...) { (void)l; (void)f; }
static bool env(unsigned c, void *d)
{
	switch (c) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *(int *)d == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)d = true; return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)d = "/tmp"; return true;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)d)->log = lg; return true;
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)d = false; return true;
	case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK: status = d ? ((struct retro_audio_buffer_status_callback *)d)->callback : 0; return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: { struct retro_variable *v = d; size_t n = strlen(v->key); v->value = 0;
		for (int i = 0; i < nopt; i++) if (!strncmp(opt[i], v->key, n) && opt[i][n] == '=') v->value = opt[i] + n + 1; return v->value; }
	}
	return false;
}
static void video(const void *d, unsigned w, unsigned h, size_t p) { (void)w; (void)h; (void)p; frames_shown += d != 0; }
static void one(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t batch(const int16_t *d, size_t n) { (void)d; return n; }
static void poll_(void) {}
static int16_t in(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int main(int c, char **v)
{
	void *h = dlopen(v[1], RTLD_NOW); int n = atoi(v[3]); opt = v + 4; nopt = c - 4;
	if (!h) { puts(dlerror()); return 1; }
#define F(ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))dlsym(h, "retro_" #name)
	F(void, set_environment, retro_environment_t); F(void, set_video_refresh, retro_video_refresh_t);
	F(void, set_audio_sample, retro_audio_sample_t); F(void, set_audio_sample_batch, retro_audio_sample_batch_t);
	F(void, set_input_poll, retro_input_poll_t); F(void, set_input_state, retro_input_state_t);
	F(void, init, void); F(void, run, void); F(bool, load_game, const struct retro_game_info *);
	F(void, get_system_info, struct retro_system_info *);
	struct retro_system_info si = { 0 }; struct retro_game_info g = { .path = v[2] };
	get_system_info(&si); set_environment(env); set_video_refresh(video); set_audio_sample(one); set_audio_sample_batch(batch);
	set_input_poll(poll_); set_input_state(in); init();
	if (!si.need_fullpath) { FILE *f = fopen(v[2], "rb"); fseek(f, 0, SEEK_END); g.size = ftell(f); rewind(f); void *b = malloc(g.size); if (fread(b, 1, g.size, f) != g.size) return 1; g.data = b; }
	if (!load_game(&g)) { puts("load failed"); return 1; }
	for (int i = 0; i < 60; i++) run();
	double t = now(); for (int i = 0; i < n; i++) run(); t = (now() - t) / n;
	if (status) { double k = now(); for (int i = 0; i < n; i++) { status(true, 10, true); run(); } k = (now() - k) / n; printf("%s: %.2f per frame, %.2f with frameskip\n", si.library_name, t, k); }
	else printf("%s: %.2f per frame\n", si.library_name, t);
	F(size_t, serialize_size, void); F(bool, serialize, void *, size_t);
	double k = now(); size_t z = serialize_size(); double m = now(); void *b = malloc(z); memset(b, 0, z); double p = now(); bool ok = serialize(b, z);
	printf("  state: %zu bytes, asking for the size %.2f, saving %.2f, %s\n", z, m - k, now() - p, ok ? "ok" : "failed");
	return 0;
}
