#include "Port11/Ce126pWire.hpp"

namespace c1403 {

void Ce126pWire::update(const Port11Lines& lines, std::uint64_t cycle) {
    timed(cycle);   // what was due, with the lines as they were
    now_ = cycle;
    const Port11Lines was = lines_;
    lines_ = lines;
    if (!was.xout && lines.xout) {   // a new select, whatever was under way
        state_ = State::Idle;
        held_ = false;
        ack_ = false;
    }
    if (state_ == State::Idle) {
        if (const auto code = select_.step(was, lines, cycle)) {
            if (*code == kSelectTest) {
                ack_ = true;
                answerEnd_ = cycle + answerTicks_;
                state_ = State::Answer;
            } else if (*code == kSelectPrinter) {
                state_ = State::Data;
                bits_ = 0;
                byte_ = 0;
                held_ = false;
            } else if (*code == kSelectRemoteOn) {
                link_.remote(true);
            } else if (*code == kSelectRemoteOff) {
                link_.remote(false);
            }   // else another device's code
        }
    } else if (state_ == State::Data) {
        if (!was.busy && lines.busy && !held_) {
            if (lines.data & kDout) byte_ = static_cast<std::uint8_t>(byte_ | (1u << bits_));
            held_ = true;
        } else if (was.busy && !lines.busy && held_) {
            held_ = false;
            if (++bits_ == 8) {
                const std::uint8_t byte = byte_;
                bits_ = 0;
                byte_ = 0;
                link_.printed(byte);
            }
        }
    }
    timed(cycle);
}

void Ce126pWire::timed(std::uint64_t cycle) {
    if (state_ == State::Idle) select_.timed(cycle);
    if (state_ == State::Answer && cycle >= answerEnd_) {
        ack_ = false;
        state_ = State::Idle;
    }
    if (state_ == State::Data) ack_ = held_ || cycle < busyUntil_;
}

} // namespace c1403
