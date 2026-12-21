// The interface's firmware (Specification): the printer, to sde over USB, the disk drive, with files from
// sde or from an SD card, and the cassette as a USB sound card. Core 1 runs the port to the Sharp and nothing else.
// Core 0 runs USB and the drive's commands, which wait for sde's answers. Between them are
// what the port tells, the drive's answers, and one flag that lets the Sharp wait.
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
#include "card_volume.hpp"
#include "drive.hpp"
#include "interface.hpp"
#include "sd_card.hpp"
#include "sound_card.hpp"

namespace {

// From the port: an event, or what the drive's wire has for the drive.
struct Told {
    enum class Kind : std::uint8_t { Event, Selected, Received, Drained } kind;
    std::uint8_t value;
    std::uint32_t turn;   // Port::turn() then
    Event event;
};
// To the port: bytes for the Sharp, unless it has begun something new since.
struct Bytes {
    std::uint32_t turn;
    std::uint8_t size;
    std::uint8_t bytes[27];
};
constexpr unsigned kToldSize = 512;
queue_t told, answers;
volatile std::uint32_t lost = 0;
volatile std::uint32_t turnNow = 0;
volatile bool printerFull = false;
volatile bool cassetteNow = false;

void tell(const Told& t) {
    if (!queue_try_add(&told, &t)) lost = lost + 1;
}

struct WireEnd final : c1403::Ce140fWire::Link {
    Port port{[](const Event& e) { tell({Told::Kind::Event, 0, 0, e}); }, *this};
    void selected(std::uint8_t code) override { tell({Told::Kind::Selected, code, port.turn(), {}}); }
    void received(std::uint8_t byte) override { tell({Told::Kind::Received, byte, port.turn(), {}}); }
    void drained() override { tell({Told::Kind::Drained, 0, port.turn(), {}}); }
};

void portCore() {
    static WireEnd end;
    Port& port = end.port;
    PortPins pins;
    for (;;) {
        // Also while core 0 waits for sde: what is printed then stays in the queue.
        if (printerFull || queue_get_level_unsafe(&told) > kToldSize / 2) port.holdPrinter(time_us_64() + 10'000);
        if (Bytes b; queue_try_remove(&answers, &b) && b.turn == port.turn()) port.answer({b.bytes, b.bytes + b.size});
        const std::uint32_t in = filteredInputs();
        pins.step(port, in);
        const bool cassette = SOUND_LOOP || port.cassetteOn();
        gpio_put(kXin, stepSoundCard(time_us_64(), in >> kXout & 1, cassette));
        cassetteNow = cassette;
        turnNow = port.turn();
    }
}

struct Serial final : Interface::Out {
    Interface* interface = nullptr;
    Drive* drive = nullptr;
    // The turn of the Sharp's command under way, which a later turn ends.
    bool forSharp = false;
    std::uint32_t turn = 0;

    std::size_t room() override { return tud_cdc_write_available(); }
    void write(const std::uint8_t* data, std::size_t size) override {
        tud_cdc_write(data, static_cast<std::uint32_t>(size));
        tud_cdc_write_flush();
    }
    std::uint64_t now() override { return time_us_64(); }
    bool wait() override {
        run();
        return !forSharp || static_cast<std::int32_t>(turnNow - turn) <= 0;
    }
    // USB, once.
    void run() {
        tud_task();
        interface->connected(tud_cdc_connected());
        while (interface->ready() && tud_cdc_available()) interface->received(static_cast<std::uint8_t>(tud_cdc_read_char()));
        printerFull = interface->full();
        interface->cassette(cassetteNow);
        interface->poll(time_us_64());
        showLamp();
    }
    // While the cassette is on, the LED shows the tape's tone.
    // With a disk the LED is the busy lamp of a CE-140F. Without one it is on while a program
    // listens, and else blinks shortly every two seconds: the firmware runs.
    void showLamp() {
        if (cassetteNow) return gpio_put(PICO_DEFAULT_LED_PIN, tapeLamp());
        const bool idle = !drive->hasDisk() && (interface->listening() || time_us_32() % 2'000'000 < 50'000);
        gpio_put(PICO_DEFAULT_LED_PIN, drive->motorOn(time_us_64()) || idle);
    }
};

// What the drive has for the Sharp goes to the port in parts.
void answerSharp(std::uint32_t turn, const std::vector<std::uint8_t>& bytes) {
    for (std::size_t at = 0; at < bytes.size();) {
        Bytes b{turn, static_cast<std::uint8_t>(std::min(sizeof b.bytes, bytes.size() - at)), {}};
        std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(at), b.size, b.bytes);
        queue_add_blocking(&answers, &b);
        at += b.size;
    }
}

// The SD card.
struct Card final : LocalDisk {
    static constexpr std::uint32_t kClock = 4'000'000;   // the breadboard's wires did 12.5 MHz
    bool cardIn = false;

    bool changed() override { return cardIn ? !sdCard.stillIn() : start(); }
    std::unique_ptr<c1403::Ce140fVolume> disk() override {
        cardIn = sdCard.stillIn() || start();   // it may have changed while a program served
        if (!cardIn) {
            printf("no card: %s\n", sdCard.error());
            return nullptr;
        }
        auto card = std::make_unique<CardVolume>();
        printf("card, %lu MB%s\n", static_cast<unsigned long>(sdCard.blocks() / 2048), card->formatted() ? "" : ": no FAT file system");
        return card;
    }

private:
    static bool start() {
        if (!sdCard.start()) return false;
        sdCard.setClock(kClock);
        return true;
    }
};

void log(const Event& e) {
    if (e.kind == Event::Kind::Select && !e.select.complete)
        printf("select aborted after %u bits, %lu us\n", e.select.bits, static_cast<unsigned long>(e.select.micros));
    else if (e.kind == Event::Kind::Select) printf("select %02X\n", e.select.code);
    else if (e.kind == Event::Kind::Sel) printf("SEL1=%d SEL2=%d\n", (e.value & SelWire::kSel1) != 0, (e.value & SelWire::kSel2) != 0);
    else if (e.kind == Event::Kind::LostBits) printf("printer byte lost after %u bits\n", e.value);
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

// Instead of the library's own, which brings 40 KB of code to print a type's name.
namespace __gnu_cxx {
void __verbose_terminate_handler() { panic("terminated"); }
}

int main() {
    setUpPortPins(false);
    stdio_uart_init();
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    queue_init(&told, sizeof(Told), kToldSize);
    queue_init(&answers, sizeof(Bytes), 64);
    setUpSoundCard();
    static Serial serial;
    static Interface interface(serial, serialNumber());
    serial.interface = &interface;
    static Card card;
    static Drive drive(
        interface, [](const std::vector<std::uint8_t>& bytes) { answerSharp(serial.turn, bytes); },
        [](const std::string& line, std::uint8_t) { printf("%s\n", line.c_str()); }, &card);
    serial.drive = &drive;
    tusb_init();
    static std::uint32_t stack[2048];
    multicore_launch_core1_with_stack(portCore, stack, sizeof stack);

    printf("interface firmware %u.%u.%u\n", Interface::kFirmware[0], Interface::kFirmware[1], Interface::kFirmware[2]);
    std::uint32_t lostShown = 0, lostEdgesShown = 0;
    for (;;) {
        serial.run();
        drive.doOrders();
        for (Told t; queue_try_remove(&told, &t);) {
            serial.turn = t.turn;
            // Select 45, power-off: the files are closed whatever the Sharp does next.
            serial.forSharp = t.kind != Told::Kind::Selected;
            if (t.kind == Told::Kind::Selected) {
                if (t.value == c1403::Ce140fWire::kSelectDisk) drive.checkLocalDisk();
                drive.link().selected(t.value);
            }
            else if (t.kind == Told::Kind::Received) drive.link().received(t.value);
            else if (t.kind == Told::Kind::Drained) drive.link().drained();
            else if (t.event.kind == Event::Kind::PrinterByte) interface.printed(t.event.value, time_us_64());
            else log(t.event);
            serial.forSharp = false;
        }
        if (lostShown != lost) {
            lostShown = lost;
            printf("%lu events lost\n", static_cast<unsigned long>(lostShown));
        }
        if (lostEdgesShown != lostEdges()) {
            lostEdgesShown = lostEdges();
            printf("%lu edges of the tape lost\n", static_cast<unsigned long>(lostEdgesShown));
        }
        if (interface.updateWanted()) startUpdate();
    }
}
