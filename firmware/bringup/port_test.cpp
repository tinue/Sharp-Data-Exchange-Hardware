// The Sharp's side against the shared port code, as the firmware runs it.
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <vector>

#include "port.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static std::vector<Event> events;

// With the waits of the PC-1403's ROM.
struct Sharp {
    Port port{[](const Event& e) { events.push_back(e); }};
    std::uint64_t now = 0;
    c1403::Port11Lines l;
    Sharp() { events.clear(); }

    void run(std::uint32_t us) { for (; us; --us, ++now) port.step(now, l); }
    void dout(bool on) { l.data = on ? c1403::kDout : 0; }
    void start(bool withDout) { l.xout = true; dout(withDout); run(10000); }
    void selectBit(bool bit) {
        dout(bit);
        run(300);
        CHECK(port.ack());
        l.busy = true;
        run(27);
        CHECK(!port.ack());
        l.busy = false;
        run(10);
    }
    void finish() { dout(false); run(100); l.xout = false; run(1); }
    void select(std::uint8_t code, bool withDout = true) {
        start(withDout);
        for (int i = 0; i < 8; ++i) selectBit(code >> i & 1);
        finish();
    }
    void printerBit(bool bit) {
        CHECK(!port.ack());
        dout(bit);
        run(20);
        l.busy = true;
        run(20);
        CHECK(port.ack());
        dout(!bit);   // DOUT counts only when BUSY rises
        run(5);
        l.busy = false;
        run(20);
        CHECK(!port.ack());
    }
    void printerByte(std::uint8_t byte) { for (int i = 0; i < 8; ++i) printerBit(byte >> i & 1); }
    void diskByte(std::uint8_t byte) {
        for (const int nibble : {byte & 15, byte >> 4}) {
            l.data = static_cast<std::uint8_t>(nibble);
            run(20);
            l.busy = true;
            run(20);
            CHECK(port.ack());
            l.busy = false;
            run(20);
            CHECK(!port.ack());
        }
    }
};

int main() {
    // Every code, as the PC-1403 (DOUT high) and the PC-1401 start it. The drive's are for the PC-1403 only.
    for (const bool withDout : {false, true})
        for (int code = 0; code < 256; ++code) {
            Sharp s;
            s.select(static_cast<std::uint8_t>(code), withDout);
            CHECK(events.size() == 1 && events[0].kind == Event::Kind::Select);
            const SelectResult& r = events[0].select;
            CHECK(r.complete && r.code == code && r.bits == 8 && r.doutAtStart == withDout);
            const bool answer = code == 0x41 || code == 0x45 || code == 0x0F;
            if (!withDout && code != 0x0F) continue;
            CHECK(s.port.ack() == answer);
            s.run(7900);
            CHECK(s.port.ack() == answer);
            s.run(200);
            CHECK(!s.port.ack());
        }
    {   // Tape tones never raise ACK.
        Sharp s;
        for (int i = 0; i < 1000; ++i) {
            s.l.xout = !s.l.xout;
            s.run(i % 2 ? 125 : 250);
            CHECK(!s.port.ack());
        }
        CHECK(events.empty());
    }
    {   // The Sharp gives up without seeing ACK.
        Sharp s;
        s.start(true);
        s.finish();
        CHECK(events.size() == 1 && !events[0].select.complete && events[0].select.bits == 0 && !s.port.ack());
    }
    {   // BRK after three bits, then a good select, then one during its answer.
        Sharp s;
        s.start(true);
        for (int i = 0; i < 3; ++i) s.selectBit(true);
        s.finish();
        CHECK(events.size() == 1 && !events[0].select.complete && events[0].select.bits == 3);
        s.run(100);
        s.select(0x41);
        CHECK(events.size() == 2 && events[1].select.complete && s.port.ack());
        s.run(1000);
        s.l.xout = true;
        s.run(1);
        CHECK(!s.port.ack());
    }
    {   // Printer bytes: every value.
        Sharp s;
        s.select(0x20);
        for (int v = 0; v < 256; ++v) {
            s.printerByte(static_cast<std::uint8_t>(v));
            CHECK(events.back().kind == Event::Kind::PrinterByte && events.back().value == v);
        }
        CHECK(events.size() == 257);
        // A select in the middle of a byte drops it.
        for (int i = 0; i < 3; ++i) s.printerBit(true);
        s.select(0x20);
        CHECK(events[257].kind == Event::Kind::LostBits && events[257].value == 3);
        s.printerByte(0x0D);
        CHECK(events.back().kind == Event::Kind::PrinterByte && events.back().value == 0x0D);
    }
    {   // Disk bytes: every value. The printer stays out of it.
        Sharp s;
        s.select(0x41);
        s.run(9000);
        for (int v = 0; v < 256; ++v) {
            s.diskByte(static_cast<std::uint8_t>(v));
            CHECK(events.back().kind == Event::Kind::DiskByte && events.back().value == v);
        }
        CHECK(events.size() == 257);
    }
    std::puts("ok");
}
