#!/bin/bash
# Builds the RetroPod SD image and the update.
# Usage: scripts/build.sh BUILD_DIR [trimui-model-s | anbernic-rg-sp]
# BUILD_DIR must hold the unpacked sources listed here and in board/*/build.sh. Use one for each
# device: what has been built for one processor does not run on the other.
set -euo pipefail
BUSYBOX=busybox-1_36_1 TINYALSA=tinyalsa-2.0.0
STB=stb LIBYAML=libyaml GPSP=gpsp PICODRIVE=picodrive PCE=beetle-pce-fast-libretro
GAMBATTE=gambatte-libretro FCEUMM=libretro-fceumm SNES=snes9x2005 SNES_LIGHT=snes9x2002
GNGEO=gngeo FAKE08=fake-08
TOP=$(cd "$(dirname "$0")/.." && pwd)
NAME=${2:-trimui-model-s} COMMON=$TOP/board/common
BOARD=$TOP/board/$NAME
W=$(cd "${1:?build directory missing}" && pwd)
OUT=$W/out; ROOT=$W/initramfs
J=-j$(nproc)
# CROSS_COMPILE, PROCESSOR (compiler options), LIBRETRO (how the emulators call it), LOADER, APP_BOARD,
# SYSTEM_MB, GAMES_GB (as large as the partition can get), KERNEL, DTB, and build_boot, build_tools, build_cores, build_kernel
. "$BOARD/board.conf"
. "$BOARD/build.sh"
export CROSS_COMPILE
CF="-Os $PROCESSOR -Wall"
rm -rf "${ROOT:?}"
mkdir -p "$OUT/cores" "$ROOT"/{bin,sbin,dev,proc,sys,tmp,mnt,games,system,etc/retropod,lib,share/starter}

apply_patches() { # FOLDER: into the current one
	local p done
	mkdir -p .retropod-applied	# remembers them, as a later patch may change the lines of an earlier one
	for p in "$1"/*.patch; do
		done=.retropod-applied/$(basename "$p")
		if [ -f "$done" ]; then
			cmp -s "$p" "$done" || { echo "patch has changed, unpack the sources anew: $p"; exit 1; }
			continue
		elif patch -p1 -N --dry-run -s <"$p" >/dev/null; then patch -p1 -s <"$p"
		else patch -p1 -R --dry-run -s <"$p" >/dev/null || { echo "patch does not apply: $p"; exit 1; }
		fi
		cp "$p" "$done"
	done
}
build_boot

# BusyBox and tools
cd "$W/$BUSYBOX"
make -s ARCH=arm defconfig >/dev/null
sed -i -e 's/.*CONFIG_STATIC .*/CONFIG_STATIC=y/' -e 's/.*CONFIG_STATIC is.*/CONFIG_STATIC=y/' \
	-e 's/^CONFIG_TC=y/# CONFIG_TC is not set/' \
	-e "s|^CONFIG_EXTRA_CFLAGS=.*|CONFIG_EXTRA_CFLAGS=\"$PROCESSOR\"|" .config
(yes '' || true) | make -s ARCH=arm oldconfig >/dev/null
make -s ARCH=arm $J busybox 2>/dev/null
cp busybox "$ROOT/bin/busybox"; ln -sf busybox "$ROOT/bin/sh"
TA="$W/$TINYALSA"
patch -d "$TA" -p1 -N -r - -s <"$TOP/app/patches/tinyalsa-sync-ptr.patch" >/dev/null || true
grep -q 'stale copy' "$TA/src/pcm.c"
TAS="$TA/src/limits.c $TA/src/mixer.c $TA/src/mixer_hw.c $TA/src/pcm.c $TA/src/pcm_hw.c $TA/src/snd_card_plugin.c"
${CROSS_COMPILE}gcc $CF -w -I"$TA/include" "$TA/utils/tinymix.c" $TAS -o "$ROOT/bin/tinymix"
${CROSS_COMPILE}gcc $CF "$COMMON/gamespart.c" -o "$ROOT/bin/gamespart"
build_tools
${CROSS_COMPILE}strip "$ROOT"/bin/{tinymix,gamespart}
install -m 755 "$COMMON/init" "$ROOT/init"
install -m 755 "$COMMON"/{savelog,usbdrive,update,off} "$ROOT/bin/"
install -m 644 "$BOARD/board.conf" "$ROOT/etc/retropod/board"
sed "s/KERNEL/$KERNEL/g" "$COMMON/READ ME.txt" >"$W/READ ME.txt"
VERSION=$(git -C "$TOP" log -1 --format='%cd %h' --date=format:%Y-%m-%d 2>/dev/null || date +%Y-%m-%d)
echo "$VERSION" >"$ROOT/etc/retropod/version"
echo 'export PATH=/bin:/sbin; echo "RetroPod service shell. savelog writes a report to the card."' >"$ROOT/etc/profile"

# Emulator cores. They stay on the card and are loaded from there.
patch -d "$W/$GPSP" -p1 -N -r - -s <"$TOP/cores/gpsp/rom-cache.patch" >/dev/null || true
grep -q 'rom_cache_size = gamepak_size' "$W/$GPSP/cpu_threaded.c"
make -s -C "$W/$GPSP" platform=$LIBRETRO CC=${CROSS_COMPILE}gcc AR=${CROSS_COMPILE}ar $J \
	SHARED="-shared -Wl,--version-script=link.T -Wl,--no-undefined" 2>/dev/null
[ -f "$W/$PICODRIVE/cpu/cyclone/Cyclone.s" ] || # 68000 core in ARM assembler, written by a generator that runs here
	make -s -C "$W/$PICODRIVE/cpu/cyclone" CC=gcc CXX=g++ CONFIG_FILE=../cyclone_config.h HAVE_ARMv6=0 >/dev/null 2>&1
make -s -C "$W/$PICODRIVE" -f Makefile.libretro platform=$LIBRETRO CC=${CROSS_COMPILE}gcc AR=${CROSS_COMPILE}ar $J \
	SHARED="-shared -Wl,--no-undefined" LIBM=-lm >/dev/null 2>&1
make -s -C "$W/$PCE" platform=$LIBRETRO CC=${CROSS_COMPILE}gcc CXX=${CROSS_COMPILE}gcc AR=${CROSS_COMPILE}ar $J \
	SHARED="-shared -Wl,--no-undefined -Wl,--version-script=link.T -Wl,--no-as-needed -lm" >/dev/null 2>&1
core() { # FOLDER MAKEFILE [VARIABLE=VALUE ...]
	local d=$1 m=$2; shift 2
	make -s -C "$W/$d" -f "$m" platform=$LIBRETRO CC="${CROSS_COMPILE}gcc -static-libgcc" \
		CXX="${CROSS_COMPILE}g++ -static-libgcc" LD="${CROSS_COMPILE}g++ -static-libgcc" AR=${CROSS_COMPILE}ar $J "$@" >"$W/$d.log" 2>&1 ||
		{ tail -n 20 "$W/$d.log"; exit 1; }
}
core $GAMBATTE Makefile.libretro SHARED="-shared -static-libstdc++ -static-libgcc -Wl,--no-undefined -Wl,--version-script=libgambatte/libretro/link.T"
core $FCEUMM Makefile.libretro
core $SNES Makefile SHARED="-shared -static-libgcc -Wl,--version-script=link.T" fpic=-fPIC
core $SNES_LIGHT Makefile
mkdir -p "$W/neogeo-core"
make -s -C "$TOP/cores/neogeo" CPU="$PROCESSOR" GNGEO="$W/$GNGEO" PICODRIVE="$W/$PICODRIVE" OBJ="$W/neogeo-core" OUT="$OUT/cores/neogeo_libretro.so" $J >"$W/neogeo-core.log" 2>&1 ||
	{ tail -n 20 "$W/neogeo-core.log"; exit 1; }
make -s -C "$TOP/cores/pico8" CPU="$PROCESSOR" FAKE08="$W/$FAKE08" OBJ="$W/pico8-core" OUT="$OUT/cores/pico8_libretro.so" $J >"$W/pico8-core.log" 2>&1 ||
	{ tail -n 20 "$W/pico8-core.log"; exit 1; }
cp "$W/$GPSP/gpsp_libretro.so" "$W/$PICODRIVE/picodrive_libretro.so" "$W/$PCE/mednafen_pce_fast_libretro.so" \
	"$W/$GAMBATTE/gambatte_libretro.so" "$W/$FCEUMM/fceumm_libretro.so" "$W/$SNES/snes9x2005_libretro.so" \
	"$W/$SNES_LIGHT/snes9x2002_libretro.so" "$OUT/cores/"
build_cores
if ${CROSS_COMPILE}readelf -d "$OUT"/cores/*.so | grep NEEDED | grep -vE '\[(libc\.so\.6|libm\.so\.6|ld-linux(-armhf)?\.so\.3)\]'; then
	echo "a core needs a library that is not in the firmware" >&2; exit 1
fi
${CROSS_COMPILE}strip --strip-unneeded "$OUT"/cores/*.so

# Launcher and player, with the C library they and the cores share
make -s -C "$TOP/app" BOARD=$APP_BOARD O="$W/app" STB="$W/$STB" LIBYAML="$W/$LIBYAML" TINYALSA="$TA"
install -m 755 "$W/app/retropod" "$W/app/retropod-play" "$ROOT/bin/"
${CROSS_COMPILE}strip "$ROOT/bin/retropod" "$ROOT/bin/retropod-play"
install -m 644 "$TOP/app/systems.yaml" "$ROOT/etc/retropod/"
[ ! -f "$BOARD/systems.yaml" ] || install -m 644 "$BOARD/systems.yaml" "$ROOT/etc/retropod/systems-board.yaml"
for l in $LOADER libc.so.6 libm.so.6; do cp -L "$(${CROSS_COMPILE}gcc -print-file-name=$l)" "$ROOT/lib/$l"; done
${CROSS_COMPILE}strip --strip-unneeded "$ROOT"/lib/lib*.so.6

# What a new card starts with: instructions and empty folders, no games
cp -r "$TOP/demo/card/." "$ROOT/share/starter/"
sed -i -e "/^@BUTTONS@/{r $BOARD/buttons.txt
d}" "$ROOT/share/starter/README.txt"
mkdir -p "$ROOT/share/starter"/{roms,art,bios}

# Linux, with the root filesystem built in: $OUT/$KERNEL and $OUT/$DTB
cat >"$W/initramfs.list" <<L
dir /dev 755 0 0
nod /dev/console 600 0 0 c 5 1
nod /dev/null 666 0 0 c 1 3
L
build_kernel

# The same as one file, which RetroPod installs itself when it finds it on the GAMES drive
rm -rf "$W/update"; mkdir -p "$W/update"
cp -r "$OUT/$KERNEL" "$OUT/$DTB" "$OUT/cores" "$W/READ ME.txt" "$W/update/"
printf 'board=%s\nversion=%s\n' $NAME "$VERSION" >"$W/update/version.txt"
cd "$W/update"
find . -type f ! -name SHA256SUMS | sed 's|^\./||' | sort | tr '\n' '\0' | xargs -0 sha256sum >SHA256SUMS
rm -f "$OUT/retropod-update.zip"; zip -q -r "$OUT/retropod-update.zip" .

# SD image: U-Boot at 8 KiB, the system partition at 1 MiB, then GAMES,
# which grows to the size of the card on first start
cd "$OUT"
rm -f fat.img games.img retropod.img
truncate -s ${SYSTEM_MB}M fat.img && mkfs.vfat -F 32 -s 1 -n SYSTEM -h 2048 fat.img >/dev/null
mcopy -s -i fat.img $KERNEL $DTB cores "$W/READ ME.txt" ::
START=$(((1 + SYSTEM_MB) * 2048))
SIZE=$("$TOP/scripts/mkgames.py" "$ROOT/share/starter" games.img $START $GAMES_GB)
truncate -s $(((START + SIZE) * 512)) retropod.img
printf 'label: dos\nstart=2048, size=%d, type=c, bootable\nstart=%d, size=%d, type=c\n' $((SYSTEM_MB * 2048)) $START $SIZE | sfdisk -q retropod.img
dd if=u-boot-sunxi-with-spl.bin of=retropod.img bs=1024 seek=8 conv=notrunc status=none
dd if=fat.img of=retropod.img bs=1M seek=1 conv=notrunc status=none
dd if=games.img of=retropod.img bs=1M seek=$((1 + SYSTEM_MB)) conv=notrunc,sparse status=none
rm -f fat.img games.img; ls -l . cores
