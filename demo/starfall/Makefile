# Needs gcc-arm-none-eabi. FONT is the folder with the generated font8x8.h.
starfall.gba: starfall.c start.s gba.ld
	arm-none-eabi-gcc -O2 -mcpu=arm7tdmi -mthumb -mthumb-interwork -ffreestanding -nostdlib -I$(FONT) -T gba.ld start.s starfall.c -lgcc -o starfall.elf
	arm-none-eabi-objcopy -O binary starfall.elf $@
	rm starfall.elf
