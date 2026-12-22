# Sharp 11-pin port to USB: specification, v1

Status: 2026-12-21. The printer and the disk drive work on a PC-1403. `CLOAD` works on a PC-1403 and a PC-1402, `CSAVE` too, with 8 KB on the PC-1402 and a short program on the PC-1403; §9 step 3 is not finished. The printer works on a PC-1261 too; so does its cassette, both ways, with a short program. Open points are in §10.

Marks: **[ROM]** and **[HW]** facts come from the documents below. **[DS]** is a chip's datasheet. **[Choice]** is
decided here. **[Assumed]** must be checked on hardware.

| Short name | Document |
|---|---|
| CE-140F spec | `CE-140F-Disk-Drive.md`, Calc-U, `products/calc-u-1600/sc61860/docs/developer/` |
| CE-126P spec | `CE-126P-Printer.md`, same folder |
| Port reference | `Shared/11-Pin-Port.md`, PC-1403-Ref |
| Tape reference | `Shared/Tape-Format.md`, PC-1403-Ref |

This document doesn't repeat them. Where it differs from one of them without saying so, they win.

## 1. What it is

| The Sharp sees | The computer sees | Carries |
|---|---|---|
| CE-140F, drive X: | USB serial port (CDC) | files, as requests from the device to `sde` (§6) |
| CE-126P printer | the same serial port | the printer's own codes |
| CE-126P cassette interface | USB sound card (§7) | the tape's sound, both ways |

| Sharp | Drive | Printer | Cassette |
|---|---|---|---|
| PC-1403, PC-1403H, PC-1360 | yes | yes | yes |
| PC-1401, PC-1402 | no: their port lacks IO1 and IO2 | yes | yes |
| PC-1421 | no | should work like the PC-1401 [Assumed] | same |
| PC-1245 to PC-1262 | no | yes, by SEL1 and SEL2 (§4.5): a PC-1261 [HW], the others [Assumed] | yes (§4.5): a PC-1261 [HW], the others [Assumed]. `sde` has no such device yet: a two-line program came with `-d pc1401` and went back with `-d pc1403` |

## 2. Who does what

| Task | Firmware | `sde` / GUI |
|---|---|---|
| Select, handshakes, time-outs, BRK | yes | – |
| The older Sharps' printer codes for 0 and O (§4.5) | yes | – |
| Disk commands, sums, `INPUT#` items, the closing 1A | yes | – |
| Names, files, replacing, the folder | – | yes |
| Converting: tokenizing, text and its line ends, `.asm` | never | for `put` and `get` (§6.4), all of it by `libsharpdx` |
| Printer codes to text and paper | – | yes |
| Tape: pulses to samples and back | yes | – |
| Tape: files to sound and back | – | yes |

Three rules follow from this:

- **Firmware and `sde` together are the disk drive.** The firmware has the port and the commands, `sde` the disk.
- **The firmware never looks inside a file.** It doesn't know whether `sde` converted it. It handles only what a real
  CE-140F does with the bytes (CE-140F spec, §5).
- **The drive logic asks a file store, not USB.** The store is `sde`, or an SD card with the same operations (§5.1), and
  the drive logic is the same for both.

## 3. Hardware

A prototype on a breadboard. It is the only design for now; a board comes after it works.
[Schematic](hardware/schematic.svg), [breadboard](hardware/breadboard.svg), [parts and wiring, pin by pin](hardware/Wiring.md).

| Part | Why |
|---|---|
| Raspberry Pi Pico H, RP2040 stepping B2 | USB device with the transfer type sound needs, 264 KB RAM, headers and a socket for the debug probe. Its inputs don't have the RP2350's erratum E9, so they need no buffers |
| SN74AHCT125N, U2 and U3, at 5 V | raise the outputs from 3.3 V to 5 V. AHCT reads high from 2.0 V [DS]. U2 has ACK, DIN, IO2 and IO1; U3 has XIN and DOUT, and two spare gates. The four data lines can be released together |
| 22 kΩ before each input, 33 kΩ from it to ground | divide the Sharp's high to what the Pico allows |
| 2.2 kΩ in each output to the Sharp | limits the current to under 3 mA if both sides drive a line, as after a BRK |

[Choice] The breadboard is laid out for few pieces to plug in: 20 resistors and capacitors and 25 wires, 13 of them short ones
to a rail.

- **One Pico pin serves each data line in both directions.** It is wired to the buffer's input, and through 22 kΩ to
  its output. §4.1 has the order in which the firmware must switch.
- **The Pico's internal pull-downs of the six inputs must be off.** They are on after reset [DS] and would lower the
  inputs too much. They can't replace the 33 kΩ: the prototype's measured about 44 kΩ at 2.4 V instead of the data
  sheet's 50 to 80 kΩ, and with 47 kΩ in series DOUT reached only 1.5 V during a select, so bits were lost [HW].
- **Don't connect a Sharp with more than 6.0 V between pins 3 and 2.** It gives the Pico up to 3.74 V, and 3.8 V is the
  absolute maximum [DS]. The three at hand have 5.5 to 5.72 V at rest [HW], at most 3.57 V at the Pico. A high is read
  safely from 3.7 V up. A PC-1403 with 5.1 V at rest gives only 3.8 to 3.9 V on DOUT during a select, with a load of
  57 kΩ as with 202 kΩ. The Pico then gets 2.19 V on DOUT and 2.55 V on XOUT. A PC-1402 with 5.7 V
  gives it 3.0 V or more on both, and never more than 3.25 V [HW].
- An input loads a line with about 56 kΩ, four times as much as the real CE-140F's 220 kΩ, and pulls it low when nobody
  drives it (H2).
- **Sharp's "GND" (pin 2) is the positive rail. It stays open. Ground is pin 3.** A connection between pins 2 and 3
  through the computer's USB ground would short the Sharp's batteries.
- The interface must be alone on the port: it drives ACK low as well as high, so a CE-126P or CE-140F beside it
  would collide with it.
- It takes its power from USB, never from the Sharp.
- Don't leave it plugged into the Sharp without USB for long. Lines the Sharp drives high then feed up to about 2 mA
  each into the unpowered chips.
- The dividers make the edges a little slower. The Pico's inputs have Schmitt triggers, which must stay on. **The firmware ignores
  changes shorter than 2 µs** on all inputs.

## 4. Firmware: the port

### 4.1 Pins

| Lines | GPIO |
|---|---|
| In: BUSY, XOUT | 14, 18 |
| In and out: IO1, IO2, DOUT, DIN = nibble bits 0–3 | 19–22 |
| Out: release the nibble (1 = released) | 28 |
| Out: ACK, XIN | 12, 13 |
| Debug UART: TX, RX | 0, 1 |
| Never used (§8.3, E5) | 15 |

At rest: ACK low, XIN low, nibble released, GP19 to GP22 inputs, all internal pull-downs of the inputs off, also those of GP26 and GP27 (the measuring wires). The firmware drives the nibble only while it sends a
byte to the Sharp:

1. To send: set the four pins' levels, make them outputs, then GP28 low.
2. To release: GP28 high, then make the four pins inputs. Wait 5 µs before reading them.

While it drives the nibble, the firmware can't see what is really on the lines.

### 4.2 Select

As in the port reference, protocol 2, with these points:

1. XOUT high for 1 ms without an edge starts a select [Choice]. Tape tones change every 125 or 250 µs; a select holds
   XOUT for about 40 ms before the Sharp looks at ACK [ROM].
2. XOUT alone starts it. The PC-1401 leaves DOUT low, the PC-1403 raises it with XOUT [ROM].
3. All eight bits of every code are acknowledged. At that point the code isn't known yet.
4. The code counts when XOUT falls after the eighth bit:

| Code | Answer | Then |
|---|---|---|
| 41 | ACK high at once for 8 ms | a disk frame (§4.3) |
| 45 | the same | store and close all open files |
| 0F | the same | nothing |
| 20 | none | printer bytes (§4.4) |
| 10 / 00 | none | cassette on / off (§7) |
| other | none | nothing |

5. **A rise of XOUT that starts a select ends whatever was under way.** The nibble is released at once, queued bytes
   are dropped, and a file being saved is discarded (§5). The cassette stays on until code 00.
6. Code 45 must drop ACK after its 8 ms even if `sde` doesn't respond: the Sharp waits for that without a limit [ROM].

### 4.3 Disk bytes

CE-140F spec, §3.3. ACK stays low 1 ms before the first byte of an answer.

| Wait | Limit, then ACK low, nibble released, wait for a select [Choice] |
|---|---|
| inside a byte | 3 s |
| between two bytes of a frame | 12 s |

### 4.4 Printer bytes

CE-126P spec, §1. The firmware collects the codes and sends them on at each 0D, and at the latest after 100 ms.

**The printer is always there** [Choice]. On the PC-1401 a missing printer shows only at the start of the select,
before the code is known, so a device that is present can't refuse it. With no program listening, the last 32 KB are
kept in RAM and sent when one starts. If older lines were dropped, the message says how many bytes.

It prints as fast as the Sharp sends, without the real printer's 1.25 s a line. If the buffer to USB is full, ACK
stays high after a byte, and the Sharp waits as for a busy printer.

### 4.5 The older Sharps: SEL1 and SEL2

The PC-1245 to PC-1262 don't select with a code on XOUT but with two lines, SEL1 = IO1 (pin 11) and SEL2 = IO2 (pin 10):

| SEL1 | SEL2 | Meaning | The interface |
|---|---|---|---|
| L | L | nothing | ACK low |
| L | H | printer | takes bytes, as after select 20 |
| H | H | ACL | drops a byte begun |
| H | L | cassette on, for as long as the lines stay so | as between select 10 and 00 |

From the PC-1261's ROM, which is the same in the PC-1260 and PC-1262 [ROM]. The addresses are its own:

- **It looks for the printer** (CBDC) with ACL, then SEL2 alone. ACK must be low, then rise within about 1 ms after BUSY.
  A second ACL drops this one bit. No answer is an error.
- **A line** (A305) is SEL2 high, 24 codes, 0D, SEL2 low. There is no 0E or 0F.
- **A byte** (A282) is the later Sharps': LSB first, DOUT set before BUSY rises. ACK low is "ready", ACK high "taken". While DIN is low
  the wait for "ready" has no limit; the others are 2.5 to 3 s.
- **SEL1 is high from the start to the end of a tape operation** (9B15, 9AF2). There is no other signal for off.
- The PC-1250, PC-1251, PC-1255 and PC-1245 have the same steps with slightly different waits.

**Not to be confused with a nibble for the drive,** which is on the same two lines. The time tells them apart: a SEL stands
at least 0.88 ms before BUSY rises, a nibble of a PC-1403 or PC-1360 less than 0.5 ms [ROM]. A SEL therefore counts
once it stood for 650 µs with BUSY low and with no nibble of the interface's own on the lines [Choice]. From then until
both lines are low, the select of §4.2 and the drive see a port at rest. So the interface doesn't have to be told which
Sharp it is on, and Sharps can be exchanged while it runs.

A printer that must wait (§4.4) never keeps ACK high before the first byte after a SEL: the Sharp would take it for a missing
printer.

**Codes.** These Sharps send 30 for the digit 0 and 4F for the letter O, the later ones F0 and 30 [ROM]. The firmware turns
the first into the second [Choice], so that `PRINT` (§6.5) has one alphabet and `sde` needs no word of the model. All
other codes stay as they are. What is lost is that a real printer draws the older Sharps' 0 without a slash.

## 5. Firmware: the drive

CE-140F spec, §4 and §5, complete, with these points:

| Point | v1 |
|---|---|
| The drive | always answers while the interface has power. Without `sde`, X: is the SD card; without one too, commands get 15, "no disk", at once (§5.1) |
| Number of drives | one or two, as `sde` says with `DRIVES` (§6.3); one until then |
| X:, and Y: with two drives | what `sde` serves there: a host drive, a floppy image or the temporary disk of a `put` or `get`. The firmware doesn't know which. A drive with nothing in it gives 15 |
| Y: with one drive | there is no Y:, as with a real CE-140F. Y: means the disk in X:, and a `COPY` between the two letters asks for the other disk (below) |
| `INIT` | not supported: 1A, so the Sharp shows ERROR 8 and nothing is changed. Making a new, empty floppy image is a matter for the program |
| `OPEN … FOR INPUT` | the file as it was at `OPEN`. Later changes on the computer don't show |
| `OPEN … FOR OUTPUT` / `APPEND` | written to a new file, which replaces the old one at `CLOSE`. `APPEND` starts with the old content |
| `SAVE` | the same. The last status is sent only after `COMMIT` (§6.4) succeeded |
| BRK during a `SAVE` | the new file is discarded, the old one stays |
| BRK otherwise | files opened with `OPEN` stay open |
| `COPY` within a letter, or between two drives | at once, by the firmware, with read and write requests |
| `COPY` between X: and Y: with one drive | the firmware opens the sources and answers FF; the Sharp shows "INSERT DISK INTO Y:". The user changes the disk in `sde` and presses ENTER. The firmware then writes to the disk that is in now |
| `FILES` | the list as it was at command 05 |
| `DSKF` | the store's free space, at most FFFFFF |
| No answer from `sde` within 8 s | 1D. The Sharp gives up after about 10 s |

### 5.1 Without `sde`: the SD card

[Choice] Who has X: is decided anew at each disk command:

| `sde` serves X: | SD card | X: is |
|---|---|---|
| yes | in or not | what `sde` serves |
| no | in | the card's root folder, like a host drive |
| no | not in | a drive without a disk: every command gives 15 |

- "Serves" is from `SERVE` on to `SERVE` off or the end of the connection. A program that only listens to the printer
  leaves the card in X:.
- Before the change, the files open on the card are written.
- The card is recognized by asking it, not by its detect line, which can stay open. A card without FAT12, FAT16 or FAT32 gives 1F.
- There is no Y: without `sde`. A `COPY` between X: and Y: can't change to another card, for the sources stay on the first.
- `DSKF` is the card's free space only if the card has it noted. Counting could take longer than the Sharp waits; it is then FFFFFF.
- Files get the date 2026-01-01: there is no clock.

Status codes are those of the CE-140F spec, §4.2. `sde` uses the same codes, and the firmware passes them on.

## 6. USB serial: the protocol

### 6.1 Frames

```
COBS( type:1  id:2  body:0…512  crc:2 )  00
```

- Numbers are little-endian. The CRC is CRC-16/CCITT-FALSE over type, id and body.
- A byte 00 always ends a frame, so either side finds the next frame after a disturbance.
- A reply has the request's id, its type plus 80, and a body that starts with a status: 00 is success. After another
  status nothing follows.
- Each side counts its own ids. A reply whose id nobody waits for is ignored. This is how an answer that comes after a
  BRK gets lost safely.
- A frame with a wrong CRC is dropped; the time-out handles the rest. An unknown type gets status 19.

### 6.2 Connection

- The program opens the port (DTR on) and sends `HELLO`. Without it the device sends nothing.
- `HELLO` starts afresh: serving is off, handles are gone, unfinished files are discarded.
- Serving ends at `SERVE` off, when the port closes (DTR off) or when USB goes to sleep.
- To change a disk, `sde` sends `SERVE` off and on for that drive. Handles that `OPEN` gave before stay readable until
  `CLOSE`: a `COPY` with one drive reads its sources after the change.
- At `SERVE` off the device first commits its open data files, as a real disk change would. If the port just vanished,
  `sde` does the same with the files it holds from `OPEN … FOR OUTPUT`, and discards an unfinished `SAVE`.
- The replies to `SERVE` and `DRIVES` come once the Sharp's command under way is finished and, at `SERVE` off, the open
  files are written. The device sends those requests first, so the program goes on answering while it waits.
- `LISTEN` can be repeated and is answered at once. The program sends it after 3 s of silence: without an answer the device
  has started afresh, as after the computer's sleep, and the program begins again with `HELLO`.
- Before `HELLO` a request gets no answer. A request whose body has the wrong length gets status 19, as an unknown one.
- The protocol version is one number. It goes up with every incompatible change. `sde` refuses a newer one and offers
  the firmware update for an older one.

### 6.3 From the program

| Type | Name | Body | Reply after the status |
|---|---|---|---|
| 01 | `HELLO` | protocol version:1 | protocol version:1, firmware version:3, hardware version:1, stores:1 (bit 0 USB, bit 1 card), serial number:8 |
| 02 | `SERVE` | drive:1 (0 X:, 1 Y:), on:1 | –. On puts a disk into the drive, off takes it out. Y: with one drive: 15 |
| 03 | `LISTEN` | events:1 (bit 0 printer, bit 1 cassette) | – |
| 04 | `UPDATE` | `55 50 44 54` | –; the device then restarts as the Pico's USB drive for a `.uf2` |
| 05 | `DRIVES` | count:1 (1 or 2) | –. 1 after `HELLO`. Only while nothing is served |

### 6.4 From the device: the file store

A *name* is 11 bytes, 8 + 3, space-padded, in the Sharp's codes. *attr* bit 0 is P, protected.

The device chooses the *handle*, 2 bytes, with `OPEN` and `CREATE`; it belongs to the connection.

| Type | Name | Body | Reply after the status |
|---|---|---|---|
| 20 | `LIST` | drive:1, first:2 | total:2, then as many entries as fit: name:11, attr:1, sorted by name. first = 0 takes a new list |
| 21 | `OPEN` | handle:2, drive:1, name:11 | size:4, attr:1 |
| 22 | `READ` | handle:2, offset:4, length:2 | the bytes. length is at most 511, so that the reply fits a frame |
| 23 | `CREATE` | handle:2, drive:1, name:11, data:1, keep:4 | – |
| 24 | `WRITE` | handle:2, offset:4, bytes | –; at most 506 bytes fit |
| 25 | `COMMIT` | handle:2 | –; the file is now in place under its name |
| 26 | `CLOSE` | handle:2 | –, and the device doesn't wait for it; a file that isn't committed is discarded |
| 27 | `DELETE` | drive:1, name:11 | – |
| 28 | `RENAME` | drive:1, old:11, new:11 | – |
| 29 | `PROTECT` | drive:1, name:11, on:1 | – |
| 2A | `FREE` | drive:1 | bytes:4 |

`CREATE`: data = 1 is a data file from `OPEN`, 0 a `SAVE` or `COPY`; §6.2 needs this. keep is how many bytes of the old
content the new file starts with (`APPEND`), and `WRITE` goes on from there.

After a `LOAD`, `CLOSE` comes only with the Sharp's next command, because nothing on the port marks the end of a `LOAD`. The
program counts a `put` as done when the last byte is read and the device has been quiet for 1.5 s.

`CLOSE` also comes after a `COMMIT` and for a handle whose `OPEN` failed; it is never an error.

The program's side, in `sde`:

- **A disk is served byte for byte.** It is a host drive (a folder that holds files as the Sharp saves them), one side of a
  floppy image, or a temporary disk. A host drive looks to the Sharp exactly as it does in Calc-U-1600.
- **`put` and `get` use a temporary disk** in memory. For `put` it holds the one file, already converted, and `sde` shows
  the command, `LOAD "X:SUM"`. For `get` it is empty: the Sharp saves on it, and `sde` converts the finished file.
- **Conversion on the fly** of a served folder is possible later, as an option of `sde` that is off by default. The
  firmware and these messages don't change for it.
- `OPEN` takes the file as it is then. `COMMIT` puts the new file in place; until then the old one is unchanged.
- The firmware applies wildcards and shows no more than 255 names. The program lists only names that fit 8.3.
- The program checks what only it can know: protected files (12), existing names (11), a full disk (13).

### 6.5 From the device: events

No reply. Sent only if asked for with `LISTEN`.

| Type | Name | Body |
|---|---|---|
| 40 | `PRINT` | dropped:4 (bytes lost before these), then the codes as the Sharp sent them, with 0D, 0E, 0F; 0 and O of the older Sharps as F0 and 30 (§4.5) |
| 41 | `CASSETTE` | on:1 |

`CASSETTE` follows the remote relay of a real CE-126P: on with select 10 or SEL1 alone, off with select 00 or SEL1 low. It
comes at each change, and right after `LISTEN` if the cassette is on already.

### 6.6 Example

`LOAD "X:T1"` of a 231-byte file. The drive answers the first two disk frames from this:

```
device   21 OPEN   handle 1, X, "T1      BAS"
sde      A1        00, size 231, attr 0
device   22 READ   1, offset 0, 256
sde      A2        00, 231 bytes
         …         the Sharp loads
device   26 CLOSE  1
sde      A6        00
```

## 7. USB sound: the cassette

### 7.1 The sound card

| Item | Value |
|---|---|
| Class | USB Audio 2.0, in one device with the serial port. macOS, Linux and Windows (10 from version 1703) have the driver. Not 1.0: the TinyUSB 0.18 in the SDK doesn't have it |
| Format | 48 000 Hz, 16 bit, mono, one output and one input |
| Controls | none: no volume and no mute that could be set wrong |
| Clock | the computer's. The device follows its rate slowly (time constant about 0.25 s), so nothing runs dry or overflows, and packets handled up to some ms late don't move the edges. So it needs no feedback endpoint, which the systems treat differently |
| Terminals | line connectors, not a speaker and a microphone, so that the computer doesn't choose them for its own sounds (H6) |

Half a wave is 6 samples at 4 kHz and 12 at 2 kHz. `sde` already uses any sound card by its name and at its own rate.

### 7.2 CLOAD: computer to Sharp

- Samples become a level: high above +5 % of full scale, low below −5 %, unchanged between.
- The time of an edge is interpolated between the two samples around zero, and output with a fixed delay of about
  10 ms.
- **XIN moves only while the cassette is on** (after select 10, until 00). Otherwise sounds of the computer are
  discarded. XIN goes low after 0.8 ms without an edge. This is less than the 1 ms that starts a select (§4.2), because
  the Sharp repeats XIN on XOUT [ROM].
- The input to the computer isn't muted meanwhile. A recording made during `CLOAD` shows what the Sharp received.

### 7.3 CSAVE: Sharp to computer

- A sample is the share of its 20.8 µs during which XOUT was high, scaled to ±50 %. This keeps the edges' times, which
  `sde` interpolates.
- It is recorded only while the cassette is on and no select is under way. After 0.8 ms without an edge the samples are
  zero, so of a select there is only a short click. The samples come 5 ms after the edges.

### 7.4 What `sde` can add

The existing `put` and `get` should work as they are, with `audio.output` and `audio.input` set once. With `CASSETTE`
events `sde` can do more:

- choose this sound card by itself when the interface is connected
- start playing when the Sharp starts to listen, and stop recording when it is finished

The event doesn't say whether the Sharp reads or writes. Put or Get in the GUI decides that.

## 8. Software

### 8.1 Structure

The firmware is C++ on Raspberry Pi's Pico SDK, with the TinyUSB that comes with it. The SDK version is pinned; 2.3.1
is the current one.

| Part | Language | Content | From |
|---|---|---|---|
| Port: select and bytes | C++ | §4.2 to §4.4 | Calc-U-1600: `Port11Select`, `Ce140fWire`, the select and data part of `Ce126p` |
| Drive | C++ | §5: frames, open files, `INPUT#` items | Calc-U-1600: `Ce140fDrive` |
| File store | C++ | an interface with §6.4's operations; in v1 one implementation, over USB | new; takes the place of `Ce140fVolume` |
| Messages | C++ | §6: frames and messages | new |
| Tape | C++ | §7 | new |
| Messages, disks (folder, floppy image, temporary), conversion, printer text | Rust | the computer's side | new, in `sharpdx-io` |

- **Why C++ and not Rust:** Calc-U-1600's drive is C++, uses the standard library only, and is tested against the real
  ROM. `sde` needs no drive logic, so a Rust firmware would share only the messages with it.
- **The messages exist twice,** in C++ and in Rust. One file of test frames, with their bytes, is checked by both.
- The drive and the messages build and run their tests on the computer, without a Pico.
- The port runs on one core, USB on the other. The port's core also times the edges of XOUT
  and XIN. It comes round every few µs and USB can't disturb it, so no PIO is needed: half a wave has at least 125 µs.

### 8.2 What changes in Calc-U's code

| Point | In Calc-U-1600 | Here |
|---|---|---|
| Time | the emulated board's cycles, 256 000 a second | the Pico's microsecond timer |
| Lines | a call for each change of a line | the same calls, made from the GPIOs after the 2 µs filter |
| Files | read and written whole, at once | requests to `sde`, which take time. A select (BRK) must still be seen while one runs, and ends the wait |
| Memory | each open file whole in memory | in pieces through `READ` and `WRITE`: 264 KB don't hold six large files |
| `SAVE` after a BRK | – | `CLOSE` discards the new file (§5) |
| Printer | 1.25 s a line | no wait (§4.4) |
| Y: | X:'s disk when it has none | depends on the number of drives (§5), which the program sets. Calc-U sets one while its Y: has no disk, so nothing changes there |
| Text files at `LOAD` | passed on byte for byte, nothing is converted | the same. `sde` converts only for `put` and `get` (§6.4) |
| Log | names through Calc-U's `files/HostFolder.hpp` | a small function of its own; the header isn't needed |

Every rule of the Sharp's protocol stays as it is there. A fault found in one is fixed in both.

### 8.3 Rules from the RP2040's errata

From the data sheet's appendix B. The prototype has stepping B2, so E5 and E2 don't concern it.
Their rules stay, so that an older Pico works too.

| Erratum | Stepping | Rule |
|---|---|---|
| E5, USB doesn't connect beside a busy device on the same hub | B0, B1 | build with `PICO_RP2040_USB_DEVICE_ENUMERATION_FIX=1`. The fix takes over GP15 for a moment, so GP15 stays free |
| E2, aborting a USB endpoint blocks all of them | B0, B1 | don't use the abort bits |
| E16, USB events get lost | all | the system clock stays at 125 MHz while USB is in use, never below 53 MHz |
| E15, USB hangs on a Raspberry Pi 4 or 400 as the computer | all | a current Pi 4 firmware (data sheet, B.5.5) |
| E13, an aborted DMA channel reports that it is finished | all | turn its interrupt off first, wait for BUSY, then clear the interrupt |

### 8.4 The board: Pico H

[Choice] The prototype uses an original Pico, because its inputs need no buffer chips, as a Pico H for its headers and debug socket.

| Point | Rule |
|---|---|
| Build | `PICO_BOARD=pico` |
| Arithmetic | the RP2040 has no floating-point unit: sound is calculated with integers |
| GP23 | stays low, its default: the voltage regulator's normal setting |
| GP25 | the LED: the busy lamp of the CE-140F while a disk is served, until 3 s after the last access. While the cassette is on it shows the tape's tone instead, either way: lit at 4 kHz (lead-in, 1 bits), dark at 2 kHz (0 bits) and in silence. Once changed it stays dark for 50 ms or lit for 25 ms at least, for a bit of 2 ms can't be seen |
| GP26 to GP29 | unlike the others they have a diode to 3.3 V [DS], so none of them may be an input from the Sharp |
| A Pico 2 or Pico 2 W with stepping A2 | **doesn't work in this circuit**: erratum E9 needs 8.2 kΩ or less to ground at each input |

**Debugging.** A debug probe in the DEBUG socket (SWD) loads the firmware and sets breakpoints, without BOOTSEL. Text
output goes to the UART on GP0 and GP1, not to USB: the USB serial port carries only the frames of §6.

- The debug build writes its log to the UART. Nothing of it goes to USB.
- The log must never block the port's core: its text goes through a buffer, and what doesn't fit is dropped and counted.
- A breakpoint stops the handshake. The Sharp then runs into its time-out, and USB may disconnect. For timing, use the
  log, not breakpoints.

## 9. Building it, in this order

Each step ends with a test that must pass before the next.

| Step | Build | Passes when |
|---|---|---|
| 0 | measure the Sharp, with fresh and with used batteries | pin 2 to pin 3, and BUSY and XOUT high, are between 4.0 V and 6.0 V. Their high is within 0.5 V of pin 2, also with 100 kΩ from the line to pin 3. Pin 2 to pin 3 is done: 5.5 to 5.72 V on three models |
| 1 | a bare Pico H with one wire from GP13 to GP18: serial port and sound card | The probe loads the firmware and shows its log. macOS, Windows and Linux show both. Sound played comes back through the wire, or inside the firmware with `SOUND_LOOP`, and `sde` decodes it. Ten minutes of sound play without a gap on each system. Done on macOS with `SOUND_LOOP`, 2026-12-21: a 22 KB program came back unchanged, with serial traffic at the same time |
| 2 | the circuit without the Sharp | with a meter at J1, every data line shows a little under 5 V and 0 V as driven, and 0 V when released. Released, and with 10 kΩ from 5 V to the line, it reads high. ACK wired to BUSY and XIN wired to XOUT read back what is driven |
| 3 | select and cassette | `CLOAD` and `CSAVE` of a 1 KB and a 16 KB program, ten times each, on a PC-1403 and a PC-1401, with today's `sde`. Done once each, 2026-12-21: `CLOAD` of 16 KB on a PC-1403 and of 8 KB on a PC-1402, checked by the programs' own sums; `CSAVE` of the same 8 KB on the PC-1402, compared; both ways with 539 bytes on a PC-1403. Open: `CSAVE` of 16 KB on a PC-1403, the repeats |
| 4 | printer | `LPRINT` and `LLIST` on both, and on a PC-1261 (§4.5; works, 2026-12-21). All 256 codes arrive with the raw print program of `CE-126P.md`. Printing without a listener, then listening |
| 5 | drive | the transcripts of the CE-140F spec (§4.5, §5.2, §7.2) as tests on the Mac, then its §8 on a PC-1403 |
| 6 | disturbances | BRK in the middle of every command. USB unplugged during `LOAD` and `SAVE`. `sde` ended, the Mac asleep. Then a correct command works at once, and no file is damaged |

## 10. Open

| # | Question | Until then |
|---|---|---|
| H1 | What level does the Sharp need on ACK, XIN and the data lines? No source gives it; the buffer gives 5.17 V [HW] | a PC-1403 with 5.1 V and a PC-1402 with 5.7 V accept it on ACK, both also on XIN (`CLOAD`), the PC-1403 also on the four data lines [HW]. If it isn't enough on another model, transistors that switch pin 2 to the line, as in the real CE-140F |
| H2 | How strong are the Sharp's outputs? On a PC-1403 with 5.1 V at rest DOUT falls to 3.8 V during a select and XOUT to about 4.25 V, whatever the load; this is enough. A PC-1402 with 5.7 V has ample margin | measure DOUT at the Pico on a PC-1360 too, during a select: at least 2.0 V |
| H3 | Names. The sound card's is what the sound settings and `sde config` show | the device "Sharp Pocket Interface", its sound card "Calc-U Audio" |
| H4 | A USB vendor and product ID | pid.codes' test ID 1209:0001; before others build it, one from [pid.codes](https://pid.codes) |
| H5 | The connector: 2.5 mm pitch, 11 pins | 2.54 mm pins are off by 0.2 mm at each end if centred. Try |
| H6 | Does macOS ever choose a newly connected sound card as its default output? | it didn't on 2026-12-21 (one Mac). §7.2 also keeps its sounds from the Sharp except while the cassette is on |
| H7 | The licence | decided: GPL 3 or later, as Sharp-Data-Exchange ([LICENSE](LICENSE)) |
| H8 | How does the firmware get Calc-U's drive code? | decided: it stays in Calc-U as a library of its own, and this repository takes a pinned copy ([Code-Sharing](Code-Sharing.md)) |

## 11. v2

The SD card is there (§5.1). Kept possible, not specified: printing to files on the card. Audio jacks for a real recorder, with its remote relay. A power supply and a
clock chip. The Pico's pins for these are listed in [Wiring.md](hardware/Wiring.md).
