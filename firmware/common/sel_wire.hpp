#pragma once
#include <cstdint>

#include "Port11/Port11.hpp"

// The CE-126P's side of the port as the PC-1245 to PC-1262 use it (PC-1403-Ref
// Shared/11-Pin-Port.md, protocol 1): two lines of their own select, not a code on XOUT.
//   SEL1  pin 11, IO1 of the later Sharps      SEL2  pin 10, IO2 of the later ones
//   SEL2 alone: the printer. SEL1 alone: the cassette, for as long as it is high.
//   Both: ACL, which drops a byte begun. The ROM looks for the printer with a single BUSY
//   pulse between two ACL.
// A byte is the later Sharps': LSB first, DOUT taken at BUSY's rise, ACK follows BUSY,
// and ACK that stays high lets the Sharp wait.
//
// A PC-1403 puts nibbles for the drive on the same two lines. What tells them apart is time:
// it raises BUSY less than 0.5 ms after a nibble, the older Sharps 0.9 ms or more after a
// SEL (WAIT DC in the PC-1261's ROM at 097C). So a SEL counts once it stood for kStandsUs
// with BUSY low, and from then on until both lines are low.

class SelWire {
public:
    static constexpr std::uint32_t kStandsUs = 650;
    static constexpr std::uint8_t kSel1 = c1403::kIo1, kSel2 = c1403::kIo2;
    enum class Mode : std::uint8_t { Off = 0, Cassette = kSel1, Printer = kSel2, Clear = kSel1 | kSel2 };

    class Link {
    public:
        virtual void selected(Mode mode) = 0;
        virtual void selPrinted(std::uint8_t byte) = 0;
        // The Sharp left in the middle of a byte.
        virtual void selLost(std::uint8_t bits) = 0;

    protected:
        ~Link() = default;
    };

    explicit SelWire(Link& link) : link_(link) {}

    // `foreign`: the data lines carry something else, the drive's nibble.
    void update(const c1403::Port11Lines& lines, std::uint64_t now, bool foreign) {
        const auto sel = static_cast<Mode>(lines.data & (kSel1 | kSel2));
        if (mode_ == Mode::Off) {
            if (sel == Mode::Off || lines.busy || foreign) {
                stands_ = false;
                return;
            }
            if (!stands_) {
                stands_ = true;
                since_ = now;
            }
            if (now - since_ < kStandsUs) return;
        }
        if (sel != mode_) {
            if (bits_ && sel != Mode::Clear) link_.selLost(bits_);
            mode_ = sel;
            stands_ = held_ = printed_ = false;
            bits_ = byte_ = 0;
            link_.selected(sel);
        }
        if (mode_ == Mode::Printer) bit(lines);
        ack_ = mode_ == Mode::Printer && (held_ || (printed_ && now < busyUntil_));
    }

    // The port is an older Sharp's: nothing on it is for the other devices.
    bool active() const { return mode_ != Mode::Off; }
    bool cassetteOn() const { return mode_ == Mode::Cassette; }
    bool ack() const { return ack_; }
    // Not ready for a byte until then. It never holds the first one after a select: ACK high
    // there means to the ROM that there is no printer.
    void busyUntil(std::uint64_t until) { busyUntil_ = until; }

private:
    void bit(const c1403::Port11Lines& lines) {
        if (lines.busy && !held_) {
            if (lines.data & c1403::kDout) byte_ = static_cast<std::uint8_t>(byte_ | 1u << bits_);
            ++bits_;
            held_ = true;
        } else if (!lines.busy && held_) {
            held_ = false;
            if (bits_ < 8) return;
            const std::uint8_t byte = byte_;
            bits_ = byte_ = 0;
            printed_ = true;
            link_.selPrinted(byte);
        }
    }

    Link& link_;
    Mode mode_ = Mode::Off;
    bool stands_ = false;       // a SEL is high and doesn't count yet
    std::uint64_t since_ = 0;   // since then
    bool held_ = false;         // BUSY is high for the bit now
    bool printed_ = false;      // a byte since the select
    std::uint8_t bits_ = 0, byte_ = 0;
    bool ack_ = false;
    std::uint64_t busyUntil_ = 0;
};
