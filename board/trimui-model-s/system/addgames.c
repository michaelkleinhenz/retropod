/*
 * addgames DISK: adds a second FAT32 partition over the free rest of the card.
 * Does nothing unless the card has exactly the RetroPod boot partition.
 * Exit status 0: partition added, 1: nothing to do or not possible. GPL-2.0-or-later
 */
#include <fcntl.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

int main(int argc, char **argv)
{
	uint8_t mbr[512], *p1 = mbr + 446, *p2 = p1 + 16;
	uint64_t bytes = 0;
	int fd = argc == 2 ? open(argv[1], O_RDWR) : -1;

	if (fd < 0 || pread(fd, mbr, 512, 0) != 512 || ioctl(fd, BLKGETSIZE64, &bytes)) { perror("addgames"); return 1; }
	if (mbr[510] != 0x55 || mbr[511] != 0xaa || p1[4] != 0x0c || get32(p1 + 8) != 2048) { fprintf(stderr, "addgames: not a RetroPod card\n"); return 1; }
	for (int i = 0; i < 48; i++) if (p2[i]) { fprintf(stderr, "addgames: card already has more partitions\n"); return 1; }
	uint64_t start = (get32(p1 + 8) + (uint64_t)get32(p1 + 12) + 2047) / 2048 * 2048, sectors = bytes / 512;
	if (sectors > 0xffffffffu) sectors = 0xffffffffu;
	if (sectors < start + 131072) { fprintf(stderr, "addgames: less than 64 MB free\n"); return 1; }
	memcpy(p2, "\0\xfe\xff\xff\x0c\xfe\xff\xff", 8);
	put32(p2 + 8, start);
	put32(p2 + 12, sectors - start);
	if (pwrite(fd, mbr, 512, 0) != 512 || fsync(fd)) { perror("addgames"); return 1; }
	if (ioctl(fd, BLKRRPART)) { perror("addgames: reading the new table"); return 1; }
	return 0;
}
