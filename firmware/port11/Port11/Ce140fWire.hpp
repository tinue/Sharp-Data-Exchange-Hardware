#pragma once
#include <cstdint>
#include <deque>
#include <vector>

#include "Port11/Port11.hpp"
#include "Port11/Port11Select.hpp"

// The CE-140F's side of the 11-pin port: the device select and the nibble
// transfer (PC-1403-Ref Shared/11-Pin-Port.md, protocols 2 and 3). It turns
// line changes into select codes and bytes for its link (the frames) and
// sends the bytes the link queues. It knows no command.
//
// Select: the port's (Port11Select). After XOUT drops, a select code the
// drive answers (41, 45) gets ACK high
// at once and low 8 ms later: the ROM looks for it 2 ms after XOUT
// drops, within about 5 ms, and for its fall within about 20 ms.
// Computer to drive: a nibble taken at each BUSY rise (ACK high), ACK low at
// each BUSY fall; the byte goes to the link once its handshake is done.
// Drive to computer: the nibble on the data lines and ACK high, ACK low at
// BUSY high, the next nibble at BUSY low; the lines released after a byte.
// The first byte after the computer's own waits 1 ms, so the
// computer sees ACK low before it rises again.
// A computer that stops in the middle of a byte (3 s), or takes none that is
// on the lines (12 s), is gone: ACK low, the lines released.
// A rise of XOUT always starts a new select: a frame the computer left (BRK,
// a time-out, a bad sum) ends there. Everything runs on the board's clock.

namespace c1403 {

class Ce140fWire final : public Port11Device {
public:
    static constexpr std::uint8_t kSelectDisk = 0x41;   // a frame follows
    static constexpr std::uint8_t kSelectAlone = 0x45;  // cold start, power-off: nothing follows
    static constexpr std::uint32_t kBoardClock = 256'000;   // the emulated board's cycles per second

    class Link {
    public:
        // The computer selected the drive (kSelectDisk or kSelectAlone).
        virtual void selected(std::uint8_t code) = 0;
        // A byte from the computer.
        virtual void received(std::uint8_t byte) = 0;
        // The computer has taken all that was queued: the place to send() the
        // next part of a long answer. It may also come later; the computer
        // waits about 10 s.
        virtual void drained() {}

    protected:
        ~Link() = default;
    };

    // `startTicks`: see Port11Select.
    explicit Ce140fWire(Link& link, std::uint32_t ticksPerSecond = kBoardClock, std::uint64_t startTicks = 0)
        : link_(link), answerTicks_(ticksPerSecond / 125), leadInTicks_(ticksPerSecond / 1000),
          second_(ticksPerSecond), select_(true, startTicks) {}

    // Queues bytes for the computer; sent when it reads.
    void send(const std::vector<std::uint8_t>& bytes);

    void update(const Port11Lines& lines, std::uint64_t cycle) override;
    bool ack() const override { return ack_ || select_.ack(); }
    std::uint64_t now() const { return now_; }   // the board's clock at the last line change
    std::uint8_t data() const override { return data_; }
    // data() is on the lines (a nibble 0 too). Else a device whose outputs are
    // real ones must release them: the computer drives the same lines.
    bool sending() const { return presented_; }

private:
    // Back to waiting for a select, nothing queued.
    void idle();

    enum class State {
        Idle,            // the select (select_)
        SelectAnswer,    // ACK high until answerEnd_
        Receive,         // a nibble at each BUSY rise
        Send,            // the queue's bytes
    };

    void edges(const Port11Lines& was, const Port11Lines& now, std::uint64_t cycle);
    void timed(std::uint64_t cycle);
    void startSend(std::uint64_t at);

    Link& link_;
    std::uint64_t answerTicks_;   // 8 ms
    std::uint64_t leadInTicks_;   // 1 ms
    std::uint64_t second_;
    State state_ = State::Idle;
    Port11Lines lines_;
    bool ack_ = false;
    std::uint8_t data_ = 0;
    std::uint64_t now_ = 0;
    std::uint64_t moved_ = 0;     // the last change by either side
    // Select.
    Port11Select select_;
    std::uint8_t code_ = 0;
    std::uint64_t answerEnd_ = 0;
    // A byte: its nibble (0, 1) and, while receiving, the low one taken.
    int nibble_ = 0;
    bool held_ = false;   // BUSY high seen for the nibble now
    std::uint8_t low_ = 0;
    // Sending.
    std::deque<std::uint8_t> queue_;
    std::uint64_t sendAt_ = 0;   // the first nibble's ACK rise
    bool presented_ = false;
};

} // namespace c1403
