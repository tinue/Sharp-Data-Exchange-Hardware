# Sharp-Data-Exchange-Hardware

The Sharp Pocket Interface is a small device between the 11-pin port of a Sharp pocket computer and a USB port. To a
PC-1403 it is a CE-140F disk drive, a CE-126P printer and its cassette interface. The files are on your computer, where
[Sharp-Data-Exchange](https://github.com/tinue/Sharp-Data-Exchange) (`sde`) serves them. This repository has the
interface's schematic, wiring, firmware and specification.

**This is a companion to Sharp-Data-Exchange, not a standalone floppy emulator.** The firmware handles the port and the
drive's commands; `sde` has the disk. While no `sde` command serves one, drive X: is an SD card, if one is wired to the Pico
([Without `sde`](Specification.md#51-without-sde-the-sd-card)), or has no disk.

```mermaid
flowchart LR
    S["Sharp pocket computer"] <-->|"11-pin port"| I["Sharp Pocket Interface<br/>(Raspberry Pi Pico)"]
    I <-->|"USB serial"| P["sde on your computer"]
    P <--> F["folder or floppy image"]
```

![The prototype: a Raspberry Pi Pico and two level shifters on a breadboard, with the cable to the pocket computer on the left and USB on the right](hardware/breadboard.jpg)

## State

A prototype on a breadboard. There is no finished board and no ready-made firmware file to download: you wire it and
build the firmware yourself.

| Function | State |
|---|---|
| Disk drive | works on a PC-1403: `LOAD`, `SAVE`, `FILES`, `COPY` and data files, with files from `sde`. `LOAD`, `SAVE` and `FILES` with an SD card work too. The PC-1360 has the lines for it too, but hasn't been tried. The PC-1401, PC-1402 and PC-1421 have no lines for a drive in their port |
| Printer | works on a PC-1403, a PC-1402 and a PC-1261. The PC-1245 to PC-1262 select it in the same way, but only the PC-1261 has been tried |
| Cassette, as a USB sound card | `CLOAD` works on a PC-1403 (16 KB program) and a PC-1402 (8 KB). `CSAVE` works on a PC-1402 (8 KB) and a PC-1403 (short program). Both work on a PC-1261 with a short program, `sde` taking it for a PC-1401 (`get`) or a PC-1403 (`put`) |

Only macOS has been tried on the computer's side. The firmware uses a USB ID meant for tests (1209:0001), so don't
distribute devices with it.

## Use

You need Sharp-Data-Exchange 1.2.0 or later. Until 1.2.0 is released, build it from the branch
[`dev-1.2.0`](https://github.com/tinue/Sharp-Data-Exchange/tree/dev-1.2.0). Plug the interface into the pocket
computer, then into USB. It needs no driver.

| Command | What it does |
|---|---|
| `sde put -d pc1403 sum.bas` | converts one program and offers it to the pocket computer, which loads it with `LOAD "X:SUM"` |
| `sde get -d pc1403` | receives one program, which the pocket computer saves with `SAVE "X:FILE"` |
| `sde drive host:<folder>:` | serves a folder as drive `X:` until you press Ctrl-C |
| `sde printer` | shows what the pocket computer prints |
| `sde put -d pc1403 -p "Calc-U Audio" sum.bas` | plays the program as a tape, for `CLOAD` |
| `sde get -d pc1403 -p "Calc-U Audio"` | records the tape of a `CSAVE` |

The [Sharp-Data-Exchange Manual](https://github.com/tinue/Sharp-Data-Exchange/blob/main/docs/manual.md) describes the
commands and their options.

## Build one

**Pin 2 of the Sharp's port, which Sharp calls GND, is the positive rail. Leave it open. Ground is pin 3.** Connecting
the two, even through the computer's USB ground, shorts the Sharp's batteries. Read
[Hardware](Specification.md#3-hardware) in the specification before you connect a pocket computer.

1. Wire the breadboard: a Raspberry Pi Pico H (RP2040, not a Pico 2), two SN74AHCT125N, 20 resistors and capacitors.
   [Wiring](hardware/Wiring.md) lists every part and every hole.
2. Test it with the [bring-up firmware](firmware/bringup/README.md), first without the pocket computer.
3. Build and load the [interface's firmware](firmware/interface/README.md). It needs the Pico SDK 2.3.1, with
   `PICO_SDK_PATH` set.

## What is where

| File | Content |
|---|---|
| [Specification.md](Specification.md) | what v1 does: the parts, the port, the USB protocol, the tests, the open points |
| [Code-Sharing.md](Code-Sharing.md) | how the port code is shared with the emulator Calc-U-1403 |
| [hardware/schematic.svg](hardware/schematic.svg) | the schematic, also as a [PDF](hardware/schematic.pdf) |
| [hardware/breadboard.svg](hardware/breadboard.svg) | the same circuit on one breadboard, laid out for the fewest pieces to plug in |
| [hardware/Wiring.md](hardware/Wiring.md) | parts, the wiring pin by pin, and every hole on the breadboard |
| `hardware/schematic.py` | the design itself: checks the circuit and writes the schematic, the breadboard and the wiring (`uv run --no-project hardware/schematic.py`) |
| [hardware/Perfboard.md](hardware/Perfboard.md) | the same circuit to solder on a 7 x 9 cm dot board: every hole and wire, in building order. Not built yet |
| [hardware/Perfboard-Long.md](hardware/Perfboard-Long.md) | the same again on a long, narrow dot board, 36 x 117 mm, shaped like the breadboard. Not built yet |
| `hardware/perfboard.py`, `hardware/perfboard_long.py` | the two dot boards' designs. Each writes its page and its two drawings (`uv run --no-project hardware/perfboard.py`) |
| `hardware/dotboard.py` | what both share: the check against the circuit, the drawings and the page |
| [firmware/interface](firmware/interface/README.md) | the firmware: the printer and the disk drive over USB serial, the cassette as a USB sound card |
| [firmware/bringup](firmware/bringup/README.md) | a test firmware for the breadboard: every line by hand, the Sharp's device select, what it prints, and a disk in memory |
| `firmware/common/` | the breadboard's pins and the port, used by both firmwares |
| `firmware/port11/` | the port code shared with [Calc-U](https://github.com/tinue/Calc-U), a pinned copy fetched by `firmware/port11.sh`. Not edited here |
| `protocol/frames.txt` | example messages, which the firmware and `sde` are both tested with |

## License

Copyright 2026 Martin Erzberger. Free software under the [GNU General Public License](LICENSE), version 3 or (at your
option) any later version. This covers the firmware, the hardware design and the documents.

`firmware/pico_sdk_import.cmake` comes from the Raspberry Pi Pico SDK and is under the BSD 3-Clause license in that
file.
