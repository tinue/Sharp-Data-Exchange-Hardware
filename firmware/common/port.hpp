#pragma once
#include <cstdint>
#include <vector>

#include "Port11/Ce126pWire.hpp"
#include "Port11/Ce140fWire.hpp"
#include "sel_wire.hpp"

// The shared port code (../port11) as the firmwares run it: the printer's and
// the disk drive's bytes on one port, on a microsecond clock. The drive's
// commands are the link's, which may be on the other core. The PC-1245 to PC-1262 select in
// their own way (sel_wire.hpp); while they do, the others see a port at rest. It also watches each
// select, to say what went wrong: the devices only see that none was completed.
// bringup/port_test.cpp runs it on the computer.

struct SelectResult {
    bool complete = false;      // eight bits, then XOUT low
    std::uint8_t code = 0;
    std::uint8_t bits = 0;      // how many were taken
    bool busyStuck = false;     // ended while BUSY was still high
    bool doutAtStart = false;   // PC-1403: high with XOUT; PC-1401: low
    std::uint32_t micros = 0;   // from XOUT's rise to its fall
};

struct Event {
    enum class Kind : std::uint8_t { Select, PrinterByte, LostBits, Sel } kind;
    std::uint8_t value = 0;   // Sel: a SelWire::Mode
    SelectResult select = {};
};

class Port final : c1403::Ce126pWire::Link, SelWire::Link {
public:
    static constexpr std::uint32_t kClock = 1'000'000;
    static constexpr std::uint32_t kStartUs = 1000;   // XOUT high this long: a select, not a tone

    Port(void (*send)(const Event&), c1403::Ce140fWire::Link& drive) : send_(send), disk_(drive, kClock, kStartUs) {}

    void step(std::uint64_t now, const c1403::Port11Lines& all) {
        sel_.update(all, now, disk_.sending());
        const c1403::Port11Lines lines = sel_.active() ? c1403::Port11Lines{} : all;
        watch(now, lines);
        printer_.update(lines, now);
        disk_.update(lines, now);
    }
    bool ack() const { return printer_.ack() || disk_.ack() || sel_.ack(); }
    // A nibble is to be on the data lines, before ACK rises. Else they are released.
    bool sending() const { return disk_.sending(); }
    std::uint8_t nibble() const { return disk_.data(); }
    // ACK stays high after a printer byte until then: the Sharp waits.
    void holdPrinter(std::uint64_t until) {
        printer_.busyUntil(until);
        sel_.busyUntil(until);
    }
    // Bytes of the drive for the Sharp.
    void answer(const std::vector<std::uint8_t>& bytes) { disk_.send(bytes); }
    // From select 10 to select 00, or while SEL1 is high.
    bool cassetteOn() const { return cassetteOn_ || sel_.cassetteOn(); }
    // Goes up whenever XOUT rises: what the drive was doing for the Sharp has ended.
    std::uint32_t turn() const { return turn_; }

private:
    void watch(std::uint64_t now, const c1403::Port11Lines& lines) {
        const c1403::Port11Lines was = lines_;
        lines_ = lines;
        const bool dout = lines.data & c1403::kDout;
        if (lines.xout && !was.xout) {
            if (printerBits_) send_({Event::Kind::LostBits, printerBits_});
            ++turn_;
            printerBits_ = 0;
            printing_ = false;
            select_ = {};
            select_.doutAtStart = dout;
            rose_ = now;
        } else if (was.xout && !lines.xout && now - rose_ >= kStartUs) {
            select_.micros = static_cast<std::uint32_t>(now - rose_);
            select_.busyStuck = was.busy;
            select_.complete = select_.bits == 8 && !was.busy;
            printing_ = select_.complete && select_.code == c1403::Ce126pWire::kSelectPrinter;
            send_({Event::Kind::Select, 0, select_});
        }
        if (!lines.busy || was.busy) return;
        if (printing_) ++printerBits_;
        if (lines.xout && select_.bits < 8) {
            if (dout) select_.code = static_cast<std::uint8_t>(select_.code | 1u << select_.bits);
            ++select_.bits;
        }
    }

    void printed(std::uint8_t byte) override {
        printerBits_ = 0;
        send_({Event::Kind::PrinterByte, byte});
    }
    void remote(bool on) override { cassetteOn_ = on; }

    void selected(SelWire::Mode mode) override {
        cassetteOn_ = false;   // from another Sharp, unplugged before its select 00
        send_({Event::Kind::Sel, static_cast<std::uint8_t>(mode)});
    }
    // The older Sharps send 30 for the digit 0 and 4F for the letter O, the later ones F0 and
    // 30. Behind the port there is one alphabet, the later ones'.
    void selPrinted(std::uint8_t byte) override {
        send_({Event::Kind::PrinterByte, static_cast<std::uint8_t>(byte == 0x30 ? 0xF0 : byte == 0x4F ? 0x30 : byte)});
    }
    void selLost(std::uint8_t bits) override { send_({Event::Kind::LostBits, bits}); }

    void (*send_)(const Event&);
    c1403::Ce126pWire printer_{*this, kClock, kStartUs};
    c1403::Ce140fWire disk_;
    SelWire sel_{*this};
    c1403::Port11Lines lines_;
    SelectResult select_;
    std::uint64_t rose_ = 0;
    bool printing_ = false;
    std::uint8_t printerBits_ = 0;   // of the byte under way
    std::uint32_t turn_ = 0;
    bool cassetteOn_ = false;
};
