#pragma once
#include <cstdint>

// The device select of the 11-pin port (Specification §4.2), without any
// hardware: give it the time and the lines, it says what ACK should be.
// select_test.cpp runs it on the computer.

struct SelectResult {
    enum class Kind : std::uint8_t { None, Code, Aborted } kind = Kind::None;
    std::uint8_t code = 0;      // complete only for Kind::Code
    std::uint8_t bits = 0;      // how many were taken
    bool busyStuck = false;     // aborted while BUSY was still high
    bool doutAtStart = false;   // PC-1403: high with XOUT; PC-1401: low
    std::uint32_t micros = 0;   // from XOUT's rise to its fall
};

class Select {
public:
    static constexpr std::uint32_t kStartUs = 1000;  // XOUT high this long: a select, not a tone
    static constexpr std::uint32_t kAnswerUs = 8000; // ACK after codes 41, 45 and 0F

    SelectResult step(std::uint32_t now, bool xout, bool busy, bool dout) {
        SelectResult result;
        if (xout && !xoutWas_) {
            // A rise always starts afresh, also during an answer.
            state_ = State::Rising;
            since_ = now;
            ack_ = false;
            dout_ = dout;
            bits_ = code_ = 0;
        } else if (!xout && xoutWas_) {
            if (state_ != State::Rising) {
                result.kind = state_ == State::End ? SelectResult::Kind::Code : SelectResult::Kind::Aborted;
                result.code = code_;
                result.bits = bits_;
                result.busyStuck = state_ == State::Taken && busy;
                result.doutAtStart = dout_;
                result.micros = now - since_;
            }
            const bool answer = state_ == State::End && (code_ == 0x41 || code_ == 0x45 || code_ == 0x0F);
            state_ = answer ? State::Answer : State::Idle;
            ack_ = answer;
            since_ = now;
        }
        xoutWas_ = xout;

        switch (state_) {
        case State::Idle:
        case State::End:
            break;
        case State::Rising:
            if (now - since_ >= kStartUs) {
                ack_ = true;
                state_ = State::Bit;
            }
            break;
        case State::Bit:
            if (busy) {
                if (dout) code_ = static_cast<std::uint8_t>(code_ | (1u << bits_));
                ++bits_;
                ack_ = false;
                state_ = State::Taken;
            }
            break;
        case State::Taken:
            if (!busy) {
                state_ = bits_ < 8 ? State::Bit : State::End;
                ack_ = bits_ < 8;
            }
            break;
        case State::Answer:
            if (now - since_ >= kAnswerUs) {
                ack_ = false;
                state_ = State::Idle;
            }
            break;
        }
        return result;
    }

    bool ack() const { return ack_; }

private:
    enum class State : std::uint8_t { Idle, Rising, Bit, Taken, End, Answer };
    State state_ = State::Idle;
    bool ack_ = false;
    bool xoutWas_ = false;
    bool dout_ = false;
    std::uint8_t bits_ = 0;
    std::uint8_t code_ = 0;
    std::uint32_t since_ = 0;
};
