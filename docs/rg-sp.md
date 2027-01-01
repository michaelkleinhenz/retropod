# RetroPod on the Anbernic RG SP

**State: built and tested in an emulated 64-bit computer, not yet on the device itself.** Everything
that depends on the real hardware (display panel, buttons, sound, lid, battery, sleep, USB) follows
the Linux patches and device trees of [ROCKNIX](https://github.com/ROCKNIX/distribution), which
supports this device. This page says what to look at when one is at hand.

## First start

1. Take out the card that came with the device and keep it. It holds the original system; RetroPod
   changes nothing inside the device.
2. Write `retropod.img` for the RG SP onto another card and put it into the slot **TF1**.
3. Switch on with the power key. Without a cable: on a charger the device stays off and only charges.

What should happen, and what it means if it stops there:

| What you see | How far it got | If it stays like that |
|---|---|---|
| Nothing, no light | The memory could not be set up | Write `u-boot-lpddr4.bin` instead, see below |
| Red light | U-Boot is running | It finds no kernel: is the card in TF1? |
| Green light, screen dark | Linux is running | The service shell over USB-C, and the report |
| Coloured pixels become a name | Everything up to the display works | |

After about half a minute the first start writes `report.txt` to the drive `SYSTEM`, whatever the
screen shows. It has all that is needed to find a fault. Delete it and the next start writes a new
one; `savelog` in the service shell does the same at once. If the kernel crashed, its last words are
in `.retropod/crash.txt` on `GAMES` after the next start.

The service shell: connect a computer, then `screen /dev/ttyACM0` on Linux, `screen /dev/cu.usbmodem*`
on a Mac.

To try the other memory setting (only if there is no light at all), from Linux:

    sudo dd if=u-boot-lpddr4.bin of=/dev/CARD bs=1024 seek=8 conv=fsync

## To check on the device

- [ ] Lights: red, then green. Time until the picture appears
- [ ] Display: whole picture, right colours, no flicker. `display: 720x480, 60.0.. Hz` in the log
- [ ] Every button, L2 and R2 too. Letters on the screen match those on the buttons
- [ ] Speaker and headphones, volume keys, no noise at volume 0
- [ ] Battery level and charging sign on the shelf
- [ ] Lid and power key: sleeps, wakes up again with picture and sound. `slept .. s` in the log
- [ ] How much the battery loses in a night of sleep
- [ ] Hold the power key: switches off. The next start offers to continue
- [ ] USB: the drive appears on a computer, speed of copying
- [ ] Second card, FAT32 and exFAT
- [ ] GBA, SNES and Neo Geo at full speed (`.retropod/log.txt`), and how warm it gets
- [ ] Rumble in a GBA game that has it

## Hardware

Nothing in this table was measured by this project. It is from ROCKNIX and the Linux kernel.

| Item | Value |
|---|---|
| SoC | Allwinner H700 (H616 family), 4x Cortex-A53 up to 1.4 or 1.5 GHz, depending on the chip |
| RAM | 1 GB LPDDR3 at 672 MHz, 1.2 V (reported by users of ROCKNIX; the older devices have LPDDR4) |
| Display | 3.4", 720x480 in 71 x 48 mm, RGB interface, setup over SPI. 813 x 533 clocks at 26 MHz: 60.0 Hz |
| Cards | TF1 on mmc0 (the system), TF2 on mmc2 |
| Power | AXP717: battery, charger, power key |
| Sound | Converter in the SoC, amplifier on PI5, headphone detection PI3 |
| USB | USB-C, device only in RetroPod |
| Lid | PE7, low when closed |
| Lights | Green PI12, red PI11 |
| Motor | PWM2 on PH2 |
| Console | UART0 on PH0/PH1, 115200 8N1, pads inside |

| Button | Pin | Button | Pin | Button | Pin |
|---|---|---|---|---|---|
| A | PA0 | Up | PA6 | L1 | PA10 |
| B | PA1 | Down | PE0 | L2 | PA11 |
| X | PA3 | Left | PA8 | R1 | PA12 |
| Y | PA2 | Right | PA9 | R2 | PA7 |
| Select | PA5 | Start | PA4 | Menu | PE3 |
| Volume + | PE1 | Volume - | PE2 | | |

## What is different from the TrimUI Model S

- **The letters are those on the buttons**: A is on the right, B below, X above, Y on the left, as on a
  Game Boy Advance. What a game calls A is still always A.
- The shelf has twice the resolution and is a little wider. GBA games fill the screen exactly, every pixel
  of the game three by three. Scaling "Sharp" stands in the place of "Original": the largest whole multiple.
- The display keeps its 60.0 Hz and the games follow it, with the sound: a GBA game runs 0.5 % faster
  than on the console, a Neo Geo game 1.4 %.
- The volume has keys, so there is one for all games. All other settings still belong to each game.
- "Speed": normal is 1200 MHz, fast is all that the chip can do.
- SNES games run in the current Snes9x, which also knows the additional chips of some cartridges.
- It sleeps after four minutes on the shelf, unless it is charging.

## Not there yet

HDMI, Wi-Fi, Bluetooth, and systems that would need the faster processor, such as the PlayStation.

## How it is built

TF-A 2.12 with ROCKNIX's sleep support, U-Boot 2026.01, Linux 7.3 with the patches in `linux/patches`. The
kernel is 64 bit, RetroPod and the emulators are 32 bit: their fastest parts are written in 32-bit ARM
assembler. Everything runs from a file system inside the kernel, as on the TrimUI.

The same kernel starts in an emulator:

    qemu-system-aarch64 -M virt -cpu cortex-a53 -smp 2 -m 1024 -kernel out/Image \
        -append "console=ttyAMA0 quiet" -global virtio-mmio.force-legacy=false \
        -drive if=none,id=d,format=raw,file=out/retropod.img -device virtio-blk-device,drive=d \
        -device virtio-gpu-device,xres=720,yres=480 -device virtio-keyboard-device -serial stdio

There, Ctrl is A, Alt is B, Space is X, Shift is Y, Esc is Menu. The emulated display does not
survive sleeping. `tests/tools/fakekeys.c` presses the buttons of the real device.
