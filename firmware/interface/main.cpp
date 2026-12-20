// The interface's firmware (Specification): so far the printer, to sde over USB.
// Core 1 runs the port to the Sharp and nothing else. Core 0 runs USB. Between
// them are only the events, and one flag that lets the Sharp wait.
// The log goes to the UART on GP0 (the debug probe shows it).

#include <algorithm>
#include <cstdio>

#include "pico/bootrom.h"
#include "pico/multicore.h"
#include "pico/stdio_uart.h"
#include "pico/unique_id.h"
#include "pico/util/queue.h"
#include "tusb.h"

#include "board.hpp"
#include "interface.hpp"

namespace {

queue_t events;
volatile std::uint32_t lostEvents = 0;
volatile bool printerFull = false;

void send(const Event& e) {
    if (!queue_try_add(&events, &e)) lostEvents = lostEvents + 1;
}

void portCore() {
    static Port port(send);   // without a disk: the drive answers "no disk"
    PortPins pins;
    for (;;) {
        if (printerFull) port.holdPrinter(time_us_64() + 10'000);
        pins.step(port, filteredInputs());
    }
}

struct Serial final : Interface::Out {
    std::size_t room() override { return tud_cdc_write_available(); }
    void write(const std::uint8_t* data, std::size_t size) override {
        tud_cdc_write(data, static_cast<std::uint32_t>(size));
        tud_cdc_write_flush();
    }
};

void log(const Event& e) {
    if (e.kind == Event::Kind::Select && !e.select.complete)
        printf("select aborted after %u bits, %lu us\n", e.select.bits, static_cast<unsigned long>(e.select.micros));
    else if (e.kind == Event::Kind::Select) printf("select %02X\n", e.select.code);
    else if (e.kind == Event::Kind::LostBits) printf("printer byte lost after %u bits\n", e.value);
    else if (e.kind == Event::Kind::DiskError) printf("disk: %s\n", c1403::Ce140fDrive::meaning(e.value));
}

std::array<std::uint8_t, 8> serialNumber() {
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    std::array<std::uint8_t, 8> out;
    std::copy(id.id, id.id + 8, out.begin());
    return out;
}

[[noreturn]] void startUpdate() {
    // The answer goes out first.
    for (const std::uint32_t since = time_us_32(); time_us_32() - since < 100'000;) tud_task();
    multicore_reset_core1();
    gpio_put(kAck, false);
    releaseNibble();
    reset_usb_boot(0, 0);
    for (;;) tight_loop_contents();
}

} // namespace

int main() {
    setUpPortPins(false);
    stdio_uart_init();
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    queue_init(&events, sizeof(Event), 1024);
    static Serial serial;
    static Interface interface(serial, serialNumber());
    tusb_init();
    static std::uint32_t stack[2048];
    multicore_launch_core1_with_stack(portCore, stack, sizeof stack);

    printf("interface firmware %u.%u.%u\n", Interface::kFirmware[0], Interface::kFirmware[1], Interface::kFirmware[2]);
    std::uint32_t lostShown = 0;
    for (;;) {
        tud_task();
        interface.connected(tud_cdc_connected());
        while (interface.ready() && tud_cdc_available()) interface.received(static_cast<std::uint8_t>(tud_cdc_read_char()));
        Event e;
        while (queue_try_remove(&events, &e)) {
            if (e.kind == Event::Kind::PrinterByte) interface.printed(e.value, time_us_64());
            else log(e);
        }
        printerFull = interface.full();
        interface.poll(time_us_64());
        if (lostShown != lostEvents) {
            lostShown = lostEvents;
            printf("%lu events lost\n", static_cast<unsigned long>(lostShown));
        }
        // On: a program listens. A short blink every two seconds: the firmware runs.
        gpio_put(PICO_DEFAULT_LED_PIN, interface.listening() || time_us_32() % 2'000'000 < 50'000);
        if (interface.updateWanted()) startUpdate();
    }
}
