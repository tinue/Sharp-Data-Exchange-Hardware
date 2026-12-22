# Bring-up firmware

Tests the breadboard, first alone and then with a Sharp. It is not the start of the real firmware,
but it already runs the port code that Calc-U-1600 and the real firmware share ([port11.sh](../port11.sh) fetches it).

## Build and load

Needs the Pico SDK 2.3.1, with `PICO_SDK_PATH` set.

```
cmake -S firmware/bringup -B firmware/bringup/build -G Ninja
cmake --build firmware/bringup/build
picotool load -x firmware/bringup/build/bringup.uf2
```

For the first load, hold BOOTSEL while plugging in USB. Later, `picotool load -f -x …` does it without the button.
After loading with OpenOCD through a debug probe, also run `picotool reboot -f`: OpenOCD's reset leaves core 1 stopped.
The LED then blinks once a second. Open the console with `screen /dev/cu.usbmodem…` (leave it with Ctrl-A, K, Y)
and type `?` for the commands.

## 1. Without the Sharp

Type `t`. It sets each output high alone and lists the inputs that follow. The jumpers go between the pins of the plug
that goes into the Sharp. Change them only with USB unplugged.

| Jumpers | Expected |
|---|---|
| none | all inputs low at rest; every output reaches "nothing" |
| 9–4 and 6–7 | ACK -> BUSY, XIN -> XOUT, the others nothing |
| 11–4, then 10–4, 5–4, 8–4 | IO1, IO2, DOUT, DIN -> BUSY, one at a time |
| 9–11, then 9–10, 9–5, 9–8 | ACK -> IO1, IO2, DOUT, DIN, one at a time |

An additional follower is a short or a wrong wire. The test can't measure voltages. With a meter from the line to pin 3,
and no jumpers: `A`, `X` and `dF` must give a little under 5 V on their lines, `a`, `x`, `d0` and `r` about 0 V.

## 2. With the Sharp

Unplug USB, remove all jumpers, switch the Sharp off and plug in the connector, pin 1 towards the Sharp's back edge.
Then plug in USB, type `m` (the LED blinks fast) and switch the Sharp on. Don't use `t` or the manual commands here.

| On a PC-1403 | Expected |
|---|---|
| `LPRINT "A"` | `select 0F`, `select 20`, `printer code 0F`, `select 20`, then the line and `printer code 0E` |
| `FILES "X:"` | `DATA.TXT`, then with ENTER `HELLO.BAS` |
| `LOAD "X:HELLO"`, then `RUN` | `HELLO FROM PICO`, then with ENTER 42 |
| `SAVE "X:T"`, `NEW`, `LOAD "X:T"` | the program is back |

The disk is a small one in the Pico's memory (`test_disk.hpp`). It starts afresh whenever `m` turns the monitor on.
The console shows every byte of a disk command, in both directions. On a PC-1401 or PC-1402 only printing
works: `LLIST`, or `LPRINT` in a program. "ABORTED after 0 bits" means that
it didn't see ACK go high (Specification, H1).

Lost bits (`00` for 20, `01` for 41) mean that DOUT is too low at the Pico. To measure it, wire I14 to I10 (DOUT to
GP26) and I17 to I9 (XOUT to GP27): `s` then shows both voltages, and `e` with the monitor records them with every edge.
At its start, and with `p`, the firmware looks for the 33 kΩ to ground of each input and switches off the internal
pull-down only where it finds one. Unplug the Sharp for this.

## 3. The SD card

For v2 (Specification §11). A 3.3 V microSD module is wired as [Wiring](../../hardware/Wiring.md) reserves the pins;
tested with Adafruit's "MicroSD card breakout board+", which takes 5 V:

| Module | Pico |
|---|---|
| 5V, GND | 5 V rail, ground rail |
| CLK, DI, DO, CS | GP2, GP3, GP4, GP5 |
| CD, can stay open | GP8 |

The card must be FAT32 or FAT16, not exFAT. Unplug the Sharp and type `c`. The test shows the card and its file system,
then writes a file, reads it back and compares it, at 1, 4 and 12.5 MHz. It ends with `SD card PASSED`. It deletes its file,
`SHARP-INTERFACE-TEST.TMP`, and touches no other. All transfers carry checksums: a bad wire gives an error with its reason.

## The logic's own test

```
c++ -std=c++20 -Wall -Wextra -Ifirmware/port11 -Ifirmware/common firmware/bringup/port_test.cpp firmware/port11/Port11/*.cpp -o firmware/bringup/build/port_test
firmware/bringup/build/port_test
```

## The port with the older Sharps' ROMs

`rom_test.py` lets the ROMs of a PC-1261 and a PC-1251 print, list and `CSAVE` through the port code. They run in the
emulator [sc61box](https://github.com/woriguchi/sc61box), which must be on the computer, with the ROM files, which
are not here.

```
c++ -std=c++20 -O2 -shared -fPIC -Ifirmware/port11 -Ifirmware/common firmware/bringup/rom_port.cpp \
    firmware/port11/Port11/*.cpp -o firmware/bringup/build/rom_port.dylib
PYTHONPATH=<sc61box> SC61BOX_ROM=<ROM folder> uv run --no-project --with pygame-ce --with pillow \
    python firmware/bringup/rom_test.py firmware/bringup/build/rom_port.dylib
```

The ROM folder holds `cpu-1260.rom`, `bas-1260.rom`, `cpu-1251.rom` and `bas-1251.rom`.
