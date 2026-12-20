# The interface's firmware

To the Sharp it is a CE-126P printer and a CE-140F disk drive. `sde printer` (Sharp-Data-Exchange) shows on the computer
what the Sharp prints; `sde drive`, `sde put` and `sde get` give it a disk. Without one the drive answers "no disk". The
cassette is still to come.

```
cmake -S firmware/interface -B firmware/interface/build -G Ninja
cmake --build firmware/interface/build
picotool load -x firmware/interface/build/interface.uf2
```

For the load, hold BOOTSEL while plugging in USB. Without the button: `uv run --with pyserial firmware/interface/update.py`
restarts a running interface so that `picotool` finds it.

With a disk in the drive, the LED is the CE-140F's busy lamp: lit from an access until three seconds after the last one,
as long as the real drive's motor runs. Without a disk it blinks once every two seconds, and stays on while a program
listens.

The debug probe's serial port shows a log (115200 baud): each select, and what went wrong.

| File | Content |
|---|---|
| `messages.hpp` | the frames of Specification §6.1 |
| `interface.hpp` | requests, answers and the printer's buffer, without any hardware |
| `drive.hpp`, `usb_volume.hpp` | the drive, and its disk: each access is a request to `sde` (§6.4) |
| `main.cpp`, `usb_descriptors.cpp` | the two cores, and what the device tells the computer about itself |

## The tests without hardware

`protocol/frames.txt` has example frames, which `sde` is tested with too (its copy:
`crates/sharpdx-io/tests/fixtures/interface-frames.txt`).

```
c++ -std=c++20 -Wall -Wextra -Ifirmware/port11 firmware/interface/interface_test.cpp \
    firmware/port11/Port11/*.cpp -o firmware/interface/build/interface_test
firmware/interface/build/interface_test protocol/frames.txt
```
