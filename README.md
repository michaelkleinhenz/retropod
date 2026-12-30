# RetroPod

Custom firmware for the TrimUI Model S (PowKiddy A66) that puts the games first:
one list of your games with logo, screenshot and box, whatever console they came from.

- Own system: mainline U-Boot and Linux 6.18, no stock binaries
- Runs entirely from the SD card. The internal flash driver is left out, so stock
  stays untouched: remove the card to get it back
- GBA through [gpSP](https://github.com/libretro/gpsp); more emulators can be added
- In every game, **Menu** opens save states, scaling, volume, brightness and quit

## Games

The card has a small boot partition and a partition `GAMES`, created on first start.
Games are described in `games.yaml` there; see `demo/card/README.txt`.

```yaml
games:
  - title: Starfall
    publisher: RetroPod
    year: 2026
    description: Steer a small ship through a night full of rocks.
    logo: art/starfall-logo.png
    box: art/starfall-box.png
    screenshot: art/starfall-screen.png
    type: GBA
    rom: roms/starfall.gba
```

## Adding an emulator

Emulators are [libretro](https://www.libretro.com) cores. `type` in `games.yaml`
selects one through `systems.yaml`. No firmware change is needed:

1. Build the core for ARMv5TE, soft float (`-march=armv5te -mfloat-abi=soft`).
2. Put it into `cores/` on the `GAMES` partition.
3. Describe it in `systems.yaml` next to `games.yaml`:

```yaml
systems:
  - type: GENESIS
    aliases: [Mega Drive]
    core: picodrive_libretro.so
    options: {}
```

Built-in ones are in `app/systems.yaml`. Menu, save states and scaling come with the player.

## Layout

| Folder | Content |
|---|---|
| `app/` | Launcher, player with in-game menu |
| `board/trimui-model-s/` | Device tree, display driver, kernel and U-Boot settings, startup |
| `demo/` | Starfall, a small free GBA game, and the files a new card starts with |
| `docs/hardware.md` | Everything known about the hardware |
| `probe/` | Tool that reads the hardware setup from a stock device |
| `scripts/build.sh` | Builds the SD image |

## Building

On Ubuntu 24.04 with `gcc-arm-linux-gnueabi libc6-dev-armel-cross gcc-arm-none-eabi
flex bison bc swig libssl-dev libgnutls28-dev python3-dev python3-setuptools
device-tree-compiler mtools dosfstools fdisk`. Unpack into one folder: `linux-6.18.71`,
`u-boot-2026.07`, `busybox-1_36_1`, `tinyalsa-2.0.0`, and clones of `stb`, `libyaml`
and `gpsp`. Then:

    scripts/build.sh FOLDER

The result is `FOLDER/out/retropod.img`. To update a card, copy `zImage` and
`model-s.dtb` from the same place onto its boot partition.

`make -C app HOST=1 ...` builds launcher and player for the development machine.

## Troubleshooting

- Service shell over USB-C: `screen /dev/ttyACM0`
- `.retropod/log.txt` on the `GAMES` partition, written when a game ends
- Hold **Select** while switching on for the hardware tests

## Licences

RetroPod is GPL-2.0-or-later. It uses gpSP and BusyBox (GPL-2.0), Linux and U-Boot
(GPL-2.0), tinyalsa (BSD), libyaml (MIT), stb (public domain), glibc (LGPL-2.1) and
the font Barlow Semi Condensed (OFL, see `app/fonts/OFL.txt`). The USB FIFO patch comes
from [f1c200s-framework](https://github.com/wdalmut/f1c200s-framework) (GPL-2.0-or-later).
