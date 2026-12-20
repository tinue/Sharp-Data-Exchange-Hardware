# Sharp-Data-Exchange-Hardware

A small interface between the 11-pin port of a Sharp pocket computer and a USB port. To the Sharp it is a CE-140F
disk drive and a CE-126P printer and cassette interface. To the computer it is a serial port and a sound card, both
without a driver. [Sharp-Data-Exchange](https://github.com/tinue/Sharp-Data-Exchange) (`sde` and its GUI) supplies
the files.

**State: the breadboard prototype of v1 is built. It takes the device select of a PC-1403 and a PC-1402, and the
PC-1402's printer output. The firmware so far is only a test of the board.**

| File | Content |
|---|---|
| [Specification.md](Specification.md) | what v1 does: the parts, the port, the USB protocol, the tests, the open points |
| [hardware/schematic.svg](hardware/schematic.svg) | the schematic: a Raspberry Pi Pico H (RP2040) and two SN74AHCT125N |
| [hardware/breadboard.svg](hardware/breadboard.svg) | the same circuit on one breadboard, laid out for the fewest pieces to plug in |
| [hardware/Wiring.md](hardware/Wiring.md) | parts, the wiring pin by pin, and every hole on the breadboard |
| [firmware/bringup](firmware/bringup/README.md) | a test firmware for the breadboard: every line by hand, the Sharp's device select, and what it prints |
| `hardware/schematic.py` | the design itself: checks the circuit and writes the three files above (`uv run --no-project hardware/schematic.py`) |
