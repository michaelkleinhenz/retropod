#!/bin/bash
# Builds the RetroPod SD image for the TrimUI Model S.
# Usage: scripts/build.sh BUILD_DIR
# BUILD_DIR must hold the unpacked sources listed below.
set -euo pipefail
LINUX=linux-6.18.71 UBOOT=u-boot-2026.07 BUSYBOX=busybox-1_36_1 TINYALSA=tinyalsa-2.0.0
STB=stb LIBYAML=libyaml GPSP=gpsp PICODRIVE=picodrive PCE=beetle-pce-fast-libretro
GAMBATTE=gambatte-libretro FCEUMM=libretro-fceumm SNES=snes9x2005 SNES_LIGHT=snes9x2002
GNGEO=gngeo FAKE08=fake-08
TOP=$(cd "$(dirname "$0")/.." && pwd)
BOARD=$TOP/board/trimui-model-s
W=$(cd "${1:?build directory missing}" && pwd)
OUT=$W/out; ROOT=$W/initramfs
export CROSS_COMPILE=${CROSS_COMPILE:-arm-linux-gnueabi-}
J=-j$(nproc)
CF="-Os -marm -march=armv5te -mfloat-abi=soft -Wall"
rm -rf "${ROOT:?}"
mkdir -p "$OUT/cores" "$ROOT"/{bin,sbin,dev,proc,sys,tmp,mnt,games,system,etc/retropod,lib,share/starter}

# U-Boot
cd "$W/$UBOOT"
make -s lctech_pi_f1c200s_defconfig
scripts/kconfig/merge_config.sh -m .config "$BOARD/uboot.fragment" >/dev/null
make -s olddefconfig && make -s $J
cp u-boot-sunxi-with-spl.bin "$OUT/"

# BusyBox and tools
cd "$W/$BUSYBOX"
make -s ARCH=arm defconfig >/dev/null
sed -i -e 's/.*CONFIG_STATIC .*/CONFIG_STATIC=y/' -e 's/.*CONFIG_STATIC is.*/CONFIG_STATIC=y/' \
	-e 's/^CONFIG_TC=y/# CONFIG_TC is not set/' \
	-e 's|^CONFIG_EXTRA_CFLAGS=.*|CONFIG_EXTRA_CFLAGS="-marm -march=armv5te -mfloat-abi=soft"|' .config
(yes '' || true) | make -s ARCH=arm oldconfig >/dev/null
make -s ARCH=arm $J busybox 2>/dev/null
cp busybox "$ROOT/bin/busybox"; ln -sf busybox "$ROOT/bin/sh"
${CROSS_COMPILE}gcc $CF "$TOP/probe/regdump.c" -o "$ROOT/bin/regdump"
{ echo 'static const unsigned char font8x8[2048] = {'
  sed -n '/FONTDATAMAX, 0 }, {/,/^}/p' "$W/$LINUX/lib/fonts/font_8x8.c" | grep -o '^[[:space:]]*0x[0-9a-f]*,'
  echo '};'; } >"$W/font8x8.h"
${CROSS_COMPILE}gcc $CF -O2 -I"$W" "$BOARD/system/fbtest.c" -o "$ROOT/bin/fbtest"
TA="$W/$TINYALSA"
patch -d "$TA" -p1 -N -r - -s <"$TOP/app/patches/tinyalsa-sync-ptr.patch" >/dev/null || true
grep -q 'stale copy' "$TA/src/pcm.c"
TAS="$TA/src/limits.c $TA/src/mixer.c $TA/src/mixer_hw.c $TA/src/pcm.c $TA/src/pcm_hw.c $TA/src/snd_card_plugin.c"
${CROSS_COMPILE}gcc $CF -w -I"$TA/include" "$BOARD/system/tone.c" $TAS -o "$ROOT/bin/tone"
${CROSS_COMPILE}gcc $CF -w -I"$TA/include" "$TA/utils/tinymix.c" $TAS -o "$ROOT/bin/tinymix"
${CROSS_COMPILE}strip "$ROOT"/bin/{regdump,fbtest,tone,tinymix}
${CROSS_COMPILE}gcc $CF "$BOARD/system/gamespart.c" -o "$ROOT/bin/gamespart"
${CROSS_COMPILE}strip "$ROOT/bin/gamespart"
install -m 755 "$BOARD/system/soundtest" "$ROOT/bin/soundtest"
install -m 755 "$BOARD/system/init" "$ROOT/init"
install -m 755 "$BOARD/system/savelog" "$BOARD/system/usbdrive" "$BOARD/system/update" "$ROOT/bin/"
VERSION=$(git -C "$TOP" log -1 --format='%cd %h' --date=format:%Y-%m-%d 2>/dev/null || date +%Y-%m-%d)
echo "$VERSION" >"$ROOT/etc/retropod/version"
echo 'export PATH=/bin:/sbin; echo "RetroPod service shell. savelog writes a report to the card."' >"$ROOT/etc/profile"

# Emulator cores. They stay on the card and are loaded from there.
patch -d "$W/$GPSP" -p1 -N -r - -s <"$TOP/cores/gpsp/rom-cache.patch" >/dev/null || true
grep -q 'rom_cache_size = gamepak_size' "$W/$GPSP/cpu_threaded.c"
make -s -C "$W/$GPSP" platform=miyoo CC=${CROSS_COMPILE}gcc AR=${CROSS_COMPILE}ar $J \
	SHARED="-shared -Wl,--version-script=link.T -Wl,--no-undefined" 2>/dev/null
[ -f "$W/$PICODRIVE/cpu/cyclone/Cyclone.s" ] || # 68000 core in ARM assembler, written by a generator that runs here
	make -s -C "$W/$PICODRIVE/cpu/cyclone" CC=gcc CXX=g++ CONFIG_FILE=../cyclone_config.h HAVE_ARMv6=0 >/dev/null 2>&1
make -s -C "$W/$PICODRIVE" -f Makefile.libretro platform=miyoo CC=${CROSS_COMPILE}gcc AR=${CROSS_COMPILE}ar $J \
	SHARED="-shared -Wl,--no-undefined" LIBM=-lm >/dev/null 2>&1
make -s -C "$W/$PCE" platform=miyoo CC=${CROSS_COMPILE}gcc CXX=${CROSS_COMPILE}gcc AR=${CROSS_COMPILE}ar $J \
	SHARED="-shared -Wl,--no-undefined -Wl,--version-script=link.T -Wl,--no-as-needed -lm" >/dev/null 2>&1
core() { # FOLDER MAKEFILE [VARIABLE=VALUE ...]: all of these know the "miyoo" handheld, which has the same processor
	local d=$1 m=$2; shift 2
	make -s -C "$W/$d" -f "$m" platform=miyoo CC="${CROSS_COMPILE}gcc -static-libgcc" \
		CXX="${CROSS_COMPILE}g++ -static-libgcc" LD="${CROSS_COMPILE}g++ -static-libgcc" AR=${CROSS_COMPILE}ar $J "$@" >"$W/$d.log" 2>&1 ||
		{ tail -n 20 "$W/$d.log"; exit 1; }
}
core $GAMBATTE Makefile.libretro SHARED="-shared -static-libstdc++ -static-libgcc -Wl,--no-undefined -Wl,--version-script=libgambatte/libretro/link.T"
core $FCEUMM Makefile.libretro
core $SNES Makefile SHARED="-shared -static-libgcc -Wl,--version-script=link.T" fpic=-fPIC
core $SNES_LIGHT Makefile
mkdir -p "$W/neogeo-core"
make -s -C "$TOP/cores/neogeo" GNGEO="$W/$GNGEO" PICODRIVE="$W/$PICODRIVE" OBJ="$W/neogeo-core" OUT="$OUT/cores/neogeo_libretro.so" $J >"$W/neogeo-core.log" 2>&1 ||
	{ tail -n 20 "$W/neogeo-core.log"; exit 1; }
make -s -C "$TOP/cores/pico8" FAKE08="$W/$FAKE08" OBJ="$W/pico8-core" OUT="$OUT/cores/pico8_libretro.so" $J >"$W/pico8-core.log" 2>&1 ||
	{ tail -n 20 "$W/pico8-core.log"; exit 1; }
cp "$W/$GPSP/gpsp_libretro.so" "$W/$PICODRIVE/picodrive_libretro.so" "$W/$PCE/mednafen_pce_fast_libretro.so" \
	"$W/$GAMBATTE/gambatte_libretro.so" "$W/$FCEUMM/fceumm_libretro.so" "$W/$SNES/snes9x2005_libretro.so" \
	"$W/$SNES_LIGHT/snes9x2002_libretro.so" "$OUT/cores/"
if ${CROSS_COMPILE}readelf -d "$OUT"/cores/*.so | grep NEEDED | grep -vE '\[(libc\.so\.6|libm\.so\.6|ld-linux\.so\.3)\]'; then
	echo "a core needs a library that is not in the firmware" >&2; exit 1
fi
${CROSS_COMPILE}strip --strip-unneeded "$OUT"/cores/*.so

# Launcher and player, with the C library they and the cores share
make -s -C "$TOP/app" O="$W/app" STB="$W/$STB" LIBYAML="$W/$LIBYAML" TINYALSA="$TA"
install -m 755 "$W/app/retropod" "$W/app/retropod-play" "$ROOT/bin/"
${CROSS_COMPILE}strip "$ROOT/bin/retropod" "$ROOT/bin/retropod-play"
install -m 644 "$TOP/app/systems.yaml" "$ROOT/etc/retropod/"
for l in ld-linux.so.3 libc.so.6 libm.so.6; do cp -L "$(${CROSS_COMPILE}gcc -print-file-name=$l)" "$ROOT/lib/$l"; done
${CROSS_COMPILE}strip --strip-unneeded "$ROOT"/lib/lib*.so.6

# What a new card starts with: instructions and empty folders, no games
cp -r "$TOP/demo/card/." "$ROOT/share/starter/"
mkdir -p "$ROOT/share/starter"/{roms,art,bios}

# Linux, with the root filesystem built in
cd "$W/$LINUX"
mkdir -p .retropod-applied	# remembers them, as a later patch may change the lines of an earlier one
for p in "$BOARD"/linux/patches/*.patch; do
	done=.retropod-applied/$(basename "$p")
	if [ -f "$done" ]; then
		cmp -s "$p" "$done" || { echo "patch has changed, unpack Linux anew: $p"; exit 1; }
		continue
	elif patch -p1 -N --dry-run -s <"$p" >/dev/null; then patch -p1 -s <"$p"
	else patch -p1 -R --dry-run -s <"$p" >/dev/null || { echo "patch does not apply: $p"; exit 1; }
	fi
	cp "$p" "$done"
done
cp -r "$BOARD/linux/drivers" .
cp "$BOARD/suniv-f1c200s-trimui-model-s.dts" arch/arm/boot/dts/allwinner/
export ARCH=arm
make -s sunxi_defconfig
cat >"$W/initramfs.list" <<L
dir /dev 755 0 0
nod /dev/console 600 0 0 c 5 1
nod /dev/null 666 0 0 c 1 3
L
cp "$BOARD/linux.fragment" "$W/linux.fragment"
echo "CONFIG_INITRAMFS_SOURCE=\"$ROOT $W/initramfs.list\"" >>"$W/linux.fragment"
scripts/kconfig/merge_config.sh -m .config "$W/linux.fragment" >/dev/null
make -s olddefconfig
make -s $J zImage allwinner/suniv-f1c200s-trimui-model-s.dtb
cp arch/arm/boot/zImage "$OUT/zImage"
cp arch/arm/boot/dts/allwinner/suniv-f1c200s-trimui-model-s.dtb "$OUT/model-s.dtb"

# The same as one file, which RetroPod installs itself when it finds it on the GAMES drive
rm -rf "$W/update"; mkdir -p "$W/update"
cp -r "$OUT/zImage" "$OUT/model-s.dtb" "$OUT/cores" "$BOARD/system/READ ME.txt" "$W/update/"
printf 'board=trimui-model-s\nversion=%s\n' "$VERSION" >"$W/update/version.txt"
cd "$W/update"
find . -type f ! -name SHA256SUMS | sed 's|^\./||' | sort | tr '\n' '\0' | xargs -0 sha256sum >SHA256SUMS
rm -f "$OUT/retropod-update.zip"; zip -q -r "$OUT/retropod-update.zip" .

# SD image: U-Boot at 8 KiB, a 60 MiB system partition at 1 MiB, then GAMES,
# which grows to the size of the card on first start
cd "$OUT"
rm -f fat.img games.img retropod.img
truncate -s 60M fat.img && mkfs.vfat -F 32 -s 1 -n SYSTEM -h 2048 fat.img >/dev/null
mcopy -s -i fat.img zImage model-s.dtb cores "$BOARD/system/READ ME.txt" ::
START=$(((1 + 60) * 2048))
SIZE=$("$TOP/scripts/mkgames.py" "$ROOT/share/starter" games.img $START)
truncate -s $(((START + SIZE) * 512)) retropod.img
printf 'label: dos\nstart=2048, size=122880, type=c, bootable\nstart=%d, size=%d, type=c\n' $START $SIZE | sfdisk -q retropod.img
dd if=u-boot-sunxi-with-spl.bin of=retropod.img bs=1024 seek=8 conv=notrunc status=none
dd if=fat.img of=retropod.img bs=1M seek=1 conv=notrunc status=none
dd if=games.img of=retropod.img bs=1M seek=61 conv=notrunc,sparse status=none
rm -f fat.img games.img; ls -l . cores
