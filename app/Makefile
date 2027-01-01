# Launcher and player. Needs STB, LIBYAML and, for the device, TINYALSA source folders.
#   make HOST=1                      development build for this computer
#   make CROSS_COMPILE=arm-linux-... device build
#   BOARD=rg-sp                      for the Anbernic RG SP, otherwise for the TrimUI Model S
CC = $(CROSS_COMPILE)gcc
O ?= build
CFLAGS += -O2 -Wall -Wextra -Wno-unused-function -I$(STB) -I$(LIBYAML)/include -I$(O) \
	-DYAML_DECLARE_STATIC -DYAML_VERSION_STRING='"0.2.5"' -DYAML_VERSION_MAJOR=0 -DYAML_VERSION_MINOR=2 -DYAML_VERSION_PATCH=5
COMMON = src/ui.c src/gfx.c src/audio.c src/menu.c src/power.c src/kms.c $(O)/fonts.c
YAML = $(addprefix $(LIBYAML)/src/,api.c loader.c parser.c reader.c scanner.c)
ifeq ($(BOARD),rg-sp)
CFLAGS += -DBOARD_RG_SP
endif
ifdef HOST
CFLAGS += -DHOST -g
else
CFLAGS += -I$(TINYALSA)/include
ifeq ($(BOARD),rg-sp)
CFLAGS += -marm -march=armv7-a -mfpu=neon-vfpv4 -mtune=cortex-a53 -mfloat-abi=hard
else
CFLAGS += -marm -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft
endif
COMMON += $(addprefix $(TINYALSA)/src/,limits.c mixer.c mixer_hw.c pcm.c pcm_hw.c snd_card_plugin.c)
endif

all: $(O)/retropod $(O)/retropod-play

$(O)/fonts.c: fonts/BarlowSemiCondensed-Medium.ttf fonts/BarlowSemiCondensed-SemiBold.ttf fonts/BarlowSemiCondensed-ExtraBoldItalic.ttf
	mkdir -p $(O)
	( for f in "text Medium" "bold SemiBold" "title ExtraBoldItalic"; do set -- $$f; echo "const unsigned char font_$$1[] = {"; \
	  od -An -v -tu1 fonts/BarlowSemiCondensed-$$2.ttf | sed 's/  */,/g; s/^,//; s/$$/,/'; echo "};"; done ) > $@

$(O)/retropod: src/launcher.c src/splash.c src/usb.c src/art.c src/favorites.c src/resume.c src/library.c $(COMMON) $(wildcard src/*.h)
	$(CC) $(CFLAGS) src/launcher.c src/splash.c src/usb.c src/art.c src/favorites.c src/resume.c src/library.c $(YAML) $(COMMON) -o $@ $(LDFLAGS) -ldl -lpthread -lm

$(O)/retropod-play: src/player.c src/resume.c src/stretch.c $(COMMON) $(wildcard src/*.h)
	$(CC) $(CFLAGS) src/player.c src/resume.c src/stretch.c $(COMMON) -o $@ $(LDFLAGS) -ldl -lpthread -lm
.PHONY: all
