/* PICO-8 carts as a libretro core, around FAKE-08's machine: buttons, picture, saves, states.
 * GPL-2.0-or-later */
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
extern "C" {
#include "libretro.h"
}
#include "vm.h"
#include "PicoRam.h"
#include "Audio.h"
#include "Input.h"
#include "cart.h"
#include "host.h"
#include "hostVmShared.h"
#include "filehelpers.h"
#include "lua.h"
#include "lauxlib.h"
#include "pico8.h"

#define MENU "__FAKE08-DEFAULT.p8"
#define SETTINGS "__FAKE08-SETTINGS.p8"
#define EXPORT extern "C" RETRO_API
enum { SIZE = 128, RATE = 22050, LUA_ROOM = 2048 * 1024 };

int pico8_skip;
static retro_environment_t env;
static retro_video_refresh_t video_out;
static retro_audio_sample_batch_t audio_out;
static retro_input_poll_t input_poll;
static retro_input_state_t input_state;
static Host *host;
static PicoRam *ram;
static Audio *audio;
static Vm *vm;
static uint8_t held, taken;	/* buttons now, and when the cart last looked */
static bool buffer_low;
static int samples_owed, skipped, unsaved;
static uint8_t saved_data[256];
static uint16_t colours[144], pixels[SIZE * SIZE];
static std::string save_dir;

static void fail(const char *fmt, ...)
{
	char text[256];
	va_list ap;
	va_start(ap, fmt); vsnprintf(text, sizeof(text), fmt, ap); va_end(ap);
	for (char *c = text; *c; c++) if (*c == '\n') *c = ' ';
	retro_message_ext m = { text, 3000, 1, RETRO_LOG_ERROR, RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION, -1 };
	env(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &m);
}

/* ---------------------------------------------------------------- what the machine asks its host for */
Host::Host(int, int) {}
void Host::oneTimeSetup(Audio *) {}
void Host::oneTimeCleanup() {}
void Host::setTargetFps(int) {}
void Host::changeStretch() {}
void Host::forceStretch(StretchOption) {}
void Host::waitForTargetFps() {}
void Host::drawFrame(uint8_t *, uint8_t *, uint8_t) {}
bool Host::shouldFillAudioBuff() { return false; }
void *Host::getAudioBufferPointer() { return nullptr; }
size_t Host::getAudioBufferSize() { return 0; }
void Host::playFilledAudioBuffer() {}
bool Host::shouldQuit() { return false; }
bool Host::shouldRunMainLoop() { return true; }
std::vector<std::string> Host::listcarts() { return {}; }
std::vector<std::string> Host::listdirs() { return {}; }
std::string Host::customBiosLua() { return ""; }
std::string Host::getCartDirectory() { return _cartDirectory; }
void Host::overrideLogFilePrefix(const char *p) { _logFilePrefix = p; }
size_t Host::getFileContents(std::string, char *) { return 0; }
void Host::writeBufferToFile(std::string, char *, size_t) {}

InputState_t Host::scanInput()
{
	uint8_t down = held & ~taken;	/* a cart with 30 frames looks only every other time and must not miss a press */
	taken = held;
	return InputState_t { down, held, 0, 0, 0, false, "" };
}

/* What a cart keeps between two plays. The name comes from the cart, so take only harmless letters */
std::string Host::getCartDataFile(std::string key)
{
	for (char &c : key) if (!isalnum((unsigned char)c) && c != '-' && c != '_') c = '_';
	return save_dir + "/pico-8/" + key + ".txt";
}
std::string Host::getCartDataFileContents(std::string key) { return get_file_contents(getCartDataFile(key)); }
void Host::saveCartData(std::string key, std::string contents)
{
	const std::string file = getCartDataFile(key), fresh = file + ".new";
	mkdir((save_dir + "/pico-8").c_str(), 0755);
	FILE *f = fopen(fresh.c_str(), "wb");
	if (!f) return;
	bool ok = fwrite(contents.data(), 1, contents.size(), f) == contents.size();
	ok = !fflush(f) && !fsync(fileno(f)) && ok;
	if (!fclose(f) && ok && !rename(fresh.c_str(), file.c_str())) sync();	/* on FAT the renamed file has size 0 on the card until then */
	memcpy(saved_data, ram->data + 0x5e00, sizeof(saved_data));
}

/* The power switch gives no warning: write changes soon, but not in the middle of a burst of them */
static void save_data(bool now)
{
	static uint8_t last[256];
	const uint8_t *d = ram->data + 0x5e00;
	if (!vm->_currentCartdataKey.length() || !memcmp(d, saved_data, sizeof(saved_data))) { unsaved = 0; return; }
	const bool calm = !memcmp(d, last, sizeof(last));
	memcpy(last, d, sizeof(last));
	if (now || calm || ++unsaved > 4) { host->saveCartData(vm->_currentCartdataKey, vm->getSerializedCartData()); unsaved = 0; }
}

/* ---------------------------------------------------------------- running */
static void open_machine()
{
	host = new Host();
	ram = new PicoRam();
	audio = new Audio(ram);
	vm = new Vm(host, ram, nullptr, nullptr, audio);
	host->setUpPaletteColors();
	Color *c = host->GetPaletteColors();
	for (int i = 0; i < 144; i++) colours[i] = (c[i].Red & 0xf8) << 8 | (c[i].Green & 0xfc) << 3 | c[i].Blue >> 3;
	sound_reset();
	/* Everything there now is part of the machine and need not go into a state */
	lua_State *L = vm->_luaState;
	lua_getglobal(L, "eris"); lua_getfield(L, -1, "init_persist_all");
	if (lua_pcall(L, 0, 0, 0) != LUA_OK) { fprintf(stderr, "PICO-8: %s\n", lua_tostring(L, -1)); lua_pop(L, 1); }
	lua_pop(L, 1);
}
static void close_machine()
{
	if (!vm) return;
	vm->CloseCart();
	delete vm; delete host;	/* the machine deletes the memory and the sound */
	vm = 0; audio = 0; ram = 0; host = 0;
}
static bool on_menu() { return !vm->_loadedCart || vm->_loadedCart->FullCartPath == MENU || vm->_loadedCart->FullCartPath == SETTINGS; }

/* What went wrong, in the words of Lua, without its remarks about the place: [string "x=1..."]:12: */
static std::string reason()
{
	lua_getglobal(vm->_luaState, "__last_error");
	const char *s = lua_tostring(vm->_luaState, -1);
	std::string t = s ? s : vm->_cartLoadError;
	lua_pop(vm->_luaState, 1);
	while (!t.compare(0, 8, "[string ")) {
		const size_t end = t.find("\"]:");
		if (end == std::string::npos) break;
		const size_t colon = t.find(": ", end + 3);
		if (colon == std::string::npos) break;
		t.erase(0, colon + 2);
	}
	return t;
}

static bool start_cart(const std::string &path)
{
	std::string dir = getDirectory(path);
	if (!dir.empty()) host->setCartDirectory(dir);
	vm->QueueCartChange(path);
	for (int i = 0; i < 4 && vm->_cartChangeQueued; i++) vm->Step();
	return !on_menu() && vm->_cartLoadError.empty();
}

static void draw_picture()
{
	static uint32_t pair[256];
	const uint8_t *fb = vm->GetPicoInteralFb(), *map = vm->GetScreenPaletteMap(), mode = ram->drawState.drawMode;
	uint16_t pal[16];
	for (int i = 0; i < 16; i++) pal[i] = colours[map[i] & 0x8f];
	for (int i = 0; i < 256; i++) pair[i] = pal[i & 15] | (uint32_t)pal[i >> 4] << 16;
	if (!mode) {
		uint32_t *o = (uint32_t *)pixels;
		for (int i = 0; i < SIZE * SIZE / 2; i++) o[i] = pair[fb[i]];
		return;
	}
	for (int y = 0; y < SIZE; y++) for (int x = 0; x < SIZE; x++) {	/* stretched, mirrored, turned */
		int u = x, v = y;
		switch (mode) {
		case 1: u = x / 2; break;
		case 2: v = y / 2; break;
		case 3: u = x / 2; v = y / 2; break;
		case 5: u = x < 64 ? x : 127 - x; break;
		case 6: v = y < 64 ? y : 127 - y; break;
		case 7: u = x < 64 ? x : 127 - x; v = y < 64 ? y : 127 - y; break;
		case 129: u = 127 - x; break;
		case 130: v = 127 - y; break;
		case 131: case 134: u = 127 - x; v = 127 - y; break;
		case 133: u = y; v = 127 - x; break;
		case 135: u = 127 - y; v = x; break;
		}
		const uint8_t b = fb[v * 64 + u / 2];
		pixels[y * SIZE + x] = pal[u & 1 ? b >> 4 : b & 15];
	}
}

EXPORT void retro_run()
{
	static const struct { uint8_t id, button; } map[] = {
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, 0 }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, 1 }, { RETRO_DEVICE_ID_JOYPAD_UP, 2 }, { RETRO_DEVICE_ID_JOYPAD_DOWN, 3 },
		{ RETRO_DEVICE_ID_JOYPAD_A, 4 }, { RETRO_DEVICE_ID_JOYPAD_Y, 4 }, { RETRO_DEVICE_ID_JOYPAD_B, 5 }, { RETRO_DEVICE_ID_JOYPAD_X, 5 },
		{ RETRO_DEVICE_ID_JOYPAD_START, 6 },
	};
	static int16_t sound[2 * (RATE / 60 + 2)];
	static unsigned frames;

	input_poll();
	const unsigned pad = (uint16_t)input_state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK);
	held = 0;
	for (auto &m : map) if (pad >> m.id & 1) held |= 1 << m.button;
	taken &= held;

	pico8_skip = buffer_low && skipped < 4;	/* PICO-8 itself draws less often when a cart is slow */
	skipped = pico8_skip ? skipped + 1 : 0;
	vm->Step();
	if (on_menu()) {	/* the cart has stopped, and FAKE-08 would show its own menu */
		const std::string why = reason();
		if (!why.empty()) fail("The cart stopped: %s", why.c_str());
		env(RETRO_ENVIRONMENT_SHUTDOWN, 0);
	}

	samples_owed += RATE;
	const int n = samples_owed / 60;
	samples_owed %= 60;
	sound_make(audio, sound, n);
	audio_out(sound, n);
	if (!pico8_skip) draw_picture();
	video_out(pico8_skip ? 0 : pixels, SIZE, SIZE, SIZE * 2);
	if (!(++frames % 30)) save_data(false);
}

/* ---------------------------------------------------------------- states */
/* The cart's own world goes through Eris, the rest is copied. The size on paper is fixed, because
 * the frontend asks for it once; what a cart really uses stands in front. */
typedef struct {
	char magic[4]; uint32_t version, lua, cart_len;
	int32_t target_fps, frame_count, paused;
	char key[68], cart[256];
} head_t;

static size_t rest_size() { return sizeof(PicoRam) + sizeof(audioState_t) + sound_state(0, 0); }
EXPORT size_t retro_serialize_size() { return sizeof(head_t) + rest_size() + LUA_ROOM; }

EXPORT bool retro_serialize(void *data, size_t size)
{
	lua_State *L = vm->_luaState;
	head_t h = {};
	if (size < retro_serialize_size() || on_menu()) return false;
	const int top = lua_gettop(L);
	lua_getglobal(L, "eris"); lua_getfield(L, -1, "persist_all");
	size_t len = 0;
	const char *s = 0;
	if (lua_pcall(L, 0, 1, 0) == LUA_OK) s = lua_tolstring(L, -1, &len);
	else fprintf(stderr, "PICO-8 state: %s\n", lua_tostring(L, -1));
	const std::string cart = vm->CurrentCartFilename(), key = vm->_currentCartdataKey;
	const bool ok = s && len <= LUA_ROOM && cart.size() < sizeof(h.cart) && key.size() < sizeof(h.key);
	if (ok) {
		memcpy(h.magic, "P8ST", 4); h.version = 1; h.lua = len;
		h.target_fps = vm->_targetFps; h.frame_count = vm->_picoFrameCount; h.paused = vm->_pauseMenu;
		strcpy(h.key, key.c_str()); strcpy(h.cart, cart.c_str());
		uint8_t *p = (uint8_t *)data;
		memcpy(p, &h, sizeof(h)); p += sizeof(h);
		memcpy(p, ram->data, sizeof(PicoRam)); p += sizeof(PicoRam);
		memcpy(p, &audio->_audioState, sizeof(audioState_t)); p += sizeof(audioState_t);
		p += sound_state(p, 0);
		memcpy(p, s, len);	/* the rest of the room stays as the frontend left it */
	}
	lua_settop(L, top);
	return ok;
}

EXPORT bool retro_unserialize(const void *data, size_t size)
{
	head_t h;
	if (size < sizeof(h)) return false;
	memcpy(&h, data, sizeof(h));
	if (memcmp(h.magic, "P8ST", 4) || h.version != 1 || h.lua > LUA_ROOM || size < sizeof(h) + rest_size() + h.lua) return false;
	h.key[sizeof(h.key) - 1] = h.cart[sizeof(h.cart) - 1] = 0;
	save_data(true);
	if (vm->CurrentCartFilename() != h.cart && !start_cart(h.cart)) return false;	/* a game of several carts */

	const uint8_t *p = (const uint8_t *)data + sizeof(h);
	lua_State *L = vm->_luaState;
	const int top = lua_gettop(L);
	lua_getglobal(L, "eris"); lua_getfield(L, -1, "restore_all");
	lua_pushlstring(L, (const char *)p + rest_size(), h.lua);
	const bool ok = lua_pcall(L, 1, 0, 0) == LUA_OK;
	if (!ok) fprintf(stderr, "PICO-8 state: %s\n", lua_tostring(L, -1));
	else {
		lua_pushliteral(L, "__PICO8_SANDBOX"); lua_getglobal(L, "__cart_sandbox"); lua_rawset(L, LUA_REGISTRYINDEX);
		memcpy(ram->data, p, sizeof(PicoRam)); p += sizeof(PicoRam);
		memcpy(&audio->_audioState, p, sizeof(audioState_t)); p += sizeof(audioState_t);
		sound_state(0, p);
		vm->_targetFps = h.target_fps; vm->_picoFrameCount = h.frame_count; vm->_pauseMenu = h.paused; audio->_paused = h.paused;
		vm->_currentCartdataKey = h.key;
		held = taken = 0;
	}
	lua_settop(L, top);
	return ok;
}

/* ---------------------------------------------------------------- libretro */
static void buffer_status(bool active, unsigned, bool underrun) { buffer_low = active && underrun; }
EXPORT void retro_set_environment(retro_environment_t f) { env = f; }
EXPORT void retro_set_video_refresh(retro_video_refresh_t f) { video_out = f; }
EXPORT void retro_set_audio_sample(retro_audio_sample_t) {}
EXPORT void retro_set_audio_sample_batch(retro_audio_sample_batch_t f) { audio_out = f; }
EXPORT void retro_set_input_poll(retro_input_poll_t f) { input_poll = f; }
EXPORT void retro_set_input_state(retro_input_state_t f) { input_state = f; }
EXPORT void retro_set_controller_port_device(unsigned, unsigned) {}
EXPORT unsigned retro_api_version() { return RETRO_API_VERSION; }
EXPORT void retro_init() {}
EXPORT void retro_deinit() {}
EXPORT void retro_get_system_info(retro_system_info *i)
{
	memset(i, 0, sizeof(*i));
	i->library_name = "RetroPod PICO-8"; i->library_version = "1"; i->valid_extensions = "p8|png"; i->need_fullpath = true;
}
EXPORT void retro_get_system_av_info(retro_system_av_info *i)
{
	memset(i, 0, sizeof(*i));
	i->geometry.base_width = i->geometry.max_width = i->geometry.base_height = i->geometry.max_height = SIZE;
	i->geometry.aspect_ratio = 1; i->timing.fps = 60; i->timing.sample_rate = RATE;
}
EXPORT bool retro_load_game(const retro_game_info *g)
{
	retro_pixel_format f = RETRO_PIXEL_FORMAT_RGB565;
	const char *dir = 0;
	if (!g || !g->path || !env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &f)) return false;
	save_dir = env(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &dir) && dir ? dir : ".";
	open_machine();
	char full[4096];
	if (!start_cart(realpath(g->path, full) ? full : g->path)) {
		fail("This cart does not work: %s", vm->_cartLoadError.empty() ? "it holds no program." : reason().c_str());
		close_machine();
		return false;
	}
	memcpy(saved_data, ram->data + 0x5e00, sizeof(saved_data));
	held = taken = 0; samples_owed = skipped = unsaved = 0;
	retro_audio_buffer_status_callback cb = { buffer_status };
	env(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &cb);
	return true;
}
EXPORT bool retro_load_game_special(unsigned, const retro_game_info *, size_t) { return false; }
EXPORT void retro_unload_game() { if (vm) { save_data(true); close_machine(); } }
EXPORT void retro_reset() { vm->QueueCartChange(vm->CurrentCartFilename()); }
EXPORT unsigned retro_get_region() { return RETRO_REGION_NTSC; }
EXPORT void *retro_get_memory_data(unsigned) { return 0; }
EXPORT size_t retro_get_memory_size(unsigned) { return 0; }
EXPORT void retro_cheat_reset() {}
EXPORT void retro_cheat_set(unsigned, bool, const char *) {}
