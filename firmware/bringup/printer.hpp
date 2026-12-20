#pragma once
#include <cstdint>
#include <optional>

// The bytes after select 20 (Specification §4.4), without any hardware:
// 8 bits, LSB first. ACK is low at rest, unlike in the select. DOUT counts when
// BUSY rises, ACK goes high, and low again once BUSY has fallen.

class PrinterBytes {
public:
    void start() { on_ = true, held_ = false, bits_ = byte_ = 0; }
    // XOUT rose. Returns how many bits of an unfinished byte are lost.
    int stop() {
        const int lost = on_ ? bits_ : 0;
        on_ = held_ = false;
        bits_ = byte_ = 0;
        return lost;
    }

    std::optional<std::uint8_t> step(bool busy, bool dout) {
        if (!on_ || busy == held_) return {};
        held_ = busy;
        if (busy) {
            if (dout) byte_ = static_cast<std::uint8_t>(byte_ | (1u << bits_));
            ++bits_;
            return {};
        }
        if (bits_ < 8) return {};
        const std::uint8_t done = byte_;
        bits_ = byte_ = 0;
        return done;
    }

    bool on() const { return on_; }
    bool ack() const { return on_ && held_; }

private:
    bool on_ = false;
    bool held_ = false; // BUSY is high, the bit is taken
    std::uint8_t bits_ = 0;
    std::uint8_t byte_ = 0;
};
