#pragma once
#include <cstdint>

// The 11-pin port of the PC-1403/1403H as its devices see it (PC-1403-Ref
// Shared/11-Pin-Port.md, the pin table):
//   BUSY  pin 4   the computer's: FO b2 (OUTF)
//   XOUT  pin 7   the computer's: control port b4-b6 = 001 (OUTC)
//   IO1   pin 11, IO2 pin 10, DOUT pin 5, DIN pin 8: the data lines, driven
//         by the computer through the EXT latch 3A00 b0-b3 and by a device;
//         the computer reads the pins at IB b4-b7
//   ACK   pin 9   the devices' (wired-OR): 3C00 b7
//   XIN   pin 6   the devices' (wired-OR): TEST 80, the tape in
// XOUT is also the tape out: whatever 5F makes of it (a tone, Xin passed
// through) reaches a device's cassette jack (tapeOut).
// A device runs on the board's clock (CPU cycles), never on host time, so a
// run replays exactly.

namespace c1403 {

// The data lines in the order of 3A00 b0-b3 and IB b4-b7.
inline constexpr std::uint8_t kIo1 = 0x01, kIo2 = 0x02, kDout = 0x04, kDin = 0x08;

// What the computer drives.
struct Port11Lines {
    bool busy = false;
    bool xout = false;
    std::uint8_t data = 0;   // kIo1 … kDin
    bool operator==(const Port11Lines&) const = default;
};

class Port11Device {
public:
    virtual ~Port11Device() = default;
    // Time has come to `cycle` (the board's clock), and the computer's lines
    // are `lines` from then on: the device runs what was due up to `cycle`
    // with the lines it saw before, then sees these. Called at every change
    // of the computer's lines and before the computer reads ACK or the pins.
    virtual void update(const Port11Lines& lines, std::uint64_t cycle) = 0;
    virtual bool ack() const = 0;
    virtual std::uint8_t data() const = 0;   // the data lines it pulls high
    // The cassette jacks: XOUT held at `level` for `cycles` more, in the
    // order the board's clock runs; XIN as the device drives it `after`
    // cycles on from the last tapeOut.
    virtual void tapeOut(bool /*level*/, std::uint64_t /*cycles*/) {}
    virtual bool xin(std::uint64_t /*after*/) const { return false; }
};

} // namespace c1403
