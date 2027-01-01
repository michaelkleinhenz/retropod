/*
 * gamespart DISK: gives the GAMES partition the whole rest of the card.
 *
 * The SD image carries a small FAT32 file system whose allocation tables are
 * already large enough for 32 GB or more. Growing it only takes new sizes in the
 * partition table and boot sector: no file is touched and it takes no time.
 * Only file systems marked "RETROPOD" by scripts/mkgames.py are changed.
 *
 * Exit status 0: nothing left to do, 2: partition added, needs formatting,
 * 1: error. GPL-2.0-or-later
 */
#include <fcntl.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static uint32_t get(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); }
static int fd;
static int rd(uint64_t s, uint8_t *b) { return pread(fd, b, 512, s * 512) == 512; }
static int wr(uint64_t s, const uint8_t *b) { return pwrite(fd, b, 512, s * 512) == 512 && !fsync(fd); }

int main(int argc, char **argv)
{
	uint8_t mbr[512], bs[512], info[512], *p1 = mbr + 446, *p2 = p1 + 16;
	uint64_t bytes = 0, sectors, start;
	int used = 0;

	fd = argc == 2 ? open(argv[1], O_RDWR) : -1;
	if (fd < 0 || !rd(0, mbr) || ioctl(fd, BLKGETSIZE64, &bytes)) { perror("gamespart"); return 1; }
	if (mbr[510] != 0x55 || mbr[511] != 0xaa || p1[4] != 0x0c || get(p1 + 8, 4) != 2048) { fprintf(stderr, "gamespart: not a RetroPod card\n"); return 1; }
	sectors = bytes / 512;
	if (sectors > 0xffffffffu) sectors = 0xffffffffu;
	for (int i = 0; i < 48; i++) used |= p2[i];

	if (!used) {	/* a card from before the image had a games partition */
		start = (get(p1 + 8, 4) + (uint64_t)get(p1 + 12, 4) + 2047) / 2048 * 2048;
		if (sectors < start + 131072) { fprintf(stderr, "gamespart: less than 64 MB free\n"); return 1; }
		memcpy(p2, "\0\xfe\xff\xff\x0c\xfe\xff\xff", 8);
		put32(p2 + 8, start);
		put32(p2 + 12, sectors - start);
		if (!wr(0, mbr)) { perror("gamespart"); return 1; }
		ioctl(fd, BLKRRPART);
		return 2;
	}

	start = get(p2 + 8, 4);
	for (int i = 16; i < 48; i++) if (p2[i]) return 0;	/* more partitions behind it: hands off */
	if (!start || start >= sectors || !rd(start, bs) || memcmp(bs + 3, "RETROPOD", 8) || get(bs + 11, 2) != 512) return 0;
	uint32_t spc = bs[13], reserved = get(bs + 14, 2), fats = bs[16], fat = get(bs + 36, 4), old = get(bs + 32, 4);
	uint32_t data = reserved + fats * fat, backup = get(bs + 50, 2), infosec = get(bs + 48, 2);
	if (!spc || !fat || data >= old) return 0;
	uint64_t most = data + ((uint64_t)fat * 128 - 2) * spc, total = sectors - start;
	if (total > most) total = most;
	total = data + (total - data) / spc * spc;
	if (total <= old) return 0;

	/* Partition first: larger than its file system is harmless if power fails in between */
	put32(p2 + 12, total);
	if (!wr(0, mbr)) { perror("gamespart"); return 1; }
	uint32_t more = (total - data) / spc - (old - data) / spc;
	if (rd(start + infosec, info) && get(info, 4) == 0x41615252) {
		uint32_t n = get(info + 488, 4);
		if (n != 0xffffffffu) put32(info + 488, n + more);
		if (!wr(start + infosec, info)) { perror("gamespart"); return 1; }
	}
	put32(bs + 32, total);
	if ((backup && !wr(start + backup, bs)) || !wr(start, bs)) { perror("gamespart"); return 1; }
	if (ioctl(fd, BLKRRPART)) { perror("gamespart: reading the new table"); return 1; }
	printf("games partition now %u MB\n", (unsigned)(total / 2048));
	return 0;
}
