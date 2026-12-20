#pragma once
#include <cstdint>
#include <optional>

#include "Port11/Port11.hpp"

// The device select of the 11-pin port as every device sees it
// (PC-1403-Ref Shared/11-Pin-Port.md, protocol 2): XOUT high raises ACK, and
// for a device that tells a select from a tone by DOUT (the CE-140F) XOUT
// and DOUT high; the PC-1401's ROM raises XOUT alone, the PC-1403's both.
// Per bit ACK high, DOUT taken at BUSY high, ACK low, ACK high again at
// BUSY low (not after the eighth bit). When XOUT drops after the eighth bit
// the code is complete; what a device answers then is its own. A rise of
// XOUT always starts a new select. Every device on the port runs one: they
// raise and drop ACK together, the port's ACK is the wired-OR.
// On a real port the tape's tones are on XOUT too: with `startTicks` a
// select starts only once XOUT has been high that long (timed()). The
// emulated port needs none: 0, at once.

namespace c1403 {

class Port11Select {
public:
    explicit Port11Select(bool needsDout = true, std::uint64_t startTicks = 0)
        : needsDout_(needsDout), startTicks_(startTicks) {}

    // A change of the computer's lines, `was` to `now`: the code, once XOUT
    // drops after its eight bits. `cycle`: now, needed only with startTicks.
    std::optional<std::uint8_t> step(const Port11Lines& was, const Port11Lines& now, std::uint64_t cycle = 0) {
        if (!was.xout && now.xout) {
            reset();
            rose_ = cycle;
        }
        lines_ = now;
        const bool busyRise = !was.busy && now.busy;
        const bool busyFall = was.busy && !now.busy;
        const bool xoutFall = was.xout && !now.xout;
        std::optional<std::uint8_t> code;
        switch (state_) {
        case State::Idle:
            break;
        case State::Bit:
            if (xoutFall) {
                reset();
            } else if (busyRise) {
                if (now.data & kDout) code_ = static_cast<std::uint8_t>(code_ | (1u << bits_));
                ++bits_;
                ack_ = false;
                state_ = State::BitTaken;
            }
            break;
        case State::BitTaken:
            if (xoutFall) {
                reset();
            } else if (busyFall) {
                if (bits_ < 8) {
                    ack_ = true;
                    state_ = State::Bit;
                } else {
                    state_ = State::End;
                }
            }
            break;
        case State::End:
            if (xoutFall) {
                code = code_;
                reset();
            }
            break;
        }
        if (!code) timed(cycle);
        return code;
    }

    // Time has come to `cycle`, the lines unchanged: a select that waited
    // for startTicks starts.
    void timed(std::uint64_t cycle) {
        if (state_ != State::Idle || !lines_.xout || cycle - rose_ < startTicks_) return;
        if (needsDout_ && !(lines_.data & kDout)) return;
        state_ = State::Bit;
        ack_ = true;
        bits_ = 0;
        code_ = 0;
    }

    void reset() {
        state_ = State::Idle;
        ack_ = false;
    }
    // In a select (from its start to XOUT's fall).
    bool active() const { return state_ != State::Idle; }
    bool ack() const { return ack_; }

private:
    enum class State {
        Idle,      // waiting for XOUT (and DOUT)
        Bit,       // ACK high: waiting for BUSY high with the bit on DOUT
        BitTaken,  // ACK low: waiting for BUSY low
        End,       // eight bits: waiting for XOUT low
    };
    bool needsDout_;
    std::uint64_t startTicks_;
    std::uint64_t rose_ = 0;   // XOUT's last rise
    Port11Lines lines_;
    State state_ = State::Idle;
    bool ack_ = false;
    int bits_ = 0;
    std::uint8_t code_ = 0;
};

} // namespace c1403
