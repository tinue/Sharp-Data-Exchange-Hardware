# Sharp-Data-Exchange-Hardware

A small interface between the 11-pin port of a Sharp pocket computer and a USB port. To the Sharp it is a CE-140F
disk drive and a CE-126P printer and cassette interface. To the computer it is a serial port and a sound card, both
without a driver. [Sharp-Data-Exchange](https://github.com/tinue/Sharp-Data-Exchange) (`sde` and its GUI) supplies
the files.

**State: the breadboard prototype of v1 is built. What a PC-1403 and a PC-1402 print appears
on the computer with `sde printer`. A PC-1403 loads and saves programs and data files over USB with `sde put` and `sde drive`. The
cassette is still to come.**

| File | Content |
|---|---|
| [Specification.md](Specification.md) | what v1 does: the parts, the port, the USB protocol, the tests, the open points |
| [hardware/schematic.svg](hardware/schematic.svg) | the schematic: a Raspberry Pi Pico H (RP2040) and two SN74AHCT125N |
| [hardware/breadboard.svg](hardware/breadboard.svg) | the same circuit on one breadboard, laid out for the fewest pieces to plug in |
| [hardware/Wiring.md](hardware/Wiring.md) | parts, the wiring pin by pin, and every hole on the breadboard |
| [firmware/interface](firmware/interface/README.md) | the real firmware: USB serial, the printer and the disk drive |
| [firmware/bringup](firmware/bringup/README.md) | a test firmware for the breadboard: every line by hand, the Sharp's device select, what it prints, and a disk in memory |
| `firmware/common/` | the breadboard's pins and the port, used by both firmwares |
| `protocol/frames.txt` | example messages, which the firmware and `sde` are both tested with |
| `firmware/port11/` | the port code shared with Calc-U-1403, a pinned copy fetched by `firmware/port11.sh`. Not edited here: see [Code-Sharing.md](Code-Sharing.md) |
| `hardware/schematic.py` | the design itself: checks the circuit and writes the three files above (`uv run --no-project hardware/schematic.py`) |
| [hardware/Perfboard.md](hardware/Perfboard.md) | the same circuit to solder on a 7 x 9 cm dot board: every hole and wire, in building order. Not built yet |
| `hardware/perfboard.py` | that board's design: checks it against the circuit and writes `Perfboard.md` and its two drawings (`uv run --no-project hardware/perfboard.py`) |
