/* Loads a Neo Geo game. The console has 64 MB of memory, some games are larger than that. So
 * the first start turns the zip file into plain files in the cache folder of the card, ready
 * for drawing, and every start maps those into memory: Linux then reads what the game really
 * uses, and drops what it has not used for long. GPL-2.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "neo.h"

static jmp_buf failed;
static char folder[512];	/* cache folder of this game */

/* ---------------------------------------------------------------- large blocks */
static struct { void *p; size_t size; int id; bool empty; } bigs[24];

static void big_path(char *s, size_t n, int id) { snprintf(s, n, "%s/%d.tmp", folder, id); }

void *big_malloc(size_t size)
{
	static int id;
	char path[560];
	if (size < 65536) return malloc(size);
	for (size_t i = 0; i < sizeof(bigs) / sizeof(*bigs); i++) {
		if (bigs[i].p) continue;
		big_path(path, sizeof(path), ++id);
		int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
		if (fd < 0) return 0;
		void *p = MAP_FAILED;
		/* All the space at once: writing to a mapped file on a full card would end the program */
		if (!ftruncate(fd, size)) p = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		close(fd);
		if (p == MAP_FAILED) { unlink(path); return 0; }
		bigs[i].p = p; bigs[i].size = size; bigs[i].id = id; bigs[i].empty = true;
		return p;
	}
	return 0;
}

static void big_close(int i, const char *keep_as)
{
	char path[560], to[560];
	munmap(bigs[i].p, bigs[i].size);
	bigs[i].p = 0;
	big_path(path, sizeof(path), bigs[i].id);
	if (!keep_as) { unlink(path); return; }
	snprintf(to, sizeof(to), "%s/%s", folder, keep_as);
	if (rename(path, to)) longjmp(failed, 1);
}

void big_free(void *p)
{
	if (!p) return;
	for (size_t i = 0; i < sizeof(bigs) / sizeof(*bigs); i++) if (bigs[i].p == p) { big_close(i, 0); return; }
	free(p);
}

void big_fail(void) { longjmp(failed, 1); }

void *big_memset(void *p, int c, size_t n)
{
	for (size_t i = 0; i < sizeof(bigs) / sizeof(*bigs); i++)
		if (bigs[i].p == p && bigs[i].empty) { bigs[i].empty = false; if (!c) return p; }
	return memset(p, c, n);
}

/* ---------------------------------------------------------------- GnGeo's loader */
#define malloc big_malloc
#define free big_free
#undef memset
#define memset big_memset
#define exit(x) longjmp(failed, 1)
#define printf(...) ((void)0)
#include "roms.c"
#undef malloc
#undef free
#undef memset
#undef exit
#undef printf

static int percent_from, percent_to, percent_total, percent_said;
static void phase(int from, int to, int total) { percent_from = from; percent_to = to; percent_total = total; }
void gn_update_pbar(int pos)
{
	int p = percent_from + (int)((int64_t)pos * (percent_to - percent_from) / (percent_total ? percent_total : 1));
	if (p != percent_said) say(percent_said = p, "Getting ready. Only the first time.");
}

void gn_init_pbar(char *name, int size) { (void)name; phase(60, 70, size); }	/* decryption */
void gn_terminate_pbar(void) {}

extern const uint8_t neo_drivers[], neo_drivers_end[], neo_cmc42[], neo_cmc50[], neo_data_end[];

void *res_load_data(char *name)
{
	const uint8_t *from = strstr(name, "cmc42") ? neo_cmc42 : neo_cmc50, *to = from == neo_cmc42 ? neo_cmc50 : neo_data_end;
	void *p = malloc(to - from);
	if (p) memcpy(p, from, to - from);
	return p;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static const uint8_t *driver_read(const uint8_t *p, ROM_DEF *d)
{
	memset(d, 0, sizeof(*d));
	memcpy(d->name, p, 32); memcpy(d->parent, p + 32, 32); memcpy(d->longname, p + 64, 128);
	d->year = le32(p + 192);
	for (int i = 0; i < 10; i++) d->romsize[i] = le32(p + 196 + 4 * i);
	d->nb_romfile = le32(p + 236);
	p += 240;
	for (unsigned i = 0; i < d->nb_romfile; i++, p += 49) {
		memcpy(d->rom[i].filename, p, 32);
		d->rom[i].region = p[32]; d->rom[i].src = le32(p + 33); d->rom[i].dest = le32(p + 37);
		d->rom[i].size = le32(p + 41); d->rom[i].crc = le32(p + 45);
	}
	return p;
}

/* The checksums of the files in a zip */
static int zip_sums(const char *path, uint32_t *sum, int max)
{
	int n = 0;
	struct stat st;
	int fd = open(path, O_RDONLY);
	if (fd < 0) return 0;
	if (fstat(fd, &st) || st.st_size < 22) { close(fd); return 0; }
	uint8_t *z = mmap(0, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
	close(fd);
	if (z == MAP_FAILED) return 0;
	for (long e = st.st_size - 22; e >= 0 && e > st.st_size - 66000; e--) {
		if (le32(z + e) != 0x06054b50) continue;
		uint32_t at = le32(z + e + 16);
		while (n < max && at + 46 <= (uint32_t)st.st_size && le32(z + at) == 0x02014b50) {
			sum[n++] = le32(z + at + 16);
			at += 46 + (z[at + 28] | z[at + 29] << 8) + (z[at + 30] | z[at + 31] << 8) + (z[at + 32] | z[at + 33] << 8);
		}
		break;
	}
	munmap(z, st.st_size);
	return n;
}

/* Which game a zip is. Its checksums tell, whatever the file is called. */
static bool identify(const char *zip, ROM_DEF *best)
{
	static ROM_DEF d;
	uint32_t sum[64];
	int n = zip_sums(zip, sum, 64), best_score = 0;
	const char *file = strrchr(zip, '/'); file = file ? file + 1 : zip;
	const char *dot = strrchr(file, '.');
	size_t len = dot ? (size_t)(dot - file) : strlen(file);
	for (const uint8_t *p = neo_drivers; p < neo_drivers_end;) {
		p = driver_read(p, &d);
		if (!strcmp(d.name, "neogeo") || !d.nb_romfile) continue;
		int hits = 0;
		for (unsigned i = 0; i < d.nb_romfile; i++)
			for (int j = 0; j < n; j++) if (sum[j] == d.rom[i].crc) { hits++; break; }
		int score = hits * 1000 / (int)d.nb_romfile * 2 + (strlen(d.name) == len && !strncasecmp(d.name, file, len));
		if (score > best_score) { best_score = score; *best = d; }
	}
	return best_score > 0;
}

/* ---------------------------------------------------------------- BIOS */
static PKZIP *open_bios(const char *dir, const char *zip)
{
	char path[600];
	snprintf(path, sizeof(path), "%s/neogeo.zip", dir);
	if (!access(path, R_OK)) return gn_open_zip(path);
	const char *slash = strrchr(zip, '/');
	snprintf(path, sizeof(path), "%.*sneogeo.zip", slash ? (int)(slash - zip) + 1 : 0, zip);
	return access(path, R_OK) ? 0 : gn_open_zip(path);
}

static bool bios_part(PKZIP *z, ROM_REGION *r, unsigned size, const char *const *names)
{
	for (; *names; names++) {
		r->p = gn_unzip_file_malloc(z, *names, 0, &r->size);
		if (r->p && r->size == size) return true;
		free(r->p); r->p = 0;
	}
	return false;
}

static bool load_bios(GAME_ROMS *r, const char *dir, const char *zip, bool home)
{
	static const char *const zoom[] = { "000-lo.lo", 0 }, *const fix[] = { "sfix.sfix", "sfix.sfx", "sm1.sfix", 0 };
	static const char *const arcade[] = { "sp-s2.sp1", "sp-s.sp1", "sp-e.sp1", "usa_2slt.bin", "sp-u2.sp1", "asia-s3.rom", "sp1.jipan.1024", "vs-bios.rom", "sp-j2.sp1", 0 };
	static const char *const console[] = { "neo-epo.bin", "aes-bios.bin", "neo-po.bin", 0 };
	ROM_REGION lo = { 0 };
	PKZIP *z = open_bios(dir, zip);
	if (!z) { say(-1, "Neo Geo games need neogeo.zip in the bios folder on the card."); return false; }
	bool ok = bios_part(z, &lo, 0x10000, zoom) || bios_part(z, &lo, 0x20000, zoom);
	memory.ng_lo = lo.p;
	if (ok && !r->bios_sfix.p) ok = bios_part(z, &r->bios_sfix, 0x20000, fix);
	if (ok && !r->bios_m68k.p) ok = bios_part(z, &r->bios_m68k, 0x20000, home ? console : arcade) || bios_part(z, &r->bios_m68k, 0x20000, home ? arcade : console);
	gn_close_zip(z);
	if (!ok) say(-1, "neogeo.zip in the bios folder lacks a file.");
	return ok;
}

/* ---------------------------------------------------------------- the prepared game */
#define VERSION 1
typedef struct {
	char magic[4]; uint32_t version, zip_size, zip_time;
	uint32_t size[16], flags;
	int32_t fix_bank_type, has_banks, bank_offset[64];
	uint8_t scramble[8]; uint32_t random_address;
	char name[32];
} info_t;
static info_t info;

#define REGIONS 9
static const char *const region_file[REGIONS] = { "program", "sound", "tiles", "letters", "samples-a", "samples-b", "tiles-used", "letters-used", "system" };
static ROM_REGION *region(GAME_ROMS *r, int i)
{
	ROM_REGION *t[REGIONS] = { &r->cpu_m68k, &r->cpu_z80, &r->tiles, &r->game_sfix, &r->adpcma, &r->adpcmb, &r->spr_usage, &r->gfix_usage, &r->bios_m68k };
	return t[i];
}
static int region_fd[REGIONS] = { -1, -1, -1, -1, -1, -1, -1, -1, -1 };

static void info_path(char *s, size_t n) { snprintf(s, n, "%s/ready", folder); }

static void clean_folder(void)
{
	char path[800];
	struct dirent *e;
	info_path(path, sizeof(path)); unlink(path);	/* first: from here on the rest is not complete */
	DIR *d = opendir(folder);
	while (d && (e = readdir(d))) if (e->d_name[0] != '.') { snprintf(path, sizeof(path), "%s/%s", folder, e->d_name); unlink(path); }
	if (d) closedir(d);
}

static void game_patches(GAME_ROMS *r, const char *name)	/* setup_misc_patch() of GnGeo's emu.c */
{
	uint16_t *w = (uint16_t *)r->cpu_m68k.p;
	if (!strcmp(name, "ssideki")) w[0x2240 / 2] = 0x4e71;
	if (!strcmp(name, "mslugx")) {	/* protection */
		static const uint16_t at[] = { 0x3bdc, 0x3bde, 0x3be0, 0x3c0c, 0x3c0e, 0x3c10, 0x3c36, 0x3c38 };
		for (unsigned i = 0; i + 3 < r->cpu_m68k.size / 2; i++)
			if (w[i] == 0x0243 && w[i + 1] == 0x0001 && w[i + 2] == 0x6600) w[i + 2] = w[i + 3] = 0x4e71;
		for (int i = 0; i < 8; i++) w[at[i] / 2] = 0x4e71;
	}
}

static PKZIP *open_parent(const char *zip, const char *parent)
{
	char path[600];
	const char *slash = strrchr(zip, '/');
	snprintf(path, sizeof(path), "%.*s%s.zip", slash ? (int)(slash - zip) + 1 : 0, zip, parent);
	return access(path, R_OK) ? 0 : gn_open_zip(path);
}

static bool prepare(GAME_ROMS *r, const char *zip, const struct stat *st)
{
	static ROM_DEF d;
	static PKZIP *z, *parent;
	int total = 0;

	if (!identify(zip, &d)) { say(-1, "This is not a Neo Geo game the emulator knows."); return false; }
	mkdir(folder, 0755);
	clean_folder();
	memset(r, 0, sizeof(*r)); memset(&info, 0, sizeof(info));
	percent_said = -1; phase(0, 1, 1); gn_update_pbar(0);
	z = parent = 0;
	if (setjmp(failed)) {
		int e = errno;
		for (size_t i = 0; i < sizeof(bigs) / sizeof(*bigs); i++) if (bigs[i].p) big_close(i, 0);
		clean_folder(); rmdir(folder);
		say(-1, e == ENOSPC ? "The card is full. A Neo Geo game needs its size again, unpacked." : "The game could not be prepared.");
		return false;
	}
	if (!(z = gn_open_zip((char *)zip))) { say(-1, "The game file cannot be read."); return false; }
	if (strcmp(d.parent, "neogeo")) parent = open_parent(zip, d.parent);

	r->info.name = d.name; r->info.longname = d.longname; r->info.year = d.year;
	allocate_region(&r->cpu_m68k, d.romsize[REGION_MAIN_CPU_CARTRIDGE], REGION_MAIN_CPU_CARTRIDGE);
	if (!d.romsize[REGION_AUDIO_CPU_CARTRIDGE] && d.romsize[REGION_AUDIO_CPU_ENCRYPTED]) {
		allocate_region(&r->cpu_z80c, 0x80000, REGION_AUDIO_CPU_ENCRYPTED);
		allocate_region(&r->cpu_z80, 0x90000, REGION_AUDIO_CPU_CARTRIDGE);
	} else allocate_region(&r->cpu_z80, d.romsize[REGION_AUDIO_CPU_CARTRIDGE], REGION_AUDIO_CPU_CARTRIDGE);
	allocate_region(&r->tiles, d.romsize[REGION_SPRITES], REGION_SPRITES);
	allocate_region(&r->game_sfix, d.romsize[REGION_FIXED_LAYER_CARTRIDGE], REGION_FIXED_LAYER_CARTRIDGE);
	allocate_region(&r->gfix_usage, r->game_sfix.size >> 5, REGION_GAME_FIX_USAGE);
	allocate_region(&r->adpcma, d.romsize[REGION_AUDIO_DATA_1], REGION_AUDIO_DATA_1);
	allocate_region(&r->adpcmb, d.romsize[REGION_AUDIO_DATA_2], REGION_AUDIO_DATA_2);
	if (d.romsize[REGION_MAIN_CPU_BIOS]) {
		r->info.flags |= HAS_CUSTOM_CPU_BIOS;
		allocate_region(&r->bios_m68k, d.romsize[REGION_MAIN_CPU_BIOS], REGION_MAIN_CPU_BIOS);
	}
	iloadbuf = malloc(LOAD_BUF_SIZE);
	if (!iloadbuf) longjmp(failed, 1);

	for (unsigned i = 0; i < d.nb_romfile; i++) total += d.rom[i].size;
	phase(0, 60, total); read_counter = 0;
	for (unsigned i = 0; i < d.nb_romfile; i++) {
		struct romfile *f = &d.rom[i];
		if (f->region == REGION_AUDIO_CPU_BIOS || f->region == REGION_FIXED_LAYER_BIOS) continue;
		if (load_region(z, r, f->region, f->src, f->dest, f->size, f->crc, f->filename) &&
		    (!parent || load_region(parent, r, f->region, f->src, f->dest, f->size, f->crc, f->filename)) &&
		    f->region != REGION_MAIN_CPU_BIOS) {
			for (size_t j = 0; j < sizeof(bigs) / sizeof(*bigs); j++) if (bigs[j].p) big_close(j, 0);
			clean_folder(); rmdir(folder);
			if (strcmp(d.parent, "neogeo") && !parent) say(-1, "This game also needs %s.zip in the same folder.", d.parent);
			else say(-1, "The game's zip file lacks %s.", f->filename);
			return false;
		}
	}
	free(iloadbuf); iloadbuf = 0;
	gn_close_zip(z);
	if (parent) gn_close_zip(parent);

	bool one_set = !r->adpcmb.size;	/* early boards have two separate sets of samples */
	if (one_set) r->adpcmb = r->adpcma;
	memory.nb_of_tiles = r->tiles.size >> 7;
	init_roms(r);			/* decrypts */
	phase(70, 99, r->tiles.size >> 7);
	allocate_region(&r->spr_usage, 0x20000, REGION_SPR_USAGE);
	for (uint32_t i = 0; i < 0x80000; i++) {
		uint32_t use = i < r->tiles.size >> 7 ? (uint32_t)convert_roms_tile(r->tiles.p, i) : (uint32_t)TILE_INVISIBLE << (i & 15) * 2;
		((uint32_t *)r->spr_usage.p)[i >> 4] |= use;
		if (!(i & 4095) && i < r->tiles.size >> 7) gn_update_pbar(i);
	}
	convert_all_char(r->game_sfix.p, r->game_sfix.size, r->gfix_usage.p);
	game_patches(r, d.name);
	if (one_set) { r->adpcmb.p = 0; r->adpcmb.size = 0; }

	for (int i = 0; i < REGIONS; i++) {
		ROM_REGION *g = region(r, i);
		size_t j;
		info.size[i] = g->p ? g->size : 0;
		if (!g->p) continue;
		for (j = 0; j < sizeof(bigs) / sizeof(*bigs) && bigs[j].p != g->p; j++) {}
		if (j < sizeof(bigs) / sizeof(*bigs)) { msync(g->p, g->size, MS_SYNC); big_close(j, region_file[i]); }
		else {
			char path[560];
			snprintf(path, sizeof(path), "%s/%s", folder, region_file[i]);
			FILE *f = fopen(path, "wb");
			if (!f) longjmp(failed, 1);
			bool ok = fwrite(g->p, 1, g->size, f) == g->size;
			if (fclose(f) || !ok) longjmp(failed, 1);
			free(g->p);
		}
		g->p = 0; g->size = 0;
	}
	for (size_t i = 0; i < sizeof(bigs) / sizeof(*bigs); i++) if (bigs[i].p) big_close(i, 0);
	memcpy(info.magic, "NEOG", 4); info.version = VERSION;
	info.zip_size = st->st_size; info.zip_time = st->st_mtime;
	info.flags = r->info.flags; info.fix_bank_type = neogeo_fix_bank_type;
	info.has_banks = memory.bksw_unscramble && memory.bksw_offset;
	if (info.has_banks) { memcpy(info.scramble, memory.bksw_unscramble, 7); memcpy(info.bank_offset, memory.bksw_offset, sizeof(info.bank_offset)); }
	info.random_address = memory.sma_rng_addr;
	snprintf(info.name, sizeof(info.name), "%s", d.name);
	sync();		/* the pictures must be on the card before the file that says so */
	char path[560];
	info_path(path, sizeof(path));
	FILE *f = fopen(path, "wb");
	if (!f) longjmp(failed, 1);
	bool ok = fwrite(&info, sizeof(info), 1, f) == 1;
	fflush(f); fsync(fileno(f));
	if (fclose(f) || !ok) longjmp(failed, 1);
	sync();
	say(100, "Getting ready. Only the first time.");
	return true;
}

static bool is_prepared(const struct stat *st)
{
	char path[560];
	struct stat s;
	info_path(path, sizeof(path));
	FILE *f = fopen(path, "rb");
	bool ok = f && fread(&info, sizeof(info), 1, f) == 1;
	if (f) fclose(f);
	ok = ok && !memcmp(info.magic, "NEOG", 4) && info.version == VERSION && info.zip_size == (uint32_t)st->st_size && info.zip_time == (uint32_t)st->st_mtime;
	for (int i = 0; ok && i < REGIONS; i++) {
		if (!info.size[i]) continue;
		snprintf(path, sizeof(path), "%s/%s", folder, region_file[i]);
		ok = !stat(path, &s) && s.st_size == (off_t)info.size[i];
	}
	return ok;
}

static bool map_game(GAME_ROMS *r)
{
	const size_t page = sysconf(_SC_PAGESIZE);
	memset(r, 0, sizeof(*r));
	for (int i = 0; i < REGIONS; i++) {
		char path[560];
		ROM_REGION *g = region(r, i);
		size_t size = info.size[i], room = i == 4 || i == 5 ? 0x1000000 + page : 0;	/* the sound chip may read beyond the end */
		if (!size) continue;
		snprintf(path, sizeof(path), "%s/%s", folder, region_file[i]);
		int fd = open(path, O_RDONLY);
		if (fd < 0) return false;
		void *p = room > size ? mmap(0, room, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : 0;
		if (p == MAP_FAILED) return false;
		p = mmap(p, size, PROT_READ, MAP_SHARED | (p ? MAP_FIXED : 0), fd, 0);
		if (p == MAP_FAILED) return false;
		if (i == 0 && mmap(p, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd, 0) == MAP_FAILED) return false;	/* the vectors change */
		g->p = p; g->size = size;
		region_fd[i] = fd;
	}
	if (!r->adpcmb.p) r->adpcmb = r->adpcma;
	r->info.name = info.name; r->info.flags = info.flags;
	neogeo_fix_bank_type = info.fix_bank_type;
	memory.bksw_unscramble = info.has_banks ? info.scramble : 0;
	memory.bksw_offset = info.has_banks ? info.bank_offset : 0;
	memory.sma_rng_addr = info.random_address;
	return true;
}

static long ahead_left;
static int ahead_region;
static off_t ahead_at;

bool game_load(const char *zip, const char *bios_dir, const char *cache_dir, bool home)
{
	GAME_ROMS *r = &memory.rom;
	struct stat st;
	char line[128];
	if (stat(zip, &st)) { say(-1, "The game file cannot be read."); return false; }
	snprintf(folder, sizeof(folder), "%s", cache_dir); mkdir(folder, 0755);
	const char *file = strrchr(zip, '/'); file = file ? file + 1 : zip;
	const char *dot = strrchr(file, '.');
	snprintf(folder, sizeof(folder), "%s/%.*s", cache_dir, dot ? (int)(dot - file) : (int)strlen(file), file);

	memset(&memory, 0, sizeof(memory));
	{	/* before the long wait */
		GAME_ROMS t = { 0 };
		if (!load_bios(&t, bios_dir, zip, home)) return false;
		free(t.bios_m68k.p); free(t.bios_sfix.p); free(memory.ng_lo); memory.ng_lo = 0;
	}
	if (!is_prepared(&st) && !prepare(r, zip, &st)) return false;
	if (!map_game(r)) { say(-1, "The prepared game cannot be read."); game_unload(); return false; }
	if (!load_bios(r, bios_dir, zip, home)) { game_unload(); return false; }
	convert_all_char(r->bios_sfix.p, 0x20000, memory.fix_board_usage);
	memory.nb_of_tiles = r->tiles.size >> 7;
	memory.fix_game_usage = r->gfix_usage.p;
	memcpy(memory.game_vector, r->cpu_m68k.p, 0x80);
	memcpy(r->cpu_m68k.p, r->bios_m68k.p, 0x80);

	ahead_left = 0; ahead_region = 0; ahead_at = 0;
	FILE *f = fopen("/proc/meminfo", "r");
	while (f && fgets(line, sizeof(line), f)) sscanf(line, "MemAvailable: %ld", &ahead_left);
	if (f) fclose(f);
	ahead_left = (ahead_left - 8192) * 1024;
	return true;
}

void game_read_ahead(void)
{
	static const uint8_t order[] = { 0, 1, 3, 6, 2, 4, 5 };
	const size_t step = 65536;
	while (ahead_region < (int)sizeof(order) && ahead_left > 0) {
		int i = order[ahead_region];
		if (region_fd[i] < 0 || ahead_at >= (off_t)info.size[i]) { ahead_region++; ahead_at = 0; continue; }
		readahead(region_fd[i], ahead_at, step);
		ahead_at += step; ahead_left -= step;
		return;
	}
}

void game_unload(void)
{
	GAME_ROMS *r = &memory.rom;
	const size_t page = sysconf(_SC_PAGESIZE);
	for (int i = 0; i < REGIONS; i++) {
		if (region_fd[i] < 0) continue;
		ROM_REGION *g = region(r, i);
		if (g->p) munmap(g->p, (i == 4 || i == 5) && info.size[i] < 0x1000000 + page ? 0x1000000 + page : info.size[i]);
		g->p = 0;
		close(region_fd[i]); region_fd[i] = -1;
	}
	if (!(info.size[8])) free(r->bios_m68k.p);
	free(r->bios_sfix.p); free(memory.ng_lo);
	memset(r, 0, sizeof(*r)); memory.ng_lo = 0;
}
