# TrimUI Model S hardware

Measured on one unit running the stock 3.10.65 kernel built 7 January 2023, with
`probe/`. "Decoded" values are read from chip registers. "Assumed" marks anything
not yet confirmed.

## Basics

| Item | Value |
|---|---|
| SoC | Allwinner F1C200s (sun3iw1p1), ARM926EJ-S, ARMv5TE, no FPU |
| RAM | 64 MiB DDR1 at 156 MHz (PLL_DDR 0x90000c11) |
| CPU clock | 720 MHz under stock MainUI (PLL_CPU 0x90001d00). U-Boot leaves it at 408 MHz. MinUI calls 864 MHz "highest stable" |
| Bus clocks | AHB 200 MHz, APB 100 MHz, PLL_PERIPH 600 MHz |
| Console | UART1, PA2 TX / PA3 RX, 115200 8N1 |
| SD | mmc0, PF0-PF5, 4 bit, 50 MHz, card detect PE3 active low |
| Flash | SPI NAND on spi0, PC0-PC3, vendor FTL. RetroPod leaves it disabled |
| USB | OTG, PE9 ID, PE7 detect. ADB is on in stock |
| Other | ALPU authentication chip on PD15/PD16, used by stock only |

## Buttons

All active low with external pull-ups. Codes and letters are those of stock
and MinUI. Assumed: where the four face buttons are. The one stock calls Y is on the right
(seen on a device), so the letters do not follow a known layout. RetroPod therefore learns
them and names them by position: A south, B east, X west, Y north.

| Button | Pin | Code | Button | Pin | Code |
|---|---|---|---|---|---|
| Up | PA0 | UP | X | PD2 | LEFTSHIFT |
| Down | PE2 | DOWN | Y | PD19 | LEFTALT |
| Left | PE4 | LEFT | L | PD0 | TAB |
| Right | PE8 | RIGHT | R | PD1 | BACKSPACE |
| A | PD17 | SPACE | Start | PD13 | ENTER |
| B | PD12 | LEFTCTRL | Select | PD14 | RIGHTCTRL |
| Menu | PE11 | ESC | | | |

## Display

- Panel: BOE with ILI9342 controller. Stock reads ID `e3 00 00 00`. Older units
  use a different panel; the stock kernel holds several panel drivers.
- Interface: serial RGB with sync, 6 data lines, 3 clocks per pixel
  (TCON0_HV_IF 0x80000000). Data PD3-PD8, clock PD18, HSYNC PD20, VSYNC PD21. No DE.
- Reset PE1. Backlight PWM1 on PE6, 480 cycles of 24 MHz (50 kHz), active high.

Decoded timing, in clocks (3 per pixel) horizontally and lines vertically:

| | Active | Total | Back porch incl. sync | Sync | Register |
|---|---|---|---|---|---|
| Horizontal | 320 px | 1140 | 38 | 18 | 0x04730025 |
| Vertical | 240 | 277 | 6 | 4 | 0x022a0005 |

Pixel bus clock: 297 MHz / 15 = 19.8 MHz, so 19.8 MHz / 1140 / 277 = 62.7 Hz.
Framebuffer: layer 3, RGB565, 640 bytes per line.

Panel setup runs over a 3-wire, 9 bit SPI bus: clock PD9, data PD10, chip select
PD11. The first bit is 0 for a command and 1 for data. The command lists for both
panel versions (ILI9342 and GC9308) come from the stock kernel's `LCD_panel_init`
and are in `board/trimui-model-s/linux/drivers/video/fbdev/trimuifb.c`. ID register
0x04 tells them apart: ILI9342 answers `e3 00 00 00`.

## Status on the device

| Confirmed on a real unit (30 December 2026) | Not yet confirmed |
|---|---|
| Boot from SD, buttons, USB serial shell | CPU at 720 MHz under our kernel |
| ILI9342 display, page flipping, backlight | Panel at 59.7 Hz (stock: 62.7 Hz) |
| Speaker | GC9308 panel version |
| | USB drive (mass storage gadget), and changing the USB function while running |
| | Restart by software (watchdog) after an update |

## Open

- PA1 is driven high by stock and by RetroPod. Probably the speaker amplifier; the stock kernel has code
  that turns one on after sound starts and off before it stops, but does not own the pin. To find
  out: `echo 0 >/sys/class/leds/speaker/brightness` in the service shell while a game plays.
- Stock leaves HPCOM of the codec off (OM_DACA_CTRL 0xcc02823f while playing). So does RetroPod since
  30 December 2026; before, it was on.
- Battery: KEYADC read 45 of 63 with USB connected. Scale unknown, no display yet.
- USB host mode (USB-C headphones) and sleep.
