#pragma once
#include "hardware/gpio.h"
#include "pico/stdlib.h"
#include "port.hpp"

// The breadboard's pins (Specification §4.1) and the port's one round on them.

constexpr uint kAck = 12, kXin = 13, kBusy = 14, kXout = 18, kNibble = 19, kRelease = 28;
constexpr uint kDout = kNibble + 2;
constexpr std::uint32_t kNibbleMask = 0xFu << kNibble;
constexpr std::uint32_t kInputMask = kNibbleMask | 1u << kBusy | 1u << kXout;

inline void releaseNibble() {
    gpio_put(kRelease, true);
    gpio_set_dir_in_masked(kNibbleMask);
    busy_wait_us(5);
}

inline void driveNibble(unsigned nibble) {
    gpio_put_masked(kNibbleMask, nibble << kNibble);
    gpio_set_dir_out_masked(kNibbleMask);
    gpio_put(kRelease, false);
}

// Nothing driven high, the nibble released. `pullDown`: the inputs' internal
// pull-downs, only for a board whose 33k to ground may be missing.
inline void setUpPortPins(bool pullDown) {
    // The level comes before the direction, so that nothing is driven for a moment.
    gpio_init(kRelease);
    gpio_put(kRelease, true);
    gpio_set_dir(kRelease, GPIO_OUT);
    for (const uint pin : {kAck, kXin}) {
        gpio_init(pin);
        gpio_put(pin, false);
        gpio_set_dir(pin, GPIO_OUT);
    }
    // The breadboard's measuring wires go from DOUT's and XOUT's inputs to GP26 and GP27.
    // Their pull-downs, on after a reset, would load the dividers: the Sharp's 1 bits get lost.
    gpio_disable_pulls(26);
    gpio_disable_pulls(27);
    for (uint pin = 0; pin < 30; ++pin) {
        if (!(kInputMask >> pin & 1)) continue;
        gpio_init(pin);
        gpio_set_pulls(pin, false, pullDown);
        gpio_set_input_hysteresis_enabled(pin, true);
    }
}

// The inputs once they were the same for 2 µs.
inline std::uint32_t filteredInputs() {
    std::uint32_t seen = gpio_get_all() & kInputMask;
    std::uint32_t since = time_us_32();
    while (time_us_32() - since <= 2) {
        const std::uint32_t now = gpio_get_all() & kInputMask;
        if (now != seen) {
            seen = now;
            since = time_us_32();
        }
    }
    return seen;
}

// Gives the port the lines and puts its answer on the pins. The nibble is on
// the lines before ACK rises, and stays until ACK is low.
class PortPins {
public:
    void step(Port& port, std::uint32_t in) {
        // The GPIOs of the data lines are in the order of c1403::kIo1 to kDin.
        port.step(time_us_64(), {(in >> kBusy & 1) != 0, (in >> kXout & 1) != 0,
                                 static_cast<std::uint8_t>(in >> kNibble & 0xF)});
        const int nibble = port.sending() ? port.nibble() : -1;
        if (nibble >= 0 && nibble != driven_) {
            driveNibble(static_cast<unsigned>(nibble));
            busy_wait_us(2);
        }
        gpio_put(kAck, port.ack());
        if (nibble < 0 && driven_ >= 0) releaseNibble();
        driven_ = nibble;
    }

private:
    int driven_ = -1;   // the nibble on the data lines, or none
};
