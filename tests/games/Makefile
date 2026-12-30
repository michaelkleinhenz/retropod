# Small test games for the emulator cores. Needs gcc-m68k-linux-gnu, cc65 and FONT, the folder with font8x8.h.
all: genesis.md tg16.pce
genesis.md: genesis.c genesis.s genesis.ld
	m68k-linux-gnu-gcc -m68000 -Os -w -ffreestanding -nostdlib -fno-pic -no-pie -static -Wl,--build-id=none -I$(FONT) -T genesis.ld genesis.s genesis.c -o genesis.elf
	m68k-linux-gnu-objcopy -O binary --pad-to 0x20000 genesis.elf $@
	rm genesis.elf
tg16.pce: tg16.s tg16.cfg
	ca65 tg16.s -o tg16.o && ld65 -C tg16.cfg tg16.o -o $@ && rm tg16.o
