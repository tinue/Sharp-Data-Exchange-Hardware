// The Sharp's side against the shared port code, as the firmware runs it.
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

#include "port.hpp"
#include "test_disk.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

static std::vector<Event> events;
static std::vector<PortWithDisk::Shown> shown;

// With the waits of the PC-1403's ROM.
struct Sharp {
    PortWithDisk all{[](const Event& e) { events.push_back(e); }, [](const PortWithDisk::Shown& s) { shown.push_back(s); }};
    Port& port = all.port;
    std::uint64_t now = 0;
    c1403::Port11Lines l;
    Sharp() { events.clear(), shown.clear(); }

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
            CHECK(!port.sending());
            l.data = static_cast<std::uint8_t>(nibble);
            run(20);
            l.busy = true;
            run(20);
            CHECK(port.ack());
            l.busy = false;
            run(20);
        }
        l.data = 0;   // as the ROM does; what stays there with BUSY low is an older Sharp's SEL
    }
    // A byte from the drive. Its nibble is on the lines when ACK rises, until BUSY falls.
    std::uint8_t diskRead() {
        int byte = 0;
        for (const int shift : {0, 4}) {
            for (int us = 0; !port.ack(); ++us) {
                CHECK(us < 10000);
                run(1);
            }
            CHECK(port.sending());
            byte |= port.nibble() << shift;
            run(20);
            l.busy = true;
            run(20);
            CHECK(!port.ack() && port.sending());
            l.busy = false;
            run(1);
        }
        return static_cast<std::uint8_t>(byte);
    }
    // Command 41, the frame and its sum; then the status.
    int frame(const std::vector<std::uint8_t>& bytes, bool read = true) {
        run(2000);
        select(0x41);
        CHECK(!port.sending());
        run(9000);
        std::uint8_t sum = 0;
        for (const std::uint8_t b : bytes) diskByte(b), sum += b;
        diskByte(sum);
        return status = read ? diskRead() : -1;
    }
    int status = 0;
    // The data after the status, and its sum.
    std::vector<std::uint8_t> rest(int count) {
        std::vector<std::uint8_t> out;
        int sum = status;
        for (int i = 0; i < count; ++i) out.push_back(diskRead()), sum += out.back();
        CHECK(diskRead() == (sum & 255));
        return out;
    }
    static std::vector<std::uint8_t> name(std::uint8_t command, const char* n, std::initializer_list<std::uint8_t> more = {}) {
        std::vector<std::uint8_t> out{command, 'X', ':'};
        for (; *n; ++n) out.push_back(static_cast<std::uint8_t>(*n));
        out.insert(out.end(), more);
        return out;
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
    {   // The cassette: on from 10 to 00, whatever comes between.
        Sharp s;
        CHECK(!s.port.cassetteOn());
        for (const auto& [code, on] : {std::pair{0x10, true}, {0x0F, true}, {0x00, false}, {0x20, false}}) {
            s.select(static_cast<std::uint8_t>(code), false);
            CHECK(s.port.cassetteOn() == on);
            s.run(9000);
        }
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
    const auto text = [](const std::vector<std::uint8_t>& v) { return std::string(v.begin(), v.end()); };
    {   // FILES, both files, then past the end.
        Sharp s;
        CHECK(s.frame(Sharp::name(0x05, "*       .*  ")) == 0);
        CHECK(s.rest(1) == std::vector<std::uint8_t>{2});
        CHECK(s.frame({0x06}) == 0 && text(s.rest(15)).substr(0, 14) == "X:DATA    .TXT");
        CHECK(s.frame({0x06}) == 0 && text(s.rest(15)).substr(0, 14) == "X:HELLO   .BAS");
        CHECK(s.frame({0x06}) == 0x10);
        using Kind = PortWithDisk::Shown::Kind;
        const std::size_t n = shown.size();   // 06, its sum, the error, the status
        CHECK(shown[n - 4].kind == Kind::FromSharp && shown[n - 3].kind == Kind::FromSharp);
        CHECK(shown[n - 2].kind == Kind::Error && shown[n - 1].kind == Kind::ToSharp && shown[n - 1].value == 0x10);
    }
    {   // SAVE of every byte value, in two blocks, then LOAD M's way to read it back.
        Sharp s;
        std::vector<std::uint8_t> file(400);
        for (int i = 0; i < 400; ++i) file[i] = static_cast<std::uint8_t>(i ? i * 7 : 0xFF);
        CHECK(s.frame(Sharp::name(0x10, "T       .BAS", {0x20})) == 0);
        CHECK(s.frame({0x11, 0x00, 400 & 255, 400 >> 8, 0}) == 0);
        for (int from = 0; from < 400; from += 256) {
            std::uint8_t sum = 0;
            for (int i = from; i < 400 && i < from + 256; ++i) s.diskByte(file[i]), sum += file[i];
            s.diskByte(sum);
            CHECK(s.diskRead() == 0);
        }
        CHECK(s.frame(Sharp::name(0x0E, "T       .BAS")) == 0);
        CHECK(s.rest(4) == (std::vector<std::uint8_t>{0x20, 400 & 255, 400 >> 8, 0}));
        CHECK(s.frame({0x0F, 0x00}) == 0);
        std::vector<std::uint8_t> back;
        for (int from = 0; from < 400; from += 256) {
            std::uint8_t sum = 0;
            for (int i = from; i < 400 && i < from + 256; ++i) back.push_back(s.diskRead()), sum += back.back();
            CHECK(s.diskRead() == sum);
        }
        CHECK(back == file && s.diskRead() == 0);
        s.run(2000);
        CHECK(!s.port.sending() && !s.port.ack());
    }
    {   // BRK while an answer waits: the data lines are let go at once.
        Sharp s;
        s.frame(Sharp::name(0x05, "*       .*  "), false);
        s.run(2000);
        CHECK(s.port.sending() && s.port.ack());
        s.l.xout = true;
        s.run(1);
        CHECK(!s.port.sending() && !s.port.ack());
        s.l.xout = false;
        s.run(5000);
        CHECK(s.frame(Sharp::name(0x05, "*       .BAS")) == 0 && s.rest(1) == std::vector<std::uint8_t>{1});
    }
    // The PC-1261, with the waits of its ROM (0985, CBDC, A282, 9B15).
    constexpr std::uint8_t sel1 = c1403::kIo1, sel2 = c1403::kIo2, both = sel1 | sel2;
    struct Pc1261 : Sharp {
        std::uint8_t sel = 0;
        void set(std::uint8_t s, std::uint32_t us) { sel = l.data = s, run(us); }
        void clear() { set(sel2, 20), set(both, 1020); }
        bool probe() {   // is there a printer?
            clear();
            set(sel2, 900);
            CHECK(!port.ack());
            l.busy = true;
            run(20);
            const bool there = port.ack();
            l.busy = false;
            run(4000);
            clear();
            set(sel2, 900);
            set(0, 900);
            return there;
        }
        void byte(std::uint8_t v, int bits = 8) {
            for (int i = 0; i < bits; ++i) {
                l.data = static_cast<std::uint8_t>(sel | (v >> i & 1 ? c1403::kDout : 0));
                run(60);
                CHECK(!port.ack());
                l.busy = true;
                run(20);
                CHECK(port.ack());
                run(60);
                l.busy = false;
                run(100);
            }
        }
        static std::vector<int> printed() {
            std::vector<int> out;
            for (const Event& e : events)
                if (e.kind == Event::Kind::PrinterByte) out.push_back(e.value);
            return out;
        }
        static bool lost() {
            for (const Event& e : events)
                if (e.kind == Event::Kind::LostBits) return true;
            return false;
        }
    };
    {   // It finds the printer, and prints every code: 0 and O as a PC-1403 sends them.
        Pc1261 s;
        CHECK(s.probe() && Pc1261::printed().empty() && !Pc1261::lost());
        s.set(sel2, 900);
        for (int v = 0; v < 256; ++v) s.byte(static_cast<std::uint8_t>(v));
        s.set(0, 900);
        CHECK(!s.port.ack() && !Pc1261::lost());
        std::vector<int> want;
        for (int v = 0; v < 256; ++v) want.push_back(v == 0x30 ? 0xF0 : v == 0x4F ? 0x30 : v);
        CHECK(Pc1261::printed() == want);
        // It leaves in the middle of a byte; the next one is whole again.
        s.set(sel2, 900);
        s.byte(0xFF, 3);
        s.set(0, 900);
        CHECK(events[events.size() - 2].kind == Event::Kind::LostBits && events[events.size() - 2].value == 3);
        s.set(sel2, 900);
        s.byte('A');
        CHECK(events.back().value == 'A');
    }
    {   // The program doesn't read: ACK stays high after a byte, but never during the search.
        Pc1261 s;
        s.port.holdPrinter(1'000'000'000);
        CHECK(s.probe());
        s.set(sel2, 900);
        s.byte('A');
        CHECK(s.port.ack());
        s.port.holdPrinter(0);
        s.run(1);
        s.byte('B');
        CHECK((Pc1261::printed() == std::vector<int>{'A', 'B'}));
    }
    {   // The cassette while SEL1 is high. The tones do nothing, nor does XOUT high for long.
        Pc1261 s;
        s.select(0x10);   // a PC-1403's, unplugged during its CSAVE
        s.set(0, 5000);
        CHECK(s.port.cassetteOn());
        s.set(sel1, 900);
        CHECK(s.port.cassetteOn());
        for (int i = 0; i < 100; ++i) {
            s.l.xout = !s.l.xout;
            s.run(i % 10 ? 125 : 5000);
            CHECK(!s.port.ack() && s.port.cassetteOn());
        }
        s.set(0, 5);
        CHECK(!s.port.cassetteOn());
    }
    {   // A PC-1403's nibbles are no SEL, also as slowly as its ROM sends them, and a PC-1360's.
        Sharp s;
        for (int v = 0; v < 256; ++v) {
            s.select(0x41);   // one byte only, which no command is complete with
            s.run(9000);
            for (const int nibble : {v & 15, v >> 4}) {
                s.l.data = static_cast<std::uint8_t>(nibble);
                s.run(450);
                CHECK(!s.port.ack());
                s.l.busy = true;
                s.run(2000);
                CHECK(s.port.ack());
                s.l.busy = false;
                s.run(20);
                s.l.data = 0;
                s.run(20);
            }
            s.run(1000);
        }
        for (const Event& e : events) CHECK(e.kind == Event::Kind::Select);
    }
    {   // Nor is the drive's own nibble, which the inputs see: 3 waits there until the Sharp takes it.
        Sharp s;
        s.frame(Sharp::name(0x05, "*       .*  "), false);
        s.run(2000);
        for (int i = 0; i < 4; ++i) {
            CHECK(s.port.sending());
            s.l.data = both;
            s.run(5000);
            CHECK(s.port.ack());
            s.l.busy = true;
            s.run(300);
            s.l.busy = false;
            s.run(1);
        }
        for (const Event& e : events) CHECK(e.kind == Event::Kind::Select);
    }
    {   // From one Sharp to the other and back, the interface running on.
        Pc1261 s;
        s.select(0x20);
        s.printerByte('A');
        s.set(0, 5000);
        CHECK(s.probe());
        s.set(sel2, 900);
        s.byte('B');
        s.set(0, 5000);
        s.select(0x20);
        s.printerByte('C');
        CHECK((Pc1261::printed() == std::vector<int>{'A', 'B', 'C'}));
    }
    std::puts("ok");
}
