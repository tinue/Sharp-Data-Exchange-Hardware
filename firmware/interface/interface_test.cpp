// The messages and the interface against the examples in protocol/frames.txt and a
// program that talks to it. Argument: the path of frames.txt.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "interface.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using Bytes = std::vector<std::uint8_t>;

static Bytes fromHex(const std::string& s) {
    Bytes out;
    if (s != "-")
        for (std::size_t i = 0; i < s.size(); i += 2) out.push_back(static_cast<std::uint8_t>(std::stoi(s.substr(i, 2), nullptr, 16)));
    return out;
}

static Bytes encoded(std::uint8_t type, std::uint16_t id, const Bytes& body) {
    std::array<std::uint8_t, usb::kMaxFrame> out;
    const std::size_t n = usb::encode({type, id, body.data(), body.size()}, out);
    return Bytes(out.begin(), out.begin() + static_cast<long>(n));
}

struct Message {
    std::uint8_t type;
    std::uint16_t id;
    Bytes body;
};

struct Program final : Interface::Out {
    std::size_t space = 4096;
    usb::FrameReader reader;
    std::vector<Message> got;
    std::unique_ptr<Interface> device = std::make_unique<Interface>(*this, std::array<std::uint8_t, 8>{1, 2, 3, 4, 5, 6, 7, 8});
    std::size_t room() override { return space; }
    void write(const std::uint8_t* data, std::size_t size) override {
        CHECK(size <= space);
        for (; size; --size)
            if (const usb::Frame* f = reader.push(*data++)) got.push_back({f->type, f->id, Bytes(f->body, f->body + f->size)});
    }
    void send(std::uint8_t type, std::uint16_t id, const Bytes& body) {
        for (const std::uint8_t b : encoded(type, id, body)) device->received(b);
    }
    void start(bool listen) {
        device->connected(true);
        send(usb::kHello, 1, {1});
        if (listen) send(usb::kListen, 2, {1});
        got.clear();
    }
    void print(const char* text, std::uint64_t now) {
        for (; *text; ++text) device->printed(static_cast<std::uint8_t>(*text), now);
    }
};

int main(int, char** argv) {
    int examples = 0;
    std::ifstream file(argv[1]);
    for (std::string line; std::getline(file, line);) {
        if (line[0] == '#') continue;
        std::string type, id, body, wire;
        std::istringstream(line) >> type >> id >> body >> wire;
        const auto t = static_cast<std::uint8_t>(std::stoi(type, nullptr, 16));
        const auto n = static_cast<std::uint16_t>(std::stoi(id, nullptr, 16));
        CHECK(encoded(t, n, fromHex(body)) == fromHex(wire));
        usb::FrameReader reader;
        int found = 0;
        for (const std::uint8_t b : fromHex(wire))
            if (const usb::Frame* f = reader.push(b)) {
                ++found;
                CHECK(f->type == t && f->id == n && Bytes(f->body, f->body + f->size) == fromHex(body));
            }
        CHECK(found == 1);
        ++examples;
    }
    CHECK(examples >= 12);
    {   // Damage anywhere loses that frame only; so does one that is too long.
        const Bytes good = encoded(0x41, 7, {1, 0, 2, 0, 3});
        for (std::size_t i = 0; i + 1 < good.size(); ++i)
            for (int bit = 0; bit < 8; ++bit) {
                Bytes bad = good;
                bad[i] = static_cast<std::uint8_t>(bad[i] ^ 1 << bit);
                usb::FrameReader reader;
                int found = 0;
                for (const std::uint8_t b : bad) found += reader.push(b) != nullptr;
                CHECK(!found);
                for (const std::uint8_t b : good) found += reader.push(b) != nullptr;
                CHECK(found == 1);
            }
        usb::FrameReader reader;
        for (int i = 0; i < 5000; ++i) CHECK(!reader.push(0x11));
        CHECK(!reader.push(0));
        int found = 0;
        for (const std::uint8_t b : good) found += reader.push(b) != nullptr;
        CHECK(found == 1);
    }
    {   // Nothing without HELLO; then its answer, and 19 for what isn't there.
        Program p;
        p.device->connected(true);
        p.send(usb::kListen, 1, {1});
        p.device->printed('A', 0);
        p.device->printed(0x0D, 0);
        p.device->poll(1'000'000);
        CHECK(p.got.empty());
        p.send(usb::kHello, 5, {1});
        CHECK(p.got.size() == 1 && p.got[0].type == 0x81 && p.got[0].id == 5);
        CHECK(p.got[0].body == (Bytes{0, 1, 0, 1, 0, 1, 0, 1, 2, 3, 4, 5, 6, 7, 8}));
        p.send(0x22, 6, {});
        CHECK(p.got.size() == 2 && p.got[1].type == 0xA2 && p.got[1].id == 6 && p.got[1].body == Bytes{0x19});
        p.send(usb::kUpdate, 7, {'N', 'O', 'N', 'E'});
        CHECK(p.got[2].body == Bytes{0x19} && !p.device->updateWanted());
        p.send(usb::kUpdate, 8, {'U', 'P', 'D', 'T'});
        CHECK(p.got[3].body == Bytes{0} && p.device->updateWanted());
    }
    {   // A line goes at its 0D, the rest after 100 ms.
        Program p;
        p.start(true);
        p.print("HELLO", 0);
        p.device->poll(99'999);
        CHECK(p.got.empty());
        p.print("\x0D", 1000);
        p.device->poll(1001);
        CHECK(p.got.size() == 1 && p.got[0].type == usb::kPrint && p.got[0].body == (Bytes{0, 0, 0, 0, 'H', 'E', 'L', 'L', 'O', 0x0D}));
        p.print("\x0E", 2000);
        p.device->poll(101'999);
        CHECK(p.got.size() == 1);
        p.device->poll(102'000);
        CHECK(p.got.size() == 2 && p.got[1].id == p.got[0].id + 1 && p.got[1].body == (Bytes{0, 0, 0, 0, 0x0E}));
        // The program closes the port: nothing more, also when it opens it again.
        p.device->connected(false);
        p.device->connected(true);
        p.print("B\x0D", 300'000);
        p.device->poll(900'000);
        CHECK(p.got.size() == 2);
    }
    {   // With nobody listening the last 32 KB stay, and the loss is told.
        Program p;
        for (int i = 0; i < 40000; ++i) p.device->printed(static_cast<std::uint8_t>(i % 251), 0);
        CHECK(!p.device->full());
        p.start(true);
        CHECK(p.device->full());
        Bytes all;
        for (int i = 0; i < 100; ++i) p.device->poll(static_cast<std::uint64_t>(i) * 200'000);
        for (const Message& m : p.got) all.insert(all.end(), m.body.begin() + 4, m.body.end());
        CHECK((Bytes(p.got[0].body.begin(), p.got[0].body.begin() + 4)) == (Bytes{7232 & 255, 7232 >> 8, 0, 0}));
        CHECK(p.got[1].body[0] == 0 && p.got[1].body[1] == 0);
        CHECK(all.size() == Interface::kKept && !p.device->full());
        for (std::size_t i = 0; i < all.size(); ++i) CHECK(all[i] == (i + 7232) % 251);
    }
    {   // A program that doesn't read: nothing is written beyond the room, the Sharp waits.
        Program p;
        p.start(true);
        p.space = 100;
        std::size_t sent = 0;
        while (!p.device->full()) {
            p.device->printed(0x0D, 0);
            p.device->poll(++sent);
        }
        CHECK(sent == Interface::kHold && p.got.empty() && !p.device->ready());
        p.space = 4096;
        for (int i = 0; i < 100; ++i) p.device->poll(sent + 200'000);
        CHECK(!p.device->full());
    }
    std::puts("ok");
}
