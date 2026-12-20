#pragma once
#include <cstdint>

#include "Port11/Port11.hpp"
#include "Port11/Port11Select.hpp"

// The CE-126P's side of the 11-pin port (PC-1403-Ref Shared/11-Pin-Port.md,
// protocol 2 and "CE-126P print data"): the select, started by XOUT alone
// (the PC-1401's ROM holds DOUT low, bas-1401.rom@A875), and the data bytes.
// It knows nothing of paper or tape: that is its link's.
//
// 0F gets the answer the ROM's printer test waits for on the PC-1403 (ACK
// high from XOUT's fall for 8 ms; the PC-1401 awaits none); after 20 the
// data bytes follow, with no answer; 10 and 00 switch the cassette remote;
// other codes are other devices'.
// A data byte: 8 bits LSB first; per bit DOUT taken at BUSY high, ACK high,
// ACK low at BUSY low. ACK low is "ready": while the link is busy
// (busyUntil) ACK stays high, and the ROM waits.

namespace c1403 {

class Ce126pWire final : public Port11Device {
public:
    static constexpr std::uint8_t kSelectTest = 0x0F;      // answer required
    static constexpr std::uint8_t kSelectPrinter = 0x20;   // data bytes follow
    static constexpr std::uint8_t kSelectRemoteOn = 0x10;  // the cassette's motor runs
    static constexpr std::uint8_t kSelectRemoteOff = 0x00;

    class Link {
    public:
        // A data byte; now() is its time.
        virtual void printed(std::uint8_t byte) = 0;
        // The cassette remote.
        virtual void remote(bool on) = 0;

    protected:
        ~Link() = default;
    };

    // `startTicks`: see Port11Select.
    Ce126pWire(Link& link, std::uint32_t ticksPerSecond, std::uint64_t startTicks = 0)
        : link_(link), answerTicks_(ticksPerSecond / 125), select_(false, startTicks) {}

    void update(const Port11Lines& lines, std::uint64_t cycle) override;
    bool ack() const override { return ack_ || select_.ack(); }
    std::uint8_t data() const override { return 0; }

    std::uint64_t now() const { return now_; }   // the clock at the last update
    // Not ready for a byte before `cycle`.
    void busyUntil(std::uint64_t cycle) { busyUntil_ = cycle; }

private:
    enum class State {
        Idle,     // the select (select_)
        Answer,   // ACK high until answerEnd_
        Data,     // bytes, a bit at each BUSY rise
    };

    void timed(std::uint64_t cycle);

    Link& link_;
    std::uint64_t answerTicks_;   // 8 ms
    Port11Select select_;
    State state_ = State::Idle;
    Port11Lines lines_;
    bool ack_ = false;
    std::uint64_t now_ = 0;
    std::uint64_t answerEnd_ = 0;
    std::uint64_t busyUntil_ = 0;
    bool held_ = false;   // BUSY high seen for the bit now
    int bits_ = 0;
    std::uint8_t byte_ = 0;
};

} // namespace c1403
