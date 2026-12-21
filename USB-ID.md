# A USB ID of our own: the request to pid.codes

State 2026-12-21: prepared, paused, **nothing sent**. There is no fork and no pull request yet. This file holds all that
is needed to go on; delete it when the ID is merged and in use.

## Decisions and reasons

- The firmware uses pid.codes' test ID 1209:0001, which must not be on devices that are distributed. `sde` finds the
  interface by this ID alone (`crates/sharpdx-io/src/serial.rs`), so somebody else's test device could be mistaken for it.
- We ask [pid.codes](https://pid.codes/howto/) for **1209:5DE0** ("SDE"). On 2026-12-21 it was free, in the list and in
  the 156 open pull requests. 1403 is not possible: 0000 to 1FFF are reserved.
- One ID covers the whole device, the serial port and the sound card.
- Fallback: a product ID under Raspberry Pi's vendor ID 2E8A. It ties the ID to their chip.

## What the reviewers ask for

From the comments on earlier requests in `pidcodes/pidcodes.github.com`:

- Requests stall for closed hardware, for PDFs or Gerbers without an editable source, and for a development board
  without a wiring diagram or picture. No declined case like ours (open, wired by hand, no PCB) was found.
- Similar ones were merged: #1249 (no PCB, a wiring diagram), #1244 (Pico and wiring diagram), #1280, #1281.
- They want a PDF or PNG of the schematic and a photo: both are in commit `fc40dc8`.
- No Claude attribution in the commit (#1273), and the applicant as the only committer (#1296). The note stays in the
  pull request's text.
- If they ask for an editable schematic: it is `hardware/schematic.py`.

## To do

1. Push `main` of this repository; the request links the PDF and the photo.
2. Check that 5DE0 is still free, in [the list](https://pid.codes/1209/) and in the open pull requests.
3. Fork `pidcodes/pidcodes.github.com` to `tinue`, make a branch `sharp-pocket-interface-5de0`, and add the two files below.
4. Run `uv run --no-project --with python-frontmatter python test/validate_pids.py` there. It passed on 2026-12-21.
5. Commit as "Add org tinue and 1209/5DE0 for Sharp Pocket Interface", without attribution lines. Push, and open the
   pull request with the title and text below.
6. Answer reviewers in the pull request, and mention them with @.
7. Only after the merge, change the ID:
   - `firmware/interface/usb_descriptors.cpp` (`kProduct`; also raise `bcdDevice` when the USB functions change, because
     computers may remember the old ones) and `firmware/interface/update.py`
   - `sde`: match 1209:5DE0; for a transition also 1209:0001, if the product name is "Sharp Pocket Interface"
   - `README.md` (the warning about the test ID) and `Specification.md` (H4)

## File `org/tinue/index.md`

~~~~markdown
---
layout: org
title: Martin Erzberger
site: https://github.com/tinue
---
Open-source tools and hardware for Sharp pocket computers.
~~~~

## File `1209/5DE0/index.md`

~~~~markdown
---
layout: pid
title: Sharp Pocket Interface
owner: tinue
license: GPL-3.0-or-later
site: https://github.com/tinue/Sharp-Data-Exchange-Hardware
source: https://github.com/tinue/Sharp-Data-Exchange-Hardware
---
Connects the 11-pin port of a Sharp pocket computer, such as the PC-1403, to USB. To the pocket computer it is a CE-140F disk drive and a CE-126P printer; the program `sde` on the computer serves the files over USB serial. It is built from a Raspberry Pi Pico (RP2040) and two SN74AHCT125N level shifters, with firmware in C++ on the Pico SDK and TinyUSB. The schematic, the wiring and the firmware are in the same repository, all under GPL-3.0-or-later.
~~~~

## Pull request

Title: Add org tinue and 1209/5DE0 for Sharp Pocket Interface

The half sentence about the cassette was proposed last and is not yet confirmed. Bring it up to date before sending.

~~~~markdown
Requesting PID `1209:5DE0` for the Sharp Pocket Interface, and an org page for me (`org/tinue`). It is my first PID.

The device connects the 11-pin port of Sharp pocket computers such as the PC-1403 to USB, as a disk drive and a printer, and, in development, a cassette interface as a USB sound card. It is a Raspberry Pi Pico with two level shifters.

- Repository: https://github.com/tinue/Sharp-Data-Exchange-Hardware
- Licence: GPL-3.0-or-later for the firmware and the hardware design ([LICENSE](https://github.com/tinue/Sharp-Data-Exchange-Hardware/blob/main/LICENSE))
- Schematic: [PDF](https://github.com/tinue/Sharp-Data-Exchange-Hardware/blob/main/hardware/schematic.pdf); its editable source is [schematic.py](https://github.com/tinue/Sharp-Data-Exchange-Hardware/blob/main/hardware/schematic.py)
- Photo of the prototype: [breadboard.jpg](https://github.com/tinue/Sharp-Data-Exchange-Hardware/blob/main/hardware/breadboard.jpg)
- Layout: [breadboard wiring](https://github.com/tinue/Sharp-Data-Exchange-Hardware/blob/main/hardware/Wiring.md) and a [perfboard version](https://github.com/tinue/Sharp-Data-Exchange-Hardware/blob/main/hardware/Perfboard.md). There is no PCB.
- USB descriptors: [usb_descriptors.cpp](https://github.com/tinue/Sharp-Data-Exchange-Hardware/blob/main/firmware/interface/usb_descriptors.cpp)

The prototype works with the test PID 1209:0001. The companion program [`sde`](https://github.com/tinue/Sharp-Data-Exchange) finds the device by its USB ID, so it needs a unique one before others build it.

`test/validate_pids.py` passes.

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01HCQnXbYkobRujM8JPbentm
~~~~
