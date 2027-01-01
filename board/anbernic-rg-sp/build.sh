# Anbernic RG SP: Allwinner H700, four Cortex-A53. Used by scripts/build.sh
#
# The kernel is 64 bit. RetroPod and the emulators are 32 bit, as on the first device: their fastest
# parts are written in 32-bit ARM assembler, or write it themselves while a game runs.
LINUX=linux-7.3.5 UBOOT=u-boot-2026.01 ATF=trusted-firmware-a-2.12.0
STUB=h700-suspend-stub	# https://github.com/MagnominusGit/h700-suspend-stub at 712653d
SNES9X=snes9x		# https://github.com/libretro/snes9x
CROSS_COMPILE=${CROSS_COMPILE:-arm-linux-gnueabihf-}
CROSS64=${CROSS64:-aarch64-linux-gnu-}
PROCESSOR="-marm -march=armv7-a -mfpu=neon-vfpv4 -mtune=cortex-a53 -mfloat-abi=hard"
LIBRETRO=classic_armv7_a7
LOADER=ld-linux-armhf.so.3
APP_BOARD=rg-sp
SYSTEM_MB=256 GAMES_GB=128

# The RG SP has LPDDR3 memory. The one for LPDDR4 is built as well, in case there is another version.
build_boot() {
	local kind
	(cd "$W/$UBOOT" && apply_patches "$BOARD/uboot/patches" && cp "$BOARD"/uboot/*_defconfig configs/)
	(cd "$W/$ATF" && apply_patches "$BOARD/tf-a")
	# What keeps the memory alive while the device sleeps; part of TF-A
	for kind in lpddr3 lpddr4; do
		mkdir -p "$W/stub-$kind"
		make -s -C "$W/stub-$kind" -f "$W/$STUB/Makefile" SRC_DIR="$W/$STUB" UBOOT_DIR="$W/$UBOOT" ATF_DIR="$W/$ATF" \
			DEFCONFIG="$W/$UBOOT/configs/anbernic_rg35xx_h700_${kind}_defconfig" OUT=suspend_stub_$kind.bin CROSS_COMPILE=$CROSS64 >/dev/null 2>&1
	done
	make -s -C "$W/$ATF" CROSS_COMPILE=$CROSS64 PLAT=sun50i_h616 SUNXI_SYSTEM_SUSPEND=1 \
		SUNXI_SUSPEND_STUB="$W/$STUB/suspend_stub_lpddr4.bin" SUNXI_SUSPEND_STUB2="$W/$STUB/suspend_stub_lpddr3.bin" bl31 >/dev/null
	for kind in lpddr3 lpddr4; do
		local o=$W/uboot-$kind
		cd "$W/$UBOOT"
		make -s O="$o" anbernic_rg35xx_h700_${kind}_defconfig
		scripts/kconfig/merge_config.sh -O "$o" -m "$o/.config" "$BOARD/uboot/uboot.fragment" >/dev/null
		make -s O="$o" olddefconfig
		make -s O="$o" CROSS_COMPILE=$CROSS64 BL31="$W/$ATF/build/sun50i_h616/release/bl31.bin" $J 2>/dev/null
		cp "$o/u-boot-sunxi-with-spl.bin" "$OUT/u-boot-$kind.bin"
	done
	cp "$OUT/u-boot-lpddr3.bin" "$OUT/u-boot-sunxi-with-spl.bin"
}

build_tools() { :; }

# There is enough speed for a more exact SNES, one that also knows the chips inside the cartridges
build_cores() {
	core $SNES9X/libretro Makefile LTO=
	cp "$W/$SNES9X/libretro/snes9x_libretro.so" "$OUT/cores/"
}

build_kernel() {
	cd "$W/$LINUX"
	apply_patches "$BOARD/linux/patches"
	cp "$BOARD/sun50i-h700-retropod-rg-sp.dts" arch/arm64/boot/dts/allwinner/
	export ARCH=arm64
	cp "$BOARD/linux/rocknix.config" .config
	cp "$BOARD/linux/linux.fragment" "$W/linux.fragment"
	{ echo "CONFIG_EXTRA_FIRMWARE_DIR=\"$BOARD/linux/firmware\""
	  echo "CONFIG_INITRAMFS_SOURCE=\"$ROOT $W/initramfs.list\""; } >>"$W/linux.fragment"
	scripts/kconfig/merge_config.sh -m .config "$W/linux.fragment" >/dev/null
	make -s CROSS_COMPILE=$CROSS64 olddefconfig
	make -s CROSS_COMPILE=$CROSS64 $J Image allwinner/sun50i-h700-retropod-rg-sp.dtb
	cp arch/arm64/boot/Image "$OUT/$KERNEL"
	cp arch/arm64/boot/dts/allwinner/sun50i-h700-retropod-rg-sp.dtb "$OUT/$DTB"
}
