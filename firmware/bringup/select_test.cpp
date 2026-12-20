// c++ -std=c++17 -Wall -Wextra select_test.cpp -o build/select_test && build/select_test
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#include "printer.hpp"
#include "select.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

// The computer's side, with the waits of the PC-1403's ROM.
struct Sharp {
    Select device;
    std::uint32_t now;
    bool xout = false, busy = false, dout = false;
    SelectResult last;
    explicit Sharp(std::uint32_t start = 0) : now(start) {}

    void run(std::uint32_t us) {
        for (; us; --us, ++now) {
            const auto r = device.step(now, xout, busy, dout);
            if (r.kind != SelectResult::Kind::None) last = r;
        }
    }
    void start(bool withDout) { xout = true; dout = withDout; run(40000); }
    void sendBit(bool bit) {
        dout = bit;
        run(5000);
        CHECK(device.ack());
        busy = true;
        run(27);
        CHECK(!device.ack());
        busy = false;
        run(10);
    }
    void finish() { dout = false; run(100); xout = false; run(1); }
};

int main() {
    // Every code, with both models' start, and over the timer's wrap.
    for (const bool withDout : {false, true})
        for (int code = 0; code < 256; ++code) {
            Sharp s(0xFFFFFFFFu - 60000);
            s.start(withDout);
            CHECK(s.device.ack());
            for (int i = 0; i < 8; ++i) s.sendBit(code >> i & 1);
            CHECK(!s.device.ack());
            s.finish();
            CHECK(s.last.kind == SelectResult::Kind::Code);
            CHECK(s.last.code == code && s.last.bits == 8 && s.last.doutAtStart == withDout);
            const bool answer = code == 0x41 || code == 0x45 || code == 0x0F;
            CHECK(s.device.ack() == answer);
            s.run(7900);
            CHECK(s.device.ack() == answer);
            s.run(200);
            CHECK(!s.device.ack());
        }
    {   // Tape tones never raise ACK.
        Sharp s;
        for (int i = 0; i < 1000; ++i) {
            s.xout = !s.xout;
            s.run(i % 2 ? 125 : 250);
            CHECK(!s.device.ack());
        }
        CHECK(s.last.kind == SelectResult::Kind::None);
    }
    {   // The Sharp gives up without seeing ACK.
        Sharp s;
        s.start(true);
        s.finish();
        CHECK(s.last.kind == SelectResult::Kind::Aborted && s.last.bits == 0);
        CHECK(!s.device.ack());
    }
    {   // BRK after three bits, then a good select.
        Sharp s;
        s.start(true);
        for (int i = 0; i < 3; ++i) s.sendBit(true);
        s.finish();
        CHECK(s.last.kind == SelectResult::Kind::Aborted && s.last.bits == 3);
        s.run(100);
        s.start(true);
        for (int i = 0; i < 8; ++i) s.sendBit(0x20 >> i & 1);
        s.finish();
        CHECK(s.last.kind == SelectResult::Kind::Code && s.last.code == 0x20);
    }
    {   // A new select during the answer pulse ends it.
        Sharp s;
        s.start(true);
        for (int i = 0; i < 8; ++i) s.sendBit(0x41 >> i & 1);
        s.finish();
        CHECK(s.device.ack());
        s.run(1000);
        s.xout = true;
        s.run(1);
        CHECK(!s.device.ack());
    }
    {   // Printer bytes: every value, ACK low at rest and high while BUSY is.
        PrinterBytes p;
        p.step(true, true);
        CHECK(!p.ack());    // nothing before select 20
        p.step(false, false);
        p.start();
        const auto bit = [&](bool b) {
            CHECK(!p.ack());
            CHECK(!p.step(false, b));
            CHECK(!p.step(true, b));
            CHECK(p.ack());
            CHECK(!p.step(true, !b));    // DOUT counts only when BUSY rises
            const auto done = p.step(false, b);
            CHECK(!p.ack());
            return done;
        };
        for (int value = 0; value < 256; ++value)
            for (int i = 0; i < 8; ++i) {
                const auto done = bit(value >> i & 1);
                CHECK(done.has_value() == (i == 7));
                if (done) CHECK(*done == value);
            }
        // A select in the middle of a byte drops it and lets ACK go.
        bit(true), bit(true);
        p.step(true, true);
        CHECK(p.stop() == 3 && !p.ack() && !p.on());
        p.start();
        for (int i = 0; i < 8; ++i) {
            const auto done = bit(0x0D >> i & 1);
            if (i == 7) CHECK(done && *done == 0x0D);
        }
    }
    std::puts("ok");
}
