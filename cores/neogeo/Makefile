# Neo Geo core for ARMv5. make GNGEO=dir PICODRIVE=dir OBJ=dir CROSS_COMPILE=... OUT=file.so
# Sources used: GnGeo (video, memory, protection, sound chip, zip), PicoDrive (Cyclone, DrZ80, zlib).
CC = $(CROSS_COMPILE)gcc
S = $(GNGEO)/src
P = $(PICODRIVE)
HERE = $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
CPU = -marm -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft
DEF = -DHAVE_LIBZ -DHAVE_MMAP -DPROCESSOR_ARM -DUSE_CYCLONE -DUSE_DRZ80
CFLAGS = -O2 -fPIC -fomit-frame-pointer -ffunction-sections -fdata-sections -ffast-math -fno-strict-aliasing $(CPU) $(DEF) \
	-I$(HERE)sdl -I$(HERE) -I$(HERE)../../app/src -I$(S) -I$(OBJ)/cyclone -I$(P)/cpu/DrZ80 -I$(P)/zlib
OWN = libretro.o game.o cpu68k.o cpuz80.o sound.o
THEIRS = video.o memory.o pd4990a.o unzip.o crypt.o neoboot.o mame_layer.o ym2610.o
ZLIB = inflate.o inffast.o inftrees.o adler32.o crc32.o zutil.o uncompr.o
ALL = $(addprefix $(OBJ)/,$(OWN) $(THEIRS) $(ZLIB) data.o video_arm.o Cyclone.o drz80.o)

$(OUT): $(ALL) $(HERE)link.T
	$(CC) $(CPU) -shared -static-libgcc -Wl,--no-undefined -Wl,--gc-sections -Wl,-z,noexecstack -Wl,--version-script=$(HERE)link.T $(ALL) -lm -o $@

$(addprefix $(OBJ)/,$(OWN)): $(OBJ)/%.o: $(HERE)%.c $(HERE)neo.h $(OBJ)/cyclone/Cyclone.s
	$(CC) $(CFLAGS) -Wall -Wextra $(if $(filter game.o,$(@F)),-w) -c $< -o $@
$(OBJ)/neoboot.o $(OBJ)/mame_layer.o: $(OBJ)/%.o: $(S)/%.c $(HERE)big.h
	$(CC) $(CFLAGS) -w -include $(HERE)quiet.h -include $(HERE)big.h -c $< -o $@
$(OBJ)/neocrypt.inc: $(S)/neocrypt.c
	mkdir -p $(OBJ)
	sed 's/^static void neogeo_gfx_decrypt(/static void neogeo_gfx_decrypt_plain(/' $< >$@
$(OBJ)/crypt.o: $(HERE)crypt.c $(OBJ)/neocrypt.inc $(HERE)big.h $(HERE)neo.h
	$(CC) $(CFLAGS) -I$(OBJ) -w -include $(HERE)quiet.h -c $< -o $@
$(OBJ)/ym2610.o: $(S)/ym2610/ym2610.c
	$(CC) $(CFLAGS) -w -include $(HERE)quiet.h -c $< -o $@
$(OBJ)/%.o: $(S)/%.c
	$(CC) $(CFLAGS) -w -include $(HERE)quiet.h -c $< -o $@
$(OBJ)/%.o: $(P)/zlib/%.c
	$(CC) $(CFLAGS) -w -c $< -o $@
$(OBJ)/video_arm.o: $(S)/video_arm.s
	$(CC) $(CPU) -c $< -o $@
$(OBJ)/drz80.o: $(P)/cpu/DrZ80/drz80.S
	$(CC) $(CPU) -fPIC -I$(P) -c $< -o $@
$(OBJ)/data.o: $(HERE)data.S $(OBJ)/data/drivers.bin
	$(CC) $(CPU) -Wa,-I$(OBJ)/data -c $< -o $@
$(OBJ)/data/drivers.bin: $(GNGEO)/gngeo.dat/gngeo_data.zip
	mkdir -p $(OBJ)/data
	cd $(OBJ)/data && unzip -qo $(abspath $<) 'rom/*' && LC_ALL=C cat rom/*.drv >drivers.bin

# Cyclone is written by a generator that runs here; PicoDrive's own copy has other settings
$(OBJ)/cyclone/Cyclone.s: $(HERE)cyclone_config.h
	mkdir -p $(OBJ)
	rm -rf $(OBJ)/cyclone && cp -r $(P)/cpu/cyclone $(OBJ)/cyclone
	cp $< $(OBJ)/cyclone_config.h
	cd $(OBJ)/cyclone && unset CFLAGS CXXFLAGS LDFLAGS && $(MAKE) -s clean && $(MAKE) -s CC=gcc CXX=g++ CONFIG_FILE=../cyclone_config.h >/dev/null 2>&1
$(OBJ)/Cyclone.o: $(OBJ)/cyclone/Cyclone.s
	$(CC) $(CPU) -c $< -o $@
