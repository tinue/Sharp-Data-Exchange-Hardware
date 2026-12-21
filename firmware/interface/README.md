# The interface's firmware

To the Sharp it is a CE-126P printer and a CE-140F disk drive. `sde printer` (Sharp-Data-Exchange) shows on the computer
what the Sharp prints; `sde drive`, `sde put` and `sde get` give it a disk. Without one the drive answers "no disk".
The PC-1245 to PC-1262 find the printer too, by their own select (Specification §4.5).
It is also the CE-126P's cassette interface: a USB sound card, "Calc-U Audio", carries the tape both ways.

```
cmake -S firmware/interface -B firmware/interface/build -G Ninja
cmake --build firmware/interface/build
picotool load -x firmware/interface/build/interface.uf2
```

For the load, hold BOOTSEL while plugging in USB. Without the button: `uv run --with pyserial firmware/interface/update.py`
restarts a running interface so that `picotool` finds it.

With a disk in the drive, the LED is the CE-140F's busy lamp: lit from an access until three seconds after the last one,
as long as the real drive's motor runs. Without a disk it blinks once every two seconds, and stays on while a program
listens. While the Sharp has the cassette on, it shows the tape instead: lit by the high tone (the lead-in and 1 bits),
dark at the low one (0 bits) and in silence. A low tone keeps it dark for 50 ms, and it is then lit for 25 ms or more,
for single bits are too short to see: it is steady in the lead-in and flickers in the data.

The debug probe's serial port shows a log (115200 baud): each select, and what went wrong. An older
Sharp shows as `SEL1=0 SEL2=1` (printer), `1 1` (clear), `1 0` (cassette) and `0 0`.

| File | Content |
|---|---|
| `messages.hpp` | the frames of Specification §6.1 |
| `interface.hpp` | requests, answers and the printer's buffer, without any hardware |
| `drive.hpp`, `usb_volume.hpp` | the drive, and its disk: each access is a request to `sde` (§6.4) |
| `tape.hpp` | samples to edges on XIN, edges on XOUT to samples, without any hardware |
| `sound_card.cpp` | the USB sound card on one side of it, the two lines on the other |
| `main.cpp`, `usb_descriptors.cpp` | the two cores, and what the device tells the computer about itself |

## The tests without hardware

`protocol/frames.txt` has example frames, which `sde` is tested with too (its copy:
`crates/sharpdx-io/tests/fixtures/interface-frames.txt`).

```
c++ -std=c++20 -Wall -Wextra -Ifirmware/port11 firmware/interface/interface_test.cpp \
    firmware/port11/Port11/*.cpp -o firmware/interface/build/interface_test
firmware/interface/build/interface_test protocol/frames.txt
c++ -std=c++20 -O2 -Wall -Wextra firmware/interface/tape_test.cpp -o firmware/interface/build/tape_test
firmware/interface/build/tape_test
```

`tape_test in.wav out.wav` sends a tape file through both directions; `sde convert out.wav` must then find the same
program in it. The file must be 48 kHz, 16 bit, mono, as `sde convert -d pc1403 -f wav` writes it.

## The sound card without a Sharp

Built with `-DSOUND_LOOP=ON`, the cassette is always on and what the computer plays comes back as if the Sharp had sent
it. **Unplug the Sharp for this.** Use a build folder of its own:

```
cmake -S firmware/interface -B firmware/interface/build/loop -G Ninja -DSOUND_LOOP=ON
cmake --build firmware/interface/build/loop
```

Start `sde get -d pc1403 -p "Calc-U Audio" back/`, then in a second terminal
`sde put -d pc1403 -p "Calc-U Audio" sum.bas`. The received program must be the one that was sent.

`sound_test.py` starts and stops playing and recording 60 times (its first lines say how to run it).
