# RetroPod

Custom firmware for the TrimUI Model S (PowKiddy A66) that puts the games first:
one shelf with all your games, whatever console they came from.

![Startup, shelf, details and showcase](docs/shelf.png)

*The games in the picture are invented, see `tests/gallery.py`.*

- Own system: mainline U-Boot and Linux 6.18, no stock binaries
- Runs entirely from the SD card. The internal flash driver is left out, so stock
  stays untouched: remove the card to get it back
- GBA through [gpSP](https://github.com/libretro/gpsp), Genesis / Mega Drive through
  [PicoDrive](https://github.com/libretro/picodrive), TurboGrafx-16 / PC Engine through
  [Beetle PCE Fast](https://github.com/libretro/beetle-pce-fast-libretro); more can be added
- The art of your games is the interface: the screenshot fills the screen, the boxes stand
  on a shelf and can be turned around. Left alone for 25 seconds, it shows off your
  games one by one; after four minutes it goes dark to save the battery
- Just switch it off in the middle of a game. After the next start RetroPod offers to
  continue where you left off
- In every game, **Menu** opens save states, scaling, volume, brightness and quit

## Buttons

A is the lower button, B the right, X the left, Y the upper one, in the menus and in every game.
RetroPod asks for the four once, on its first start; "Set up buttons" in the settings asks again.

| | A | B | X | Y | L | R |
|---|---|---|---|---|---|---|
| Shelf | Play | | Details | Favorite | Back 5 | On 5 |
| Details | Play | Back | Back | Favorite | Turn the box | Turn the box |
| GBA | A | B | A, rapid | B, rapid | L | R |
| Genesis | A | B | | C | | C |
| TG16 | I | II | | | | |

On the shelf **Up** switches between all games and your favorites, **Select** picks a
surprise and **Menu** opens the settings. Favorites and the filter are kept on the card
(`.retropod/favorites.txt`, one game file per line). `buttons` in
`systems.yaml` changes the assignment for an emulator.

## The card

| Drive | Content |
|---|---|
| `SYSTEM` | Kernel and emulators. Only changes with an update |
| `GAMES` | Yours: `games.yaml`, `roms`, `art`, `saves` |

Both are FAT32 and open on any computer. `GAMES` is there right after flashing, with
about 250 MB, and grows to the whole card (up to 32 GB) when the device first starts.

## Games

Games are described in `games.yaml`; see `demo/card/README.txt`. `type` is `GBA`,
`GENESIS` or `TG16`.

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

### From ScreenScraper

`tools/addgame.py` looks a game file up on [ScreenScraper](https://www.screenscraper.fr)
and adds the game, its pictures, texts and the YAML entry to the card:

    tools/addgame.py --setup                      # once
    tools/addgame.py "Some Game (Europe).gba" another.md

It needs Python 3.8, your free ScreenScraper account and the program
[Skyscraper](https://github.com/Gemba/skyscraper), which does the asking: ScreenScraper
answers only programs whose author is registered there. On Linux download Skyscraper's
[AppImage](https://github.com/Gemba/skyscraper/releases), make it executable and put it
next to `addgame.py`. An installed `Skyscraper` is found as well. Without Skyscraper the
script needs a developer login of your own (`devid` and `devpassword` in its
settings file `~/.config/retropod/screenscraper.ini`).

Your password stays on your computer. ScreenScraper's content is licensed CC BY-NC-SA:
fine for your own card, not for sharing cards or images that contain it.

## Adding an emulator

Emulators are [libretro](https://www.libretro.com) cores. `type` in `games.yaml`
selects one through `systems.yaml`. No firmware change is needed:

1. Build the core for ARMv5TE, soft float (`-march=armv5te -mfloat-abi=soft`).
2. Put it into `cores/` on the `GAMES` partition.
3. Describe it in `systems.yaml` next to `games.yaml`:

```yaml
systems:
  - type: NES
    aliases: [Famicom]
    core: some_libretro.so
    buttons: {A: A, B: B}   # only if the emulator names them differently
    options: {}
```

Built-in ones are in `app/systems.yaml`. Menu, save states and scaling come with the player.

## Layout

| Folder | Content |
|---|---|
| `app/` | Startup picture, shelf, player with in-game menu |
| `board/trimui-model-s/` | Device tree, display driver, kernel and U-Boot settings, startup |
| `demo/card/` | The files a new card starts with. It has no games |
| `demo/starfall/` | A small GBA test game. It is not part of the image |
| `docs/hardware.md` | Everything known about the hardware |
| `probe/` | Tool that reads the hardware setup from a stock device |
| `scripts/build.sh` | Builds the SD image |
| `tests/` | Script tests, small test games and a speed test for the cores |
| `tools/addgame.py` | Adds games with data from ScreenScraper |

## Building

On Ubuntu 24.04 with `g++ gcc-arm-linux-gnueabi libc6-dev-armel-cross gcc-arm-none-eabi
flex bison bc swig libssl-dev libgnutls28-dev python3-dev python3-setuptools
device-tree-compiler mtools dosfstools fdisk`. Unpack into one folder: `linux-6.18.71`,
`u-boot-2026.07`, `busybox-1_36_1`, `tinyalsa-2.0.0`, and clones of `stb`, `libyaml`,
`gpsp`, `picodrive` (with submodules) and `beetle-pce-fast-libretro`. Then:

    scripts/build.sh FOLDER

The result is `FOLDER/out/retropod.img`. To update a card, copy `zImage`,
`model-s.dtb` and `cores` from the same place onto `SYSTEM`.

`make -C app HOST=1 ...` builds launcher and player for the development machine.

## Switching off

The power switch cuts the power without telling the software. So the player takes a snapshot
whenever you let go of the buttons for a second, when you open the menu, when the game saves,
and every 15 seconds in between. Two files, `.retropod/resume.a` and `resume.b`, are
overwritten in turn, so one of them is always complete. Quitting a game in its menu clears them.

## Troubleshooting

- Service shell over USB-C: `screen /dev/ttyACM0`
- `.retropod/log.txt` on the `GAMES` partition, written when a game ends
- The same file says how smoothly the shelf moves ("frames per second while moving")
- Hold **Select** while switching on for the hardware tests

## Licences

RetroPod is GPL-2.0-or-later. It uses gpSP, Beetle PCE Fast and BusyBox (GPL-2.0), Linux and U-Boot
(GPL-2.0), tinyalsa (BSD), libyaml (MIT), stb (public domain), glibc (LGPL-2.1) and
the font Barlow Semi Condensed (OFL, see `app/fonts/OFL.txt`). The USB FIFO patch comes
from [f1c200s-framework](https://github.com/wdalmut/f1c200s-framework) (GPL-2.0-or-later).

**PicoDrive is not GPL.** Its licence forbids selling it or using it in a commercial
product. That applies to every card image that contains it.
