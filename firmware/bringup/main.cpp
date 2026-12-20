// Bring-up of the breadboard: set and read every line by hand, find which
// output reaches which input, and take the Sharp's device select, printer bytes and disk commands, with a
// small test disk in memory.
// Commands come over USB serial, or the UART on GP0 and GP1.

#include <cctype>
#include <cstdio>
#include <initializer_list>

#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pico/util/queue.h"

#include "port.hpp"

namespace {

// Specification §4.1
constexpr uint kAck = 12, kXin = 13, kBusy = 14, kXout = 18, kNibble = 19, kRelease = 28;
constexpr uint kDout = kNibble + 2;
constexpr std::uint32_t kNibbleMask = 0xFu << kNibble;
constexpr std::uint32_t kInputMask = kNibbleMask | 1u << kBusy | 1u << kXout;

struct Line {
    uint gpio;
    const char* name;
    int pin; // J1
};
constexpr Line kInputs[] = {{kBusy, "BUSY", 4},        {kXout, "XOUT", 7},    {kNibble, "IO1", 11},
                            {kNibble + 1, "IO2", 10}, {kDout, "DOUT", 5}, {kNibble + 3, "DIN", 8}};

// A change of the lines while the select monitor runs.
struct Edge {
    std::uint32_t time;
    std::uint32_t lines; // the inputs, and ACK as we drive it
    std::uint16_t dout, xout; // ADC counts
};

queue_t events;
queue_t edges;
volatile bool tracing = false;
volatile std::uint32_t lostEdges = 0;
volatile bool monitorWanted = false;
volatile bool monitorRuns = false;
volatile std::uint32_t lostEvents = 0;
volatile std::uint32_t slowest = 0; // µs from reading the lines to setting ACK
bool driving = false;
std::uint32_t pulled = kInputMask; // inputs whose internal pull-down is on

void release() {
    gpio_put(kRelease, true);
    gpio_set_dir_in_masked(kNibbleMask);
    driving = false;
    busy_wait_us(5);
}

void drive(unsigned nibble) {
    gpio_put_masked(kNibbleMask, nibble << kNibble);
    gpio_set_dir_out_masked(kNibbleMask);
    gpio_put(kRelease, false);
    driving = true;
}

// Only for measuring: GP26 wired to DOUT's input (GP21), GP27 to XOUT's (GP18).
// Their diode to 3.3 V is harmless there, behind the 47k.
std::uint16_t analog(uint channel) {
    adc_select_input(channel);
    return adc_read();
}

unsigned millivolts(std::uint16_t counts) { return counts * 3300u / 4095u; }

void setUpPins() {
    adc_init();
    adc_gpio_init(26);
    adc_gpio_init(27);
    // The level comes before the direction, so that nothing is driven for a moment.
    gpio_init(kRelease);
    gpio_put(kRelease, true);
    gpio_set_dir(kRelease, GPIO_OUT);
    for (const uint pin : {kAck, kXin}) {
        gpio_init(pin);
        gpio_put(pin, false);
        gpio_set_dir(pin, GPIO_OUT);
    }
    for (const Line& line : kInputs) {
        gpio_init(line.gpio);
        // On until findResistors() has found the one that replaces it.
        gpio_pull_down(line.gpio);
        gpio_set_input_hysteresis_enabled(line.gpio, true);
    }
}

// The internal pull-downs must be off (§3), but only where the 33k to ground is
// fitted. Without one, an input charged to 3.3 V stays high once nothing pulls.
void findResistors() {
    for (const Line& line : kInputs) {
        gpio_pull_up(line.gpio);
        sleep_us(200);
        gpio_disable_pulls(line.gpio);
        sleep_us(200);
        if (gpio_get(line.gpio)) {
            gpio_pull_down(line.gpio);
            pulled |= 1u << line.gpio;
        } else {
            pulled &= ~(1u << line.gpio);
        }
    }
}

void showResistors() {
    if (!pulled) {
        printf("33k to ground: found on all six inputs\n");
        return;
    }
    printf("33k to ground: MISSING (or the line is high) on");
    for (const Line& line : kInputs)
        if (pulled >> line.gpio & 1) printf(" %s", line.name);
    printf("\n");
}

// The inputs once they were the same for 2 µs.
std::uint32_t filteredInputs() {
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

void send(const Event& e) {
    if (!queue_try_add(&events, &e)) lostEvents = lostEvents + 1;
}

// Core 1: nothing but the port, so USB can't delay it.
void portCore() {
    for (;;) {
        while (!monitorWanted) tight_loop_contents();
        monitorRuns = true;
        Port port(send);
        bool ack = false;
        int driven = -1; // the nibble on the data lines, or none
        std::uint32_t linesWere = 0, recorded = 0;
        while (monitorWanted) {
            const std::uint32_t in = filteredInputs();
            const std::uint32_t now = time_us_32();
            const std::uint32_t lines = in | static_cast<std::uint32_t>(ack) << kAck;
            // Every change, and the voltages: each millisecond while XOUT is high, else
            // 20 times a second while another line is.
            const std::uint32_t pause = in >> kXout & 1 ? 1000 : 50000;
            if (tracing && (lines != linesWere || (in && now - recorded >= pause))) {
                recorded = now;
                const Edge e{now, lines, analog(0), analog(1)};
                if (!queue_try_add(&edges, &e)) lostEdges = lostEdges + 1;
            }
            linesWere = lines;
            // The GPIOs of the data lines are in the order of c1403::kIo1 to kDin.
            port.step(time_us_64(), {(in >> kBusy & 1) != 0, (in >> kXout & 1) != 0,
                                     static_cast<std::uint8_t>(in >> kNibble & 0xF)});
            // The nibble is on the lines before ACK rises, and stays until ACK is low.
            const int nibble = port.sending() ? port.nibble() : -1;
            if (nibble >= 0 && nibble != driven) {
                drive(static_cast<unsigned>(nibble));
                busy_wait_us(2);
            }
            ack = port.ack();
            gpio_put(kAck, ack);
            if (nibble < 0 && driven >= 0) release();
            driven = nibble;
            if (const std::uint32_t took = time_us_32() - now; took > slowest) slowest = took;
        }
        gpio_put(kAck, false);
        release();
        monitorRuns = false;
    }
}

void monitor(bool on) {
    if (on) {
        release();
        gpio_put(kXin, false);
    }
    monitorWanted = on;
    while (monitorRuns != on) tight_loop_contents();
}

const char* meaning(std::uint8_t code) {
    switch (code) {
    case 0x41: return "disk frame";
    case 0x45: return "disk, close all";
    case 0x0F: return "printer present?";
    case 0x20: return "printer bytes follow";
    case 0x10: return "cassette on";
    case 0x00: return "cassette off";
    default: return "unknown";
    }
}

void print(const SelectResult& r) {
    const unsigned ms = r.micros / 1000;
    const char* dout = r.doutAtStart ? "high" : "low";
    if (r.complete) {
        printf("select %02X  %s  (%u ms, DOUT %s at the start)\n", r.code, meaning(r.code), ms, dout);
    } else {
        printf("select ABORTED after %u bits%s  (%u ms, DOUT %s at the start)\n", r.bits,
               r.busyStuck ? ", BUSY still high" : "", ms, dout);
        if (r.bits == 0) printf("  The Sharp sent no bit: it probably didn't see ACK go high.\n");
    }
}

// A line as the Sharp sent it: the 0 comes as F0 and the O as 30.
void print(std::uint8_t byte) {
    static std::uint8_t line[64];
    static unsigned length = 0;
    if (byte == 0x0E || byte == 0x0F) {
        printf("printer code %02X\n", byte);
        return;
    }
    if (byte != 0x0D) line[length++] = byte;
    if (byte != 0x0D && length < sizeof line) return;
    unsigned shown = length;
    while (shown && line[shown - 1] == ' ') --shown;
    printf("printer |");
    for (unsigned i = 0; i < length; ++i) {
        const std::uint8_t c = line[i];
        putchar(c == 0xF0 ? '0' : c == 0x30 ? 'O' : c >= 0x20 && c < 0x7F ? c : '.');
    }
    printf("|  %u codes:", length);
    for (unsigned i = 0; i < shown; ++i) printf(" %02X", line[i]);
    printf("%s\n", byte == 0x0D ? "" : "  (no 0D yet)");
    length = 0;
}

// The bytes of a disk frame, a new line whenever the direction changes.
void printDisk(const Event& e, bool newLine) {
    if (newLine) printf(e.kind == Event::Kind::DiskByte ? "disk, from the Sharp:" : "disk, to the Sharp:  ");
    printf(" %02X", e.value);
}

void print(const Edge& e) {
    static std::uint32_t lines = 0, start = 0, last = 0;
    const std::uint32_t changed = e.lines ^ lines;
    if (changed & e.lines & 1u << kXout) start = last = e.time;
    printf("%8lu us (+%6lu)  DOUT %4u mV  XOUT %4u mV", static_cast<unsigned long>(e.time - start),
           static_cast<unsigned long>(e.time - last), millivolts(e.dout), millivolts(e.xout));
    for (const Line& line : kInputs)
        if (changed >> line.gpio & 1) printf("  %s %s", line.name, e.lines >> line.gpio & 1 ? "HIGH" : "low");
    if (changed >> kAck & 1) printf("  (ACK %s)", e.lines >> kAck & 1 ? "HIGH" : "low");
    printf("\n");
    lines = e.lines;
    last = e.time;
}

void status() {
    const std::uint32_t in = gpio_get_all();
    printf("in: ");
    for (const Line& line : kInputs) {
        const bool own = driving && (kNibbleMask >> line.gpio & 1);
        printf(" %s=%d%s", line.name, static_cast<int>(in >> line.gpio & 1), own ? "(driven)" : "");
    }
    if (!monitorRuns)
        printf("\nanalog: GP26 (DOUT) %u mV, GP27 (XOUT) %u mV", millivolts(analog(0)), millivolts(analog(1)));
    printf("\nout: ACK=%d XIN=%d, data lines %s, select monitor %s\n", gpio_get_out_level(kAck),
           gpio_get_out_level(kXin), driving ? "driven" : "released", monitorRuns ? "on" : "off");
    if (monitorRuns) printf("slowest answer: %lu us, and 2 to 3 us for the filter\n", static_cast<unsigned long>(slowest));
}

// The inputs that follow an output: high with it and low without it.
void showFollowers(const char* name, int pin, std::uint32_t low, std::uint32_t high, std::uint32_t mask) {
    printf("  %-4s (pin %2d) ->", name, pin);
    bool any = false;
    for (const Line& line : kInputs) {
        const std::uint32_t bit = 1u << line.gpio;
        if (!(mask & bit) || !(high & bit) || (low & bit)) continue;
        printf(" %s (pin %d)", line.name, line.pin);
        any = true;
    }
    printf("%s\n", any ? "" : " nothing");
}

void test() {
    release();
    gpio_put(kAck, false);
    gpio_put(kXin, false);
    sleep_ms(2);
    const std::uint32_t rest = gpio_get_all() & kInputMask;
    printf("At rest, nothing driven high:");
    for (const Line& line : kInputs)
        if (rest >> line.gpio & 1) printf(" %s is HIGH", line.name);
    printf("%s\n", rest ? "" : " all inputs low, as they should be");

    printf("Each output alone, and the inputs that follow it:\n");
    for (const uint out : {kAck, kXin}) {
        gpio_put(out, true);
        sleep_ms(2);
        const std::uint32_t high = gpio_get_all();
        gpio_put(out, false);
        sleep_ms(2);
        showFollowers(out == kAck ? "ACK" : "XIN", out == kAck ? 9 : 6, gpio_get_all(), high, kInputMask);
    }
    for (unsigned i = 0; i < 4; ++i) {
        // The data lines can't be read while they are driven: only BUSY and XOUT.
        drive(1u << i);
        sleep_ms(2);
        const std::uint32_t high = gpio_get_all();
        drive(0);
        sleep_ms(2);
        const std::uint32_t low = gpio_get_all();
        showFollowers(kInputs[2 + i].name, kInputs[2 + i].pin, low, high, 1u << kBusy | 1u << kXout);
    }
    release();
}

void help() {
    printf("\nSharp 11-pin port, bring-up\n"
           "  s      show all lines\n"
           "  a / A  ACK low / high\n"
           "  x / X  XIN low / high\n"
           "  d0..dF drive the data lines: bit 0 IO1, 1 IO2, 2 DOUT, 3 DIN\n"
           "  r      release the data lines\n"
           "  t      test: which output reaches which input. NOT with a Sharp connected\n"
           "  m      select monitor and printer on / off: for the Sharp\n"
           "  e      with the select monitor: show every edge, on / off\n"
           "  p      look again for the 33k of each input. With the Sharp unplugged\n"
           "  ?      this help\n");
}

void command(int c) {
    if (c == '?') return help();
    if (c == 's') return status();
    if (c == 'm') {
        monitor(!monitorRuns);
        printf("select monitor %s\n", monitorRuns ? "on" : "off");
        return;
    }
    if (c == 'e') {
        tracing = !tracing;
        printf("edges %s\n", tracing ? "on" : "off");
        return;
    }
    if (c == 'p') {
        if (monitorRuns || driving) {
            printf("first turn the select monitor off (m) and release the data lines (r)\n");
            return;
        }
        findResistors();
        return showResistors();
    }
    const bool known = c == 'd' || c == 'a' || c == 'A' || c == 'x' || c == 'X' || c == 'r' || c == 't';
    if (!known) {
        if (!isspace(c)) printf("unknown command, ? for help\n");
        return;
    }
    if (monitorRuns) {
        printf("the select monitor is on; m turns it off\n");
        return;
    }
    if (c == 't') return test();
    if (c == 'a' || c == 'A') gpio_put(kAck, c == 'A');
    else if (c == 'x' || c == 'X') gpio_put(kXin, c == 'X');
    else if (c == 'r') release();
    else {
        const int digit = getchar_timeout_us(5000000);
        if (digit < 0 || !isxdigit(digit)) {
            printf("d needs a hex digit, for example d5\n");
            return;
        }
        drive(static_cast<unsigned>(isdigit(digit) ? digit - '0' : toupper(digit) - 'A' + 10));
    }
    sleep_ms(1);
    status();
}

} // namespace

int main() {
    setUpPins();
    findResistors();
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    stdio_init_all();
    queue_init(&events, sizeof(Event), 1024);
    queue_init(&edges, sizeof(Edge), 2048);
    // The default of 2 KB is little for the drive's commands.
    static std::uint32_t stack[2048];
    multicore_launch_core1_with_stack(portCore, stack, sizeof stack);

    bool connected = false, inDisk = false;
    Event::Kind before = Event::Kind::Select;
    std::uint32_t lostShown = 0, lostEdgesShown = 0;
    for (;;) {
        // Slow blinking: the firmware runs. Fast: the select monitor is on.
        gpio_put(PICO_DEFAULT_LED_PIN, time_us_32() / (monitorRuns ? 100000 : 500000) & 1);
        const bool now = stdio_usb_connected();
        if (now && !connected) {
            help();
            showResistors();
        }
        connected = now;
        Edge e;
        while (queue_try_remove(&edges, &e)) print(e);
        if (lostEdgesShown != lostEdges) {
            lostEdgesShown = lostEdges;
            printf("%lu edges not shown\n", static_cast<unsigned long>(lostEdgesShown));
        }
        Event event;
        while (queue_try_remove(&events, &event)) {
            const bool disk = event.kind == Event::Kind::DiskByte || event.kind == Event::Kind::DiskAnswer;
            const bool newLine = event.kind != before;
            if (inDisk && newLine) printf("\n");
            if (disk) printDisk(event, newLine);
            else if (event.kind == Event::Kind::DiskError)
                printf("disk error %02X: %s\n", event.value, c1403::Ce140fDrive::meaning(event.value));
            else if (event.kind == Event::Kind::Select) print(event.select);
            else if (event.kind == Event::Kind::PrinterByte) print(event.value);
            else printf("printer byte LOST after %u bits: a new select began\n", event.value);
            inDisk = disk;
            before = event.kind;
        }
        if (lostShown != lostEvents) {
            lostShown = lostEvents;
            printf("%lu selects or bytes not shown\n", static_cast<unsigned long>(lostShown));
        }
        const int c = getchar_timeout_us(1000);
        if (c >= 0) command(c);
    }
}
