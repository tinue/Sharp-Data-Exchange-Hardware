// The messages and the interface against the examples in protocol/frames.txt and a
// program that talks to it. Argument: the path of frames.txt.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "drive.hpp"
#include "Port11/WholeFileVolume.hpp"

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

struct Program : Interface::Out {
    std::size_t space = 4096;
    usb::FrameReader reader;
    std::vector<Message> got;
    std::unique_ptr<Interface> device = std::make_unique<Interface>(*this, std::array<std::uint8_t, 8>{1, 2, 3, 4, 5, 6, 7, 8});
    // The time that wait() takes, and what it does besides.
    std::uint64_t clock = 0;
    std::function<bool()> waiting = [] { return false; };
    std::uint64_t now() override { return clock; }
    bool wait() override {
        clock += 1000;
        return waiting();
    }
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

// Serves files as sde does, and is the Sharp on the other side.
struct Served final : Program {
    struct Handle {
        int drive;
        std::string name;
        Bytes bytes;
        bool writes, data;
    };
    std::map<std::string, Bytes> disk[2];
    std::map<int, Handle> handles;
    std::set<std::string> isProtected;
    std::vector<int> asked;         // the types, in order
    std::size_t seen = 0;           // of `got`
    int silentFrom = -1;            // no answer from this many requests on
    int brkAt = -1;                 // the Sharp gives up while this one waits
    std::vector<std::string> log;
    Bytes sharp;                    // what the Sharp got
    std::size_t taken = 0;
    LocalDisk* local;
    Drive drive{*device, [this](const Bytes& b) { sharp.insert(sharp.end(), b.begin(), b.end()); },
                [this](const std::string& l, std::uint8_t) { log.push_back(l); }, local};

    explicit Served(LocalDisk* localDisk = nullptr) : local(localDisk) {
        waiting = [this] { return serve(); };
        device->connected(true);
        hello();
    }
    void hello() {
        send(usb::kHello, 1, {1});
        handles.clear();
        drive.doOrders();
    }
    static unsigned number(const Bytes& b, std::size_t at, int n) {
        unsigned v = 0;
        for (int i = 0; i < n; ++i) v |= static_cast<unsigned>(b.at(at + static_cast<std::size_t>(i))) << 8 * i;
        return v;
    }
    bool serve() {
        for (; seen < got.size(); ++seen) {
            const Message m = got[seen];
            if (m.type < usb::kList || m.type > usb::kFree) continue;
            asked.push_back(m.type);
            const int n = static_cast<int>(asked.size());
            if (brkAt == n) { ++seen; return false; }
            if (silentFrom >= 0 && n > silentFrom) continue;
            send(m.type | usb::kReply, m.id, answer(m));
        }
        return true;
    }
    Bytes answer(const Message& m) {
        const auto name = [&](std::size_t at) { return std::string(m.body.begin() + static_cast<long>(at), m.body.begin() + static_cast<long>(at) + 11); };
        const auto four = [](Bytes b, std::size_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> 8 * i)); return b; };
        switch (m.type) {
        case usb::kList: {
            CHECK(m.body.size() == 3);
            auto& files = disk[m.body[0]];
            Bytes out{0, static_cast<std::uint8_t>(files.size()), static_cast<std::uint8_t>(files.size() >> 8)};
            auto f = files.begin();
            std::advance(f, number(m.body, 1, 2));
            for (; f != files.end() && out.size() + 12 <= usb::kMaxBody; ++f) {
                out.insert(out.end(), f->first.begin(), f->first.end());
                out.push_back(isProtected.count(f->first) ? 1 : 0);
            }
            return out;
        }
        case usb::kOpen: {
            CHECK(m.body.size() == 14);
            auto& files = disk[m.body[2]];
            if (!files.count(name(3))) return {0x10};
            const Bytes& b = files[name(3)];
            handles[static_cast<int>(number(m.body, 0, 2))] = {m.body[2], name(3), b, false, false};
            Bytes out = four({0}, b.size());
            out.push_back(isProtected.count(name(3)) ? 1 : 0);
            return out;
        }
        case usb::kRead: {
            CHECK(m.body.size() == 8);
            const Handle& h = handles.at(static_cast<int>(number(m.body, 0, 2)));
            Bytes out{0};
            for (unsigned i = number(m.body, 2, 4), n = number(m.body, 6, 2); n; --n, ++i) out.push_back(h.bytes.at(i));
            return out;
        }
        case usb::kCreate: {
            CHECK(m.body.size() == 19);
            if (isProtected.count(name(3))) return {0x12};
            Bytes old;
            if (const unsigned keep = number(m.body, 15, 4)) {
                old = disk[m.body[2]].at(name(3));
                CHECK(keep <= old.size());
                old.resize(keep);
            }
            handles[static_cast<int>(number(m.body, 0, 2))] = {m.body[2], name(3), old, true, m.body[14] == 1};
            return {0};
        }
        case usb::kWrite: {
            Handle& h = handles.at(static_cast<int>(number(m.body, 0, 2)));
            CHECK(h.writes && number(m.body, 2, 4) == h.bytes.size());
            h.bytes.insert(h.bytes.end(), m.body.begin() + 6, m.body.end());
            return {0};
        }
        case usb::kCommit: {
            const Handle& h = handles.at(static_cast<int>(number(m.body, 0, 2)));
            disk[h.drive][h.name] = h.bytes;
            return {0};
        }
        case usb::kClose: handles.erase(static_cast<int>(number(m.body, 0, 2))); return {0};
        case usb::kDelete: return {static_cast<std::uint8_t>(disk[m.body[0]].erase(name(1)) ? 0 : 0x10)};
        case usb::kRename: {
            auto& files = disk[m.body[0]];
            if (files.count(name(12))) return {0x11};
            files[name(12)] = files.at(name(1));
            files.erase(name(1));
            return {0};
        }
        case usb::kProtect: m.body[12] ? (void)isProtected.insert(name(1)) : (void)isProtected.erase(name(1)); return {0};
        case usb::kFree: return four({0}, 123456);
        }
        return {usb::kUnknown};
    }
    std::uint8_t request(std::uint8_t type, const Bytes& body) {   // the status
        static std::uint16_t id = 100;
        send(type, ++id, body);
        drive.doOrders();
        serve();
        for (const Message& m : got)
            if (m.type == (type | usb::kReply) && m.id == id) return m.body[0];
        return 0xEE;
    }

    void bytes(Bytes b) {   // and their sum
        std::uint8_t sum = 0;
        for (const std::uint8_t c : b) drive.link().received(c), sum = static_cast<std::uint8_t>(sum + c);
        drive.link().received(sum);
    }
    // A command; its status.
    int frame(const Bytes& b) {
        sharp.clear();
        taken = 0;
        drive.link().selected(0x41);
        bytes(b);
        return next();
    }
    int next() {
        if (taken == sharp.size()) {
            drive.link().drained();
            serve();
        }
        return taken < sharp.size() ? sharp[taken++] : -1;
    }
    Bytes rest(std::size_t n) {
        Bytes out;
        while (n--) out.push_back(static_cast<std::uint8_t>(next()));
        return out;
    }
    static Bytes named(std::uint8_t command, const std::string& name, const Bytes& more = {}) {
        Bytes out{command};
        out.insert(out.end(), name.begin(), name.end());
        out.insert(out.end(), more.begin(), more.end());
        return out;
    }
    int save(const std::string& name, const Bytes& file) {
        if (const int s = frame(named(0x10, name, {0x20}))) return s;
        const auto size = static_cast<unsigned>(file.size());
        if (const int s = frame({0x11, 0, static_cast<std::uint8_t>(size), static_cast<std::uint8_t>(size >> 8), 0})) return s;
        for (std::size_t at = 0; at < file.size(); at += 256) {
            bytes(Bytes(file.begin() + static_cast<long>(at), file.begin() + static_cast<long>(std::min(at + 256, file.size()))));
            if (const int s = next()) return s;
        }
        return 0;
    }
};

static Bytes pattern(std::size_t n) {
    Bytes b(n);
    for (std::size_t i = 0; i < n; ++i) b[i] = static_cast<std::uint8_t>(i ? i * 7 + i / 256 : 0xFF);
    return b;
}

// Which disk is in X: the interface's own, or the program's.
static void testLocalDisk() {
    struct Card final : c1403::WholeFileVolume {   // with one file
        using Error = c1403::VolumeError;
        std::vector<c1403::VolumeEntry> list(const std::string&, Error&) override { return {{"CARD    BAS", false, 0}}; }
        std::optional<Bytes> read(const std::string&, Error&) override { return Bytes{}; }
        Error write(const std::string&, const Bytes&) override { return Error::None; }
        Error remove(const std::string&) override { return Error::None; }
        Error rename(const std::string&, const std::string&) override { return Error::None; }
        Error setProtected(const std::string&, bool) override { return Error::None; }
        std::uint64_t freeBytes() override { return 0; }
        Error format() override { return Error::Refused; }
        std::string where() const override { return {}; }
    };
    struct Local final : LocalDisk {
        bool in = false, was = false;
        int given = 0;
        bool changed() override { return in != was; }
        std::unique_ptr<c1403::Ce140fVolume> disk() override {
            was = in;
            ++given;
            return in ? std::make_unique<Card>() : nullptr;
        }
    } local;
    Served s(&local);
    const auto files = [&] {   // the status, or how many files there are
        s.drive.checkLocalDisk();
        const int status = s.frame(Served::named(0x05, "X:*       .*  "));
        return status ? -status : s.rest(2)[0];
    };
    s.disk[0] = {{"A       BAS", {1}}, {"B       BAS", {1}}};
    CHECK(files() == -0x15 && files() == -0x15 && local.given == 1);   // neither: no disk
    local.in = true;
    CHECK(files() == 1 && files() == 1 && local.given == 2 && s.asked.empty() && !s.drive.hasDisk());
    s.hello();   // a program that serves nothing, as `sde printer`
    CHECK(files() == 1 && s.request(usb::kServe, {0, 0}) == 0 && files() == 1 && local.given == 2);
    CHECK(s.request(usb::kServe, {0, 1}) == 0 && files() == 2 && s.drive.hasDisk());
    local.in = false;   // the card goes and comes while the program serves
    CHECK(files() == 2 && local.given == 2);
    CHECK(s.request(usb::kServe, {0, 0}) == 0 && files() == -0x15);
    CHECK(s.request(usb::kServe, {0, 1}) == 0 && files() == 2);
    local.in = true;
    s.device->connected(false);   // the program is gone without a word
    s.drive.doOrders();
    CHECK(files() == 1);
    local.in = false;
    CHECK(files() == -0x15);
}

static void testDrive() {
    const char *all = "X:*       .*  ";
    {   // Without a disk, at once and without asking; SERVE, DRIVES and their limits.
        Served s;
        CHECK(s.frame(Served::named(0x05, all)) == 0x15 && s.asked.empty());
        CHECK(s.request(usb::kServe, {1, 1}) == usb::kNoDisk);   // Y: with one drive
        CHECK(s.request(usb::kServe, {2, 1}) == usb::kUnknown && s.request(usb::kDrives, {3}) == usb::kUnknown);
        CHECK(s.request(usb::kServe, {0, 1}) == 0 && s.drive.hasDisk());
        CHECK(s.request(usb::kDrives, {2}) == usb::kRefused);
        CHECK(s.frame(Served::named(0x05, all)) == 0 && s.rest(2) == (Bytes{0, 0}));
        CHECK(s.request(usb::kServe, {0, 0}) == 0 && !s.drive.hasDisk());
        CHECK(s.request(usb::kDrives, {2}) == 0 && s.request(usb::kServe, {1, 1}) == 0);
        CHECK(s.frame({0x1D, 0x02}) == 0 && s.rest(4) == (Bytes{0x40, 0xE2, 0x01, 0x23}));
        CHECK(s.frame({0x1D, 0x01}) == 0x15);
        s.hello();   // another program: one drive, nothing served
        CHECK(!s.drive.hasDisk() && s.request(usb::kServe, {1, 1}) == usb::kNoDisk);
    }
    {   // The lamp: from an access until three seconds after the last one.
        Served s;
        constexpr std::uint64_t second = 1'000'000;
        s.frame({0x1D, 0x01});   // without a disk
        CHECK(!s.drive.motorOn(0));
        s.request(usb::kServe, {0, 1});
        CHECK(!s.drive.motorOn(10 * second));
        s.frame({0x1D, 0x01});
        CHECK(s.drive.motorOn(20 * second) && s.drive.motorOn(23 * second - 1) && !s.drive.motorOn(23 * second));
        s.frame({0x1D, 0x01});
        CHECK(s.drive.motorOn(30 * second));
        s.frame({0x1D, 0x01});
        CHECK(s.drive.motorOn(32 * second) && s.drive.motorOn(34 * second) && !s.drive.motorOn(35 * second));
    }
    {   // FILES over several LISTs, wildcards, the attribute; KILL, NAME, SET.
        Served s;
        s.request(usb::kServe, {0, 1});
        for (int i = 0; i < 300; ++i) {
            char n[12];
            std::snprintf(n, sizeof n, "F%03d    %s", i, i % 3 ? "BAS" : "TXT");
            s.disk[0][n] = {1};
        }
        s.isProtected = {"F000    TXT"};
        CHECK(s.frame(Served::named(0x05, all)) == 0 && s.rest(1) == Bytes{255});
        CHECK(s.frame(Served::named(0x05, "X:*       .TXT")) == 0 && s.rest(1) == Bytes{100});
        CHECK(s.frame({0x06}) == 0);
        const Bytes entry = s.rest(15);
        CHECK(std::string(entry.begin(), entry.begin() + 14) == "X:F000    .TXT" && entry[14] == 1);
        CHECK(s.frame(Served::named(0x0A, "X:F001    .BAS")) == 0 && !s.disk[0].count("F001    BAS"));
        CHECK(s.frame(Served::named(0x0A, "X:F001    .BAS")) == 0x10);
        CHECK(s.frame(Served::named(0x0B, "X:F002    .BASX:F004    .BAS")) == 0x11);
        CHECK(s.frame(Served::named(0x0B, "X:F002    .BASX:NEW     .BAS")) == 0 && s.disk[0].count("NEW     BAS"));
        CHECK(s.frame(Served::named(0x0C, "X:NEW     .BAS", {0, 1})) == 0 && s.isProtected.count("NEW     BAS"));
        CHECK(s.save("X:NEW     .BAS", pattern(10)) == 0x12);
    }
    {   // SAVE and LOAD of 1000 bytes; every handle is closed again.
        Served s;
        s.request(usb::kServe, {0, 1});
        const Bytes file = pattern(1000);
        CHECK(s.save("X:T1      .BAS", file) == 0 && s.disk[0]["T1      BAS"] == file);
        CHECK(s.frame(Served::named(0x0E, "X:T1      .BAS")) == 0 && s.rest(4) == (Bytes{0x20, 1000 & 255, 1000 >> 8, 0}));
        CHECK(s.frame({0x0F, 0}) == 0);
        Bytes back;
        for (std::size_t at = 0; at < 1000; at += 256) {
            const Bytes block = s.rest(std::min<std::size_t>(256, 1000 - at));
            std::uint8_t sum = 0;
            for (const std::uint8_t b : block) sum = static_cast<std::uint8_t>(sum + b);
            CHECK(s.next() == sum);
            back.insert(back.end(), block.begin(), block.end());
        }
        CHECK(back == file && s.next() == 0 && s.next() == -1);
        CHECK(s.frame({0x04, 0xFF}) == 0);
        s.serve();
        CHECK(s.handles.empty());
        // APPEND: in place of the 1A, and the new 1A at CLOSE.
        s.disk[0]["D       TXT"] = {'A', 13, 10, 0x1A};
        CHECK(s.frame(Served::named(0x03, "X:D       .TXT", {3, 2})) == 0 && s.handles.size() == 1 && s.handles.begin()->second.data);
        CHECK(s.frame({0x15, 2}) == 0);
        s.bytes({'B', 13, 10, 0});
        CHECK(s.next() == 0 && s.disk[0]["D       TXT"].size() == 4);
        s.drive.link().selected(0x45);   // power-off closes it
        CHECK(s.disk[0]["D       TXT"] == (Bytes{'A', 13, 10, 'B', 13, 10, 0x1A}));
    }
    {   // BRK while the program hasn't answered yet: the command ends, the next one works.
        Served s;
        s.request(usb::kServe, {0, 1});
        s.disk[0]["A       BAS"] = pattern(600);
        for (int at = 1; at <= 3; ++at) {
            s.asked.clear();
            s.brkAt = at;
            const bool loads = s.frame(Served::named(0x0E, "X:A       .BAS")) == 0;
            CHECK(loads == (at > 1));
            if (loads) {
                s.rest(5);
                s.frame({0x0F, 0});
                s.rest(600);
            }
            s.brkAt = -1;
            CHECK(s.frame(Served::named(0x05, all)) == 0 && s.rest(1) == Bytes{1});
            s.serve();
            CHECK(s.handles.empty());
        }
        // In a SAVE: the old file stays.
        s.asked.clear();
        s.brkAt = 3;
        CHECK(s.save("X:A       .BAS", pattern(900)) == 0x1D);
        s.brkAt = -1;
        CHECK(s.frame({0x04, 0xFF}) == 0);
        s.serve();
        CHECK(s.disk[0]["A       BAS"] == pattern(600) && s.handles.empty());
    }
    {   // No answer: 1D after 8 s. A late one is no other request's.
        Served s;
        s.request(usb::kServe, {0, 1});
        s.disk[0]["A       BAS"] = {1, 2, 3};
        s.silentFrom = 0;
        const std::uint64_t since = s.clock;
        CHECK(s.frame({0x1D, 1}) == 0 && s.clock - since >= Interface::kPatience && s.clock - since < Interface::kPatience + 10'000);
        const Message late = s.got.back();
        CHECK(late.type == usb::kFree);
        s.silentFrom = -1;
        s.send(late.type | usb::kReply, late.id, {0, 9, 9, 9, 9});
        CHECK(s.frame({0x1D, 1}) == 0 && s.rest(3) == (Bytes{0x40, 0xE2, 0x01}));
        // The program is gone in the middle, or another one starts: at once.
        for (const bool again : {false, true}) {
            s.request(usb::kServe, {0, 1});
            CHECK(s.frame(Served::named(0x03, "X:N       .TXT", {2, 2})) == 0);
            s.waiting = [&] {
                if (again) s.send(usb::kHello, 1, {1});
                else s.device->connected(false);
                return true;
            };
            const std::uint64_t now = s.clock;
            CHECK(s.frame(Served::named(0x0E, "X:A       .BAS")) == 0x1D && s.clock - now < 10'000);
            s.waiting = [&] { return s.serve(); };
            s.drive.doOrders();
            CHECK(s.frame(Served::named(0x0E, "X:A       .BAS")) == 0x15);
            CHECK(!s.disk[0].count("N       TXT"));
            s.handles.clear();
            s.seen = s.got.size();
            s.device->connected(true);
            s.hello();
        }
    }
    {   // The disk changes: open files are written first. COPY with one drive.
        Served s;
        s.request(usb::kServe, {0, 1});
        CHECK(s.frame(Served::named(0x03, "X:N       .TXT", {2, 2})) == 0);
        CHECK(s.request(usb::kServe, {0, 0}) == 0 && s.disk[0]["N       TXT"] == Bytes{0x1A});
        s.request(usb::kServe, {0, 1});
        s.disk[0]["A       BAS"] = pattern(700);
        CHECK(s.frame(Served::named(0x0D, "X:*       .BASY:*       .BAK")) == 0xFF);
        CHECK(s.request(usb::kServe, {0, 0}) == 0);
        s.disk[0].clear();   // the other folder
        CHECK(s.request(usb::kServe, {0, 1}) == 0);
        s.drive.link().received(0xFF);
        CHECK(s.next() == 0 && s.disk[0].size() == 1 && s.disk[0]["A       BAK"] == pattern(700));
        s.serve();
        CHECK(s.handles.empty());
        // With two at once.
        s.request(usb::kServe, {0, 0});
        s.request(usb::kDrives, {2});
        s.request(usb::kServe, {0, 1});
        s.request(usb::kServe, {1, 1});
        CHECK(s.frame(Served::named(0x0D, "X:A       .BAKY:B       .BAS")) == 0 && s.disk[1]["B       BAS"] == pattern(700));
    }
}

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
        CHECK(p.got[0].body == (Bytes{0, 1, 0, 6, 0, 1, 3, 1, 2, 3, 4, 5, 6, 7, 8}));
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
    {   // The cassette: each change once, to who asks for it, and one that is on already at once.
        Program p;
        const auto told = [&p] {
            for (int i = 0; i < 3; ++i) p.device->poll(0);
            Bytes out;
            for (const Message& m : p.got)
                if (m.type == usb::kCassette) {
                    CHECK(m.body.size() == 1);
                    out.push_back(m.body[0]);
                }
            p.got.clear();
            return out;
        };
        p.start(true);
        p.device->cassette(true);
        CHECK(told().empty());
        p.send(usb::kListen, 3, {3});
        CHECK(told() == Bytes{1});
        p.send(usb::kListen, 4, {3});   // the question after a silence
        CHECK(told().empty());
        p.space = 100;                  // no room: later
        p.device->cassette(false);
        CHECK(told().empty());
        p.space = 4096;
        CHECK(told() == Bytes{0});
        p.device->cassette(true);
        CHECK(told() == Bytes{1});
        p.send(usb::kHello, 5, {1});    // the next program starts afresh
        p.got.clear();
        CHECK(told().empty());
        p.send(usb::kListen, 6, {2});
        CHECK(told() == Bytes{1});
        CHECK(!p.device->listening());  // to the printer
    }
    testDrive();
    testLocalDisk();
    std::puts("ok");
}
