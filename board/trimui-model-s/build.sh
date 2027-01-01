# TrimUI Model S: Allwinner F1C200s, one ARM926 without floating point. Used by scripts/build.sh
LINUX=linux-6.18.71 UBOOT=u-boot-2026.07
CROSS_COMPILE=${CROSS_COMPILE:-arm-linux-gnueabi-}
PROCESSOR="-marm -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft"
LIBRETRO=miyoo		# a handheld with the same processor
LOADER=ld-linux.so.3
APP_BOARD=model-s
SYSTEM_MB=60 GAMES_GB=32

build_boot() {
	cd "$W/$UBOOT"
	make -s lctech_pi_f1c200s_defconfig
	scripts/kconfig/merge_config.sh -m .config "$BOARD/uboot.fragment" >/dev/null
	make -s olddefconfig && make -s $J
	cp u-boot-sunxi-with-spl.bin "$OUT/"
}

build_tools() {
	${CROSS_COMPILE}gcc $CF "$TOP/probe/regdump.c" -o "$ROOT/bin/regdump"
	{ echo 'static const unsigned char font8x8[2048] = {'
	  sed -n '/FONTDATAMAX, 0 }, {/,/^}/p' "$W/$LINUX/lib/fonts/font_8x8.c" | grep -o '^[[:space:]]*0x[0-9a-f]*,'
	  echo '};'; } >"$W/font8x8.h"
	${CROSS_COMPILE}gcc $CF -O2 -I"$W" "$BOARD/system/fbtest.c" -o "$ROOT/bin/fbtest"
	${CROSS_COMPILE}gcc $CF -w -I"$TA/include" "$BOARD/system/tone.c" $TAS -o "$ROOT/bin/tone"
	${CROSS_COMPILE}strip "$ROOT"/bin/{regdump,fbtest,tone}
	install -m 755 "$BOARD/system/soundtest" "$ROOT/bin/soundtest"
}

build_cores() { :; }

build_kernel() {
	cd "$W/$LINUX"
	apply_patches "$BOARD/linux/patches"
	cp -r "$BOARD/linux/drivers" .
	cp "$BOARD/suniv-f1c200s-trimui-model-s.dts" arch/arm/boot/dts/allwinner/
	export ARCH=arm
	make -s sunxi_defconfig
	cp "$BOARD/linux.fragment" "$W/linux.fragment"
	echo "CONFIG_INITRAMFS_SOURCE=\"$ROOT $W/initramfs.list\"" >>"$W/linux.fragment"
	scripts/kconfig/merge_config.sh -m .config "$W/linux.fragment" >/dev/null
	make -s olddefconfig
	make -s $J zImage allwinner/suniv-f1c200s-trimui-model-s.dtb
	cp arch/arm/boot/zImage "$OUT/$KERNEL"
	cp arch/arm/boot/dts/allwinner/suniv-f1c200s-trimui-model-s.dtb "$OUT/$DTB"
}
