# Sharing code with Calc-U-1403 (H8)

2026-12-20, decided. Written against Calc-U `fbd5bec6`. Nothing in Calc-U has been changed.

## Decision

1. **The shared code stays in Calc-U.** There it is tested against the Sharps' real ROMs, and no other place has that test.
2. **It becomes a library of its own there,** `calcu1403_port11`, which links nothing else of Calc-U. The build then
   fails if someone adds a dependency the Pico can't have.
3. **This repository keeps a copy of one exact commit,** fetched by a script and never edited here. It is the way
   Calc-U already takes `libsharpdx`. For work on both sides, the script can take the local checkout instead.

A fault found on the hardware is then fixed in Calc-U, tested there with the ROMs, and fetched again.

## What is there

| Code in `core/` | Lines | Tied to the emulator by | Share |
|---|---|---|---|
| `Board/Port11.hpp`, `Port11Select.hpp` | 142 | nothing | yes |
| `Ce140f/Ce140fWire` (nibbles, ACK) | 208 | two times given in cycles of 256 000 a second | yes |
| `Ce140f/Ce140fDrive` (commands, open files, `INPUT#`) | 908 | one function, `hostNameOf`, for log texts | yes |
| `Ce140f/Ce140fVolume.hpp` (what it asks of a disk) | 62 | nothing, but files go through it whole | yes, changed (step 4) |
| `Ce126p/Ce126p` (printer) | 223 | paper, font, keys and tape deck, mixed with the port's part | only the port's part, about 60 lines |
| `HostFolderVolume`, `FloppySideVolume`, `Ce126pPaper` | – | files, floppy images, paper | no |

**Tried:** `Ce140fWire.cpp` and `Ce140fDrive.cpp` compile unchanged for the RP2040 (C++20, no exceptions, no RTTI), with a
stand-in for `hostNameOf`. They take 16 KB of flash. They have not run on a Pico.

## How it fits the Pico

The emulator's drive asks its disk and gets the answer at once. Here the answer comes over USB and takes time. The
drive doesn't have to be rewritten for that:

| Core | Runs | When a file request is under way |
|---|---|---|
| port | select, nibbles, printer bits | goes on as always, and sees a BRK |
| USB | USB, the drive's commands | the drive waits inside its call, while USB is served |

Between the two cores there are only bytes and select codes, which is the seam `Ce140fWire::Link` already is. If a new
select comes while the drive waits, the request ends with an error, and the answer to the old frame is thrown away.
The Sharp doesn't notice the wait: it waits up to about 10 s for an answer.

## What changes in Calc-U

| Step | Change | Effect on the emulator |
|---|---|---|
| 1 | The shared files move into the library. `hostNameOf` is replaced by a few lines of its own | none |
| 2 | The clock rate becomes a parameter. The select gets a minimum time for XOUT, 0 in the emulator and 1 ms here, so that tape tones don't start one | none |
| 3 | The printer's port part is taken out of `Ce126p` into a `Ce126pWire`, as the drive has one. It reports bytes and the cassette's on and off | none |
| 4 | Files are read and written in pieces. The two existing disks keep their whole-file functions behind a small adapter | none intended. The largest change |
| 5 | Text conversion moves to `libsharpdx`; the number of drives is set from outside, see below | none intended |

Steps 1 to 3 are enough for the printer and the cassette's select. Step 4 is needed only before the drive. Whole files
would work for small programs, but a `LOAD` holds the file about three times (file, answer, queue), so 32 KB would take
about 100 of the Pico's 264 KB, and a long data file wouldn't fit at all.

**Step 5, where the drive itself changes** (both decided):

| Point | Calc-U today | Then |
|---|---|---|
| Text files at `LOAD` | the drive turns a bare LF into CR and adds 1A | `libsharpdx` does it, on the computer, as all conversions. Calc-U's disks call it, and so does `sde`. The drive passes the bytes on |
| Y: | X:'s disk when Y: has none | the program says how many drives there are. **One:** there is no Y:, so a `COPY` between the letters asks for the other disk. **Two:** each has its own disk, and an empty one gives 15 |

- **`libsharpdx` needs a new function for this.** Its text conversion today is for the PC-1600: it also changes the
  characters from UTF-8, and it refuses what the Sharp doesn't have. The drive's present conversion changes only line
  ends and the 1A. What the new one does with characters is to be settled with it.
- `sde` sets the number of drives with a new message, `DRIVES` (specification, §6.3). One folder is one drive; a
  folder and a floppy image are two. Calc-U sets one while its Y: has no disk, so it behaves as today.

**To add with step 4:** `Ce140fWire` should say when a nibble is to be on the data lines. Real outputs must be switched
on and off, and a nibble 0 looks like none. Until then `firmware/bringup/port.hpp` works it out from ACK and BUSY.

## The alternatives

| Way | Why not |
|---|---|
| Copy the code once and go on separately | every fault is fixed twice, and only one copy is tested with the ROMs |
| A third repository for the shared code | one more release to pin and keep in step, for about 1400 lines |
| The shared code lives here, and Calc-U fetches it | the ROM tests would be in the other repository, and an emulator release would depend on the hardware project |

## Order of work

| # | Where | Work | Done when |
|---|---|---|---|
| 1, done | Calc-U | steps 1 to 3 | all its tests pass unchanged |
| 2, done | here | the script and the pinned copy; the test firmware uses it instead of its own `select.hpp` and `printer.hpp` | `LPRINT` and `LLIST` work as today, on the PC-1402 and the PC-1403 |
| 3, printer done | here | the real firmware: USB serial with the frames of §6, the printer first | the printed text arrives in `sde` |
| 4 | Sharp-Data-Exchange | the text conversion for the PC-1403's `LOAD` in `libsharpdx` | its tests: LF, CR LF, CR, with and without 1A |
| 5 | Calc-U | steps 4 and 5 | its tests pass; new ones for the pieces and for one and two drives |
| 6 | here | the drive over USB | step 5 of the specification's §9 |

USB sound (§7) is independent of all this and can be tried at any time.
