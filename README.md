# RetroPod

Custom firmware for small handhelds that puts the games first: one shelf with all your
games, whatever console they came from.

| Device | State |
|---|---|
| **TrimUI Model S** (PowKiddy A66) | Runs |
| **Anbernic RG SP** | Complete, but so far only tried in an emulated computer. Read [docs/rg-sp.md](docs/rg-sp.md) first |

The text below is about both, and the numbers in it about the TrimUI. `docs/rg-sp.md` says what is different on the RG SP.

![Startup, shelf, details and showcase](docs/shelf.png)

*The games in the picture are invented, see `tests/gallery.py`.*

- Own system: U-Boot and Linux from their own sources, no stock programs
- Runs entirely from the SD card. The internal flash driver is left out, so stock
  stays untouched: remove the card to get it back
- Plays GBA, Game Boy (Color), NES, SNES, Genesis / Mega Drive, Master System, Game Gear,
  TurboGrafx-16 / PC Engine and Neo Geo games and PICO-8 carts; more can be added
- The art of your games is the interface: the screenshot fills the screen, the boxes stand
  on a shelf and can be turned around. Left alone for 25 seconds, it shows off your
  games one by one; after four minutes it goes dark to save the battery
- Just switch it off in the middle of a game. After the next start RetroPod offers to
  continue where you left off
- Connect a computer with a USB cable and the card shows up there as a drive, to add games or
  to update RetroPod
- In every game, **Menu** opens save states, scaling, volume, brightness, speed and quit. What you
  change there belongs to that game alone

## Buttons

On the TrimUI A is the lower button, B the right, X the left, Y the upper one, in the menus and in every game.
RetroPod asks for the four once, on its first start; "Set up buttons" in the settings asks again. On the RG SP the letters are those on the buttons.

| | A | B | X | Y | L | R |
|---|---|---|---|---|---|---|
| Shelf | Play | | Details | Favorite | Back 5 | On 5 |
| Details | Play | Back | Back | Favorite | Turn the box | Turn the box |
| GBA | A | B | A, rapid | B, rapid | L | R |
| Genesis | A | B | | C | | C |
| TG16 | I | II | | | | |
| SNES | A | B | X | Y | L | R |
| NES, Game Boy | A | B | | | | |
| Master System, Game Gear | 1 | 2 | | | | |
| Neo Geo | A | B | C | D | | |
| PICO-8 | 🅾️ | ❎ | ❎ | 🅾️ | | |

On the shelf **Up** switches between all games and your favorites, **Select** picks a
surprise and **Menu** opens the settings. Favorites and the filter are kept on the card
(`.retropod/favorites.txt`, one game file per line).
The settings of the shelf count for every game that has none of its own. A game's own ones are in
`.retropod/games`, in a text file named after the game; delete it to go back. `buttons` in
`systems.yaml` changes the assignment for an emulator.

## The card

| Drive | Content |
|---|---|
| `SYSTEM` | Kernel and emulators. Only changes with an update |
| `GAMES` | Yours: `games.yaml`, `roms`, `art`, `saves`, `bios` |

Both are FAT32 and open on any computer. `GAMES` is there right after flashing, with
about 250 MB, and grows to the whole card (up to 32 GB, on the RG SP 128 GB) when the device first starts.

## Over USB

1. Connect the device to a computer while the shelf is on the screen, and answer the question with
   **A**. Later, "Connect to a computer" in the settings does the same.
2. The drive `GAMES` appears on the computer. Copy files, edit `games.yaml` or run `tools/addgame.py`,
   as with the card in a card reader.
3. Eject the drive on the computer. RetroPod goes back to the shelf with the new games.

**To update RetroPod**, copy `retropod-update.zip` onto `GAMES` and eject it. RetroPod checks the file,
installs it and restarts. This also works with a card reader; the update then happens at the
next start. The kernel from before stays on `SYSTEM` as `zImage.old`: should a new version not start,
rename it to `zImage` in a card reader (on the RG SP it is called `Image`). U-Boot is not part of an update.

## Games

Games are described in `games.yaml`; see `demo/card/README.txt`. `type` is one of these:

| `type` | File in `rom` | Emulator |
|---|---|---|
| `GBA` | .gba | [gpSP](https://github.com/libretro/gpsp) |
| `GB`, `GBC` | .gb, .gbc | [Gambatte](https://github.com/libretro/gambatte-libretro) |
| `NES` | .nes | [FCEUmm](https://github.com/libretro/libretro-fceumm) |
| `SNES` | .sfc, .smc | [Snes9x 2005](https://github.com/libretro/snes9x2005), on the RG SP [Snes9x](https://github.com/libretro/snes9x) |
| `SNES-LIGHT` | .sfc, .smc | [Snes9x 2002](https://github.com/libretro/snes9x2002), for games that stutter |
| `GENESIS`, `SMS`, `GG` | .md, .sms, .gg | [PicoDrive](https://github.com/libretro/picodrive) |
| `TG16` | .pce | [Beetle PCE Fast](https://github.com/libretro/beetle-pce-fast-libretro) |
| `NEOGEO` | .zip | `cores/neogeo`, built on [GnGeo](https://github.com/dciabrin/gngeo) |
| `PICO8` | .p8.png, .p8 | `cores/pico8`, built on [FAKE-08](https://github.com/jtothebell/fake-08) |

SNES games with an additional processor in the cartridge (such as Super FX) may be too slow on the TrimUI.

```yaml
games:
  - title: My Game
    publisher: Someone
    year: 2003
    description: What it is about.
    logo: art/mygame-logo.png
    box: art/mygame-box.jpg
    screenshot: art/mygame-screen.png
    type: GBA
    rom: roms/mygame.gba
```

### Neo Geo

- A game is an arcade set, a zip file that stays packed. RetroPod recognises it by its content.
  A variant of a game also needs the zip of the original next to it.
- The BIOS, `neogeo.zip`, belongs into `bios`. It is not part of RetroPod.
- The first start unpacks the game into `cache` on the card, which takes a while for the large
  ones. Some games are larger than the console's 64 MB of memory; they are read from
  there while you play. `cache` may be deleted at any time.
- **Select** inserts a coin, **Start** begins. `neogeo_machine: console` in `systems.yaml` is the
  home machine instead, which needs a BIOS of its own in `neogeo.zip` (`neo-epo.bin` or `neo-po.bin`).

### PICO-8

Carts work as they come from the [PICO-8 BBS](https://www.lexaloffle.com/bbs/?cat=7). A `.p8.png` is a
picture of its own cartridge, so it is also the box on the shelf. Carts that use the mouse or
keyboard are of little use here, and FAKE-08 does not know every trick of PICO-8. **Start** opens the
cart's own menu. What a cart remembers, such as records, is in `saves/pico-8`.

### From ScreenScraper

`tools/addgame.py` looks a game file up on [ScreenScraper](https://www.screenscraper.fr)
and adds the game, its pictures, texts and the YAML entry to the card:

    tools/addgame.py --setup                      # once
    tools/addgame.py "Some Game (Europe).gba" another.md
    tools/addgame.py neogeo.zip                   # goes to the bios folder
    tools/addgame.py celeste.p8.png               # needs no account

It needs Python 3.8, your free ScreenScraper account and the program
[Skyscraper](https://github.com/Gemba/skyscraper), which does the asking: ScreenScraper
answers only programs whose author is registered there. On Linux download Skyscraper's
[AppImage](https://github.com/Gemba/skyscraper/releases), make it executable and put it
next to `addgame.py`. An installed `Skyscraper` is found as well. Without Skyscraper the
script needs a developer login of your own (`devid` and `devpassword` in its
settings file `~/.config/retropod/screenscraper.ini`).

PICO-8 carts are not looked up: name, author and picture are in the cart itself.

Your password stays on your computer. ScreenScraper's content is licensed CC BY-NC-SA:
fine for your own card, not for sharing cards or images that contain it.

## Adding an emulator

Emulators are [libretro](https://www.libretro.com) cores. `type` in `games.yaml`
selects one through `systems.yaml`. No firmware change is needed:

1. Build the core for ARMv5TE, soft float (`-march=armv5te -mfloat-abi=soft`) for the TrimUI,
   for 32-bit ARMv7 with NEON and hard float for the RG SP.
2. Put it into `cores/` on the `GAMES` partition.
3. Describe it in `systems.yaml` next to `games.yaml`:

```yaml
systems:
  - type: LYNX
    aliases: [Atari Lynx]
    core: some_libretro.so
    buttons: {A: A, B: B}   # only if the emulator names them differently
    options: {}
```

Built-in ones are in `app/systems.yaml`. Menu, save states and scaling come with the player.

## Layout

| Folder | Content |
|---|---|
| `app/` | Startup picture, shelf, player with in-game menu |
| `board/common/` | Startup, update, USB drive: the same on all devices |
| `board/trimui-model-s/` | Device tree, display driver, kernel and U-Boot settings |
| `board/anbernic-rg-sp/` | The same for the RG SP, with patches from ROCKNIX |
| `cores/neogeo/` | The Neo Geo emulator: GnGeo's machine as a libretro core that reads games from the card |
| `cores/gpsp/` | A change to the GBA emulator: more room for translated code when the game leaves enough memory |
| `cores/pico8/` | The PICO-8 player: FAKE-08 with sound in whole numbers, for a processor without floating point |
| `demo/card/` | The files a new card starts with. It has no games |
| `demo/starfall/` | A small GBA test game. It is not part of the image |
| `docs/hardware.md` | Everything known about the hardware of the TrimUI |
| `docs/rg-sp.md` | The Anbernic RG SP: first start, what to check, hardware |
| `probe/` | Tool that reads the hardware setup from a stock device |
| `scripts/build.sh` | Builds the SD image |
| `tests/` | Script tests, small test games and a speed test for the cores |
| `tools/addgame.py` | Adds games with data from ScreenScraper |

## Building

On Ubuntu 24.04 with `g++ gcc-arm-linux-gnueabi libc6-dev-armel-cross gcc-arm-none-eabi
flex bison bc swig libssl-dev libgnutls28-dev python3-dev python3-setuptools
device-tree-compiler mtools dosfstools fdisk g++-arm-linux-gnueabi zip unzip`. Unpack into one folder: `linux-6.18.71`,
`u-boot-2026.07`, `busybox-1_36_1`, `tinyalsa-2.0.0`, and clones of `stb`, `libyaml`,
`gpsp`, `picodrive` (with submodules), `beetle-pce-fast-libretro`, `gambatte-libretro`,
`libretro-fceumm`, `snes9x2005`, `snes9x2002` `gngeo` (dciabrin's) and
`fake-08` (jtothebell's, with submodules). Then:

    scripts/build.sh FOLDER

For the RG SP use another folder with the same programs, `snes9x` in addition, and instead of the first
two: `linux-7.3.5`, `u-boot-2026.01`, `trusted-firmware-a-2.12.0` and a clone of
[h700-suspend-stub](https://github.com/MagnominusGit/h700-suspend-stub) at 712653d. It needs the
compilers `g++-arm-linux-gnueabihf` and `gcc-aarch64-linux-gnu`, and `python3-pyelftools`.

    scripts/build.sh FOLDER anbernic-rg-sp

The results are `FOLDER/out/retropod.img` for a new card and `FOLDER/out/retropod-update.zip` for one
that has RetroPod already. Commit first: the version is the date and number of the last commit.

`make -C app HOST=1 ...` builds launcher and player for the development machine, with `BOARD=rg-sp` at the
size of that device.

## When a game stutters

- Set **Speed** in the game's menu to "Fast". The processor then runs at 864 instead of 720 MHz. That is
  the highest stable speed according to [MinUI](https://github.com/shauninman/MinUI-Legacy-Trimui-Model-S)
  for the same device, but it is beyond what the stock firmware uses, needs more battery, and not every
  chip has to manage it. Should a game crash with it, delete its file in `.retropod/games`.
- A SNES game may run better, or worse, with the type `SNES-LIGHT`.
- **Smoothing** off saves a little work, too.
- Frames are left out before the sound breaks up. `.retropod/log.txt` has the numbers for every ten seconds,
  and at the start of a game the measured speed of the processor. 720 MHz is normal.

## Switching off

The power switch cuts the power without telling the software. So the player takes a snapshot
whenever you let go of the buttons for a second, when you open the menu, when the game saves,
and every 15 seconds in between. Two files, `.retropod/resume.a` and `resume.b`, are
overwritten in turn, so one of them is always complete. Quitting a game in its menu clears them.

## Troubleshooting

- After a visit to a computer, `.retropod/log.txt` says how much was copied, how long it took and how
  long the longest pause was. A pause of 30 seconds means that the computer had to reset the drive
- Service shell over USB-C: `screen /dev/ttyACM0`. It is away while the card is shown as a drive
- `.retropod/log.txt` on the `GAMES` partition, written when a game ends
- The same file says how smoothly the shelf moves ("frames per second while moving")
- Hold **Select** while switching on for the hardware tests

## Licences

The RG SP would not run without the work of [ROCKNIX](https://github.com/ROCKNIX/distribution): its patches
for Linux, U-Boot and Trusted Firmware are in `board/anbernic-rg-sp`, with the names of their authors.

RetroPod is GPL-2.0-or-later. It uses gpSP, Beetle PCE Fast, Gambatte, FCEUmm and BusyBox (GPL-2.0), Linux and U-Boot
(GPL-2.0), tinyalsa (BSD), libyaml (MIT), stb (public domain), glibc (LGPL-2.1), FAKE-08 and z8lua (MIT) and
the font Barlow Semi Condensed (OFL, see `app/fonts/OFL.txt`). The USB FIFO patch comes
from [f1c200s-framework](https://github.com/wdalmut/f1c200s-framework) (GPL-2.0-or-later),
the two that keep USB packets from getting lost from Elvira Khabirova; both are part of newer kernels.

**Not everything is GPL.** The licences of PicoDrive, all Snes9x versions and parts of the Neo Geo
emulator (GnGeo's sound chip from MAME, DrZ80) forbid selling them or using them in a commercial
product. That applies to every card image that contains them.
