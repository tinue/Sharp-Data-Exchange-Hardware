// The port for rom_test.py, as a library: lines in, ACK out, and what was printed.
#include <vector>

#include "test_disk.hpp"

static std::vector<Event> events;
static PortWithDisk all{[](const Event& e) { events.push_back(e); }, [](const PortWithDisk::Shown&) {}};
static c1403::Port11Lines held;
static std::uint64_t now = 0;

extern "C" {
// Time goes on to `until` (µs) with the lines as they were, then they change.
void lines(std::uint64_t until, int busy, int xout, int data) {
    for (; now < until; ++now) all.port.step(now, held);
    held = {busy != 0, xout != 0, static_cast<std::uint8_t>(data)};
    all.port.step(now, held);
}
int ack() { return all.port.ack(); }
int cassette() { return all.port.cassetteOn(); }
// The next event: its kind << 8 | its value, or -1.
int event() {
    if (events.empty()) return -1;
    const Event e = events.front();
    events.erase(events.begin());
    return static_cast<int>(e.kind) << 8 | e.value;
}
}
