# Builds TrimuiUpdate_Probe.zip, an update package for the stock firmware that
# reads the hardware setup and writes it to the SD card. It changes nothing else.
CROSS_COMPILE ?= arm-linux-gnueabi-
TrimuiUpdate_Probe.zip: updater regdump
	zip -q $@ updater regdump
regdump: regdump.c
	$(CROSS_COMPILE)gcc -Os -static -marm -march=armv5te -mfloat-abi=soft $< -o $@
	$(CROSS_COMPILE)strip $@
