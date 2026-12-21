#pragma once
#include <cstdint>

// The cassette's sound (Specification §7), without any hardware: samples from
// the computer become edges on XIN, edges on XOUT samples for the computer. The
// port's core changes and watches the lines, USB's core has the samples.
// tape_test.cpp runs it on the computer.

namespace tape {

constexpr unsigned kRate = 48000;
constexpr std::int32_t kOn = 32768 / 20;         // 5 % of full scale: above it high, below -5 % low
constexpr std::int32_t kLoud = 16384;            // what is recorded: ±50 %
// µs without an edge: no tone, for half a wave has at most 250. Below the 1 ms from which
// XOUT high is a select, for the Sharp repeats XIN there.
constexpr std::uint64_t kQuiet = 800;
constexpr std::uint64_t kPlayDelay = 10'000;     // µs from a sample's arrival to its edge
constexpr std::uint64_t kRecordDelay = 5'000;    // µs from an edge to its sample

struct Edge {
    std::uint64_t time;   // µs
    bool high;
};

// When the samples of a stream are due. The computer sends or takes them at its own rate,
// in packets that are handled up to some ms late: the time follows them slowly.
// Times are in 1/256 µs.
class Clock {
public:
    static constexpr std::int64_t samples(std::int64_t n) { return n * (1'000'000 * 256 / 1000) / (kRate / 1000); }

    // The time of the first of `n` samples handled at `now` (µs).
    std::int64_t next(std::uint64_t now, unsigned n) {
        const std::int64_t at = static_cast<std::int64_t>(now) * 256;
        std::int64_t late = at - next_;
        if (!running_ || late > kLost || late < -kLost) {
            next_ = at;
            late = 0;
            running_ = true;
        }
        const std::int64_t start = next_ + late / 256;
        next_ = start + samples(n);
        return start;
    }

private:
    static constexpr std::int64_t kLost = 5'000 * 256;   // further off: it starts again
    bool running_ = false;
    std::int64_t next_ = 0;
};

// CLOAD on USB's core: samples to edges.
class Player {
public:
    // `edge` takes each Edge.
    template <class Sink>
    void play(const std::int16_t* samples, unsigned n, std::uint64_t now, Sink&& edge) {
        const std::int64_t start = clock_.next(now, n) + static_cast<std::int64_t>(kPlayDelay) * 256;
        for (unsigned i = 0; i < n; ++i) {
            const std::int32_t s = samples[i];
            if ((s > 0) != (before_ > 0)) {   // where the line between the two samples is zero
                const std::int64_t part = Clock::samples(1) * before_ / (before_ - s);
                zero_ = start + Clock::samples(static_cast<std::int64_t>(i) - 1) + part;
            }
            before_ = s;
            if (high_ ? s < -kOn : s > kOn) {
                high_ = !high_;
                edge(Edge{static_cast<std::uint64_t>(zero_ + 128) / 256, high_});
            }
        }
    }

private:
    Clock clock_;
    bool high_ = false;
    std::int32_t before_ = 0;
    std::int64_t zero_ = 0;
};

// CLOAD on the port's core: XIN's level. Call it all the time.
class Xin {
public:
    // `on`: the cassette is; else the edges are dropped. `next(edge)` fetches one, false: there is none.
    template <class Source>
    bool step(std::uint64_t now, bool on, Source&& next) {
        if (!waiting_) waiting_ = next(edge_);
        if (waiting_ && (!on || now >= edge_.time)) {
            waiting_ = false;
            high_ = edge_.high;
            changed_ = now;
        }
        if (!on || now - changed_ >= kQuiet) high_ = false;
        return high_;
    }

private:
    bool waiting_ = false, high_ = false;
    Edge edge_{};
    std::uint64_t changed_ = 0;
};

// CSAVE on USB's core: edges to samples. A sample is the share of its time that XOUT was high.
class Recorder {
public:
    // `next(edge)` as for Xin.
    template <class Source>
    void record(std::int16_t* samples, unsigned n, std::uint64_t now, Source&& next) {
        const std::int64_t start = clock_.next(now, n) - static_cast<std::int64_t>(kRecordDelay) * 256;
        std::int64_t at = start;
        for (unsigned i = 0; i < n; ++i) {
            const std::int64_t from = at, to = start + Clock::samples(i + 1);
            std::int64_t sum = 0;
            while (at < to) {
                if (!waiting_) waiting_ = next(edge_);
                const std::int64_t edge = waiting_ ? static_cast<std::int64_t>(edge_.time) * 256 : to;
                if (edge <= at) {
                    waiting_ = false;
                    high_ = edge_.high;
                    quiet_ = edge + static_cast<std::int64_t>(kQuiet) * 256;
                    continue;
                }
                const std::int64_t end = edge < to ? edge : to;
                const std::int64_t heard = (end < quiet_ ? end : quiet_) - at;
                if (heard > 0) sum += high_ ? heard : -heard;
                at = end;
            }
            samples[i] = static_cast<std::int16_t>(static_cast<std::int32_t>(sum) * kLoud / static_cast<std::int32_t>(to - from));
        }
    }

private:
    Clock clock_;
    bool waiting_ = false, high_ = false;
    Edge edge_{};
    std::int64_t quiet_ = 0;   // from then on there is no tone
};

// The LED: lit by the 4 kHz tone (the leader and 1 bits), dark at 2 kHz (0 bits) and without a tone.
// A bit takes 2 ms, too short to see: so each change lasts a while, dark longer than lit.
class Lamp {
public:
    static constexpr std::uint64_t kDark = 50'000, kLit = 25'000;   // µs, at least

    // Call it all the time, with the line's level.
    bool step(std::uint64_t now, bool high) {
        if (high && !was_) {
            const bool fast = now - rose_ < kBetween;
            rose_ = now;
            if (fast != lit_ && now - changed_ >= (lit_ ? kLit : kDark)) change(now);
        }
        was_ = high;
        if (lit_ && now - rose_ >= kQuiet) change(now);
        return lit_;
    }

private:
    static constexpr std::uint64_t kBetween = 375;   // µs: a wave has 250 at 4 kHz, 500 at 2 kHz

    void change(std::uint64_t now) {
        lit_ = !lit_;
        changed_ = now;
    }

    bool was_ = false, lit_ = false;
    std::uint64_t rose_ = 0, changed_ = 0;
};

} // namespace tape
