// The cassette's sound without hardware. With two arguments, a 48 kHz mono 16 bit WAV file
// goes the whole way: samples to XIN, XIN to XOUT as the Sharp repeats it, XOUT to samples,
// and the second file is written, for sde to read.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "tape.hpp"

#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace tape;
using Samples = std::vector<std::int16_t>;

// The two cores and a computer whose clock is `ppm` faster and whose packets are handled up to
// `jitter` µs late. The port's core comes round every 4 to 9 µs.
struct Device {
    double ppm = 0;
    unsigned jitter = 0;
    bool on = true;
    std::vector<Edge> xin;   // as they were on the line

    Samples run(const Samples& in, std::size_t extraMs = 20) {
        Player player;
        Xin line;
        Recorder recorder;
        std::deque<Edge> toXin, fromXout;
        const auto from = [](std::deque<Edge>& q) {
            return [&q](Edge& e) {
                if (q.empty()) return false;
                e = q.front();
                q.pop_front();
                return true;
            };
        };
        Samples out;
        std::uint64_t now = 1'000'000;
        bool was = false;
        const std::size_t packets = in.size() / 48 + extraMs;
        for (std::size_t p = 0; p < packets; ++p) {
            const double frame = 1'000'000 + static_cast<double>(p) * 1000 / (1 + ppm / 1e6);
            const auto handled = static_cast<std::uint64_t>(frame) + (jitter ? static_cast<unsigned>(std::rand()) % jitter : 0);
            for (; now < handled; now += 4 + static_cast<unsigned>(std::rand()) % 6) {
                const bool high = line.step(now, on, from(toXin));
                if (high == was) continue;
                was = high;
                xin.push_back({now, high});
                fromXout.push_back({now, high});
                CHECK(fromXout.size() < 256);
            }
            std::int16_t packet[48] = {};
            if ((p + 1) * 48 <= in.size()) std::copy_n(in.begin() + static_cast<long>(p * 48), 48, packet);
            player.play(packet, 48, handled, [&](const Edge& e) { toXin.push_back(e); });
            CHECK(toXin.size() < 256);
            recorder.record(packet, 48, handled, from(fromXout));
            out.insert(out.end(), packet, packet + 48);
        }
        return out;
    }
};

static Samples tone(double hz, double amplitude, std::size_t n) {
    Samples out(n);
    for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<std::int16_t>(amplitude * 32767 * std::sin(2 * M_PI * hz * (static_cast<double>(i) + 0.3) / kRate));
    return out;
}

// The half waves on XIN once the clock has settled: the furthest from what they should be, µs.
static double worst(const std::vector<Edge>& edges, double half) {
    double most = 0;
    for (std::size_t i = edges.size() / 2; i + 2 < edges.size(); ++i)
        most = std::max(most, std::abs(static_cast<double>(edges[i + 1].time - edges[i].time) - half));
    return most;
}

static void test() {
    for (const double hz : {2000.0, 4000.0}) {
        for (const double ppm : {-300.0, 0.0, 300.0}) {
            Device d;
            d.ppm = ppm;
            d.jitter = 900;
            const Samples out = d.run(tone(hz, 0.5, 48000));
            CHECK(std::abs(static_cast<double>(d.xin.size()) - 2 * hz) <= 4);
            CHECK(worst(d.xin, 500'000 / hz) <= 15);
            // Recorded: as many waves, at half the full scale.
            std::size_t rises = 0;
            for (std::size_t i = 1; i < out.size(); ++i) rises += out[i - 1] <= 0 && out[i] > 0;
            CHECK(std::abs(static_cast<double>(rises) - hz) <= 4);
            CHECK(*std::max_element(out.begin(), out.end()) == kLoud && *std::min_element(out.begin(), out.end()) == -kLoud);
            CHECK(out.front() == 0 && out.back() == 0);
        }
    }
    {   // Too quiet, or the cassette is off: XIN doesn't move.
        Device d;
        d.run(tone(2000, 0.04, 4800));
        CHECK(d.xin.empty());
        d.on = false;
        d.run(tone(2000, 0.9, 4800));
        CHECK(d.xin.empty());
    }
    {   // A level that stays: XIN is low again before it could be a select.
        Device d;
        d.run(Samples(4800, 20000));
        CHECK(d.xin.size() == 2 && d.xin[0].high && d.xin[1].time - d.xin[0].time < 900);
    }
    {   // The LED, also with the Sharp's repeat 60 µs later: lit in the leader, dark in silence, and
        // in data it blinks slowly enough to see.
        for (const unsigned repeat : {0u, 60u}) {
            Lamp lamp;
            std::uint64_t now = 1'000'000;
            std::vector<Edge> changes;
            const auto tone = [&](unsigned wave, unsigned micros) {
                for (const std::uint64_t start = now; now < start + micros; now += 5) {
                    const std::uint64_t t = now - start;
                    const bool high = wave && (t % wave < wave / 2 || (t >= repeat && (t - repeat) % wave < wave / 2));
                    const bool lit = lamp.step(now, high);
                    if (lit != (!changes.empty() && changes.back().high)) changes.push_back({now, lit});
                }
            };
            tone(250, 500'000);
            CHECK(changes.size() == 1 && changes[0].high && changes[0].time < 1'001'000);
            const std::uint64_t data = now;
            for (int i = 0; i < 400; ++i) {   // a start bit, four bits, a stop bit
                tone(500, 2000);
                for (int bit = 0; bit < 4; ++bit) tone(std::rand() % 2 ? 250 : 500, 2000);
                tone(250, 2000);
            }
            const double seconds = static_cast<double>(now - data) / 1e6;
            const double blinks = static_cast<double>(changes.size()) / 2 / seconds;
            CHECK(blinks > 8 && blinks < 13.4);
            for (std::size_t i = 1; i + 1 < changes.size(); ++i)
                CHECK(changes[i + 1].time - changes[i].time >= (changes[i].high ? Lamp::kLit : Lamp::kDark));
            tone(250, 100'000);
            CHECK(changes.back().high);
            tone(0, 100'000);
            CHECK(!changes.back().high);
            if (!repeat) std::printf("LED: %.1f blinks/s in data\n", blinks);
        }
    }
    {   // A level's share: high for a quarter of a sample's time.
        Recorder r;
        std::deque<Edge> q = {{995'000 + 1000, true}, {995'000 + 1125, false}};
        std::int16_t s[96];
        r.record(s, 96, 1'000'000, [&](Edge& e) {
            if (q.empty()) return false;
            e = q.front();
            q.pop_front();
            return true;
        });
        CHECK(s[47] == 0 && s[48] == kLoud && s[53] == kLoud && s[54] == -kLoud && s[91] == -kLoud && s[95] == 0);
    }
}

static int convert(const char* from, const char* to) {
    std::ifstream in(from, std::ios::binary);
    std::string wav((std::istreambuf_iterator<char>(in)), {});
    const std::size_t data = wav.find("data");
    if (data == std::string::npos) return 1;
    std::uint32_t size;
    std::memcpy(&size, &wav[data + 4], 4);
    Samples s(std::min<std::size_t>(size, wav.size() - data - 8) / 2);
    std::memcpy(s.data(), &wav[data + 8], s.size() * 2);
    Device d;
    d.ppm = 100;
    d.jitter = 900;
    const Samples out = d.run(s);
    size = static_cast<std::uint32_t>(out.size() * 2);
    const std::uint32_t riff = static_cast<std::uint32_t>(data) + size;
    std::memcpy(&wav[4], &riff, 4);
    std::memcpy(&wav[data + 4], &size, 4);
    std::ofstream file(to, std::ios::binary);
    file.write(wav.data(), static_cast<long>(data + 8));
    file.write(reinterpret_cast<const char*>(out.data()), static_cast<long>(size));
    return file ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 3) return convert(argv[1], argv[2]);
    test();
    std::puts("ok");
}
