#include "sd_card.hpp"

#include "hardware/spi.h"

#include "ff.h"
#include "diskio.h"

SdCard sdCard;

namespace {

constexpr std::uint8_t kIdle = 0x01, kIllegal = 0x04, kNoAnswer = 0xFF, kDataToken = 0xFE;
constexpr std::uint32_t kReadMs = 200, kWriteMs = 1000, kStartMs = 2000;

std::uint8_t exchange(std::uint8_t out = 0xFF) {
    std::uint8_t in;
    spi_write_read_blocking(spi0, &out, &in, 1);
    return in;
}

void select() {
    gpio_put(kSdSelect, false);
    exchange();
}

// The card lets go of its line only with a clock after the select ends.
void deselect() {
    gpio_put(kSdSelect, true);
    exchange();
}

struct Selected {
    Selected() { select(); }
    ~Selected() { deselect(); }
};

// Until the card isn't busy any more.
bool ready(std::uint32_t ms) {
    const absolute_time_t end = make_timeout_time_ms(ms);
    do {
        if (exchange() == 0xFF) return true;
    } while (!time_reached(end));
    return false;
}

std::uint8_t crc7(const std::uint8_t* data, std::size_t size) {
    std::uint8_t crc = 0;
    for (; size; --size) {
        crc ^= *data++;
        for (int i = 0; i < 8; ++i) crc = static_cast<std::uint8_t>(crc & 0x80 ? crc << 1 ^ 0x12 : crc << 1);
    }
    return crc | 1;   // with the end bit
}

// CRC-16/XMODEM.
std::uint16_t crc16(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0;
    for (; size; --size) {
        std::uint32_t x = (crc >> 8 ^ *data++) & 0xFF;
        x ^= x >> 4;
        crc = (crc << 8 ^ x << 12 ^ x << 5 ^ x) & 0xFFFF;
    }
    return static_cast<std::uint16_t>(crc);
}

} // namespace

bool SdCard::fail(const char* what, std::uint8_t answer) {
    if (!error_) {
        error_ = what;
        answer_ = answer;
    }
    return false;
}

// Its first answer byte; bit 7 is set if there was none. The card is selected.
std::uint8_t SdCard::command(std::uint8_t number, std::uint32_t argument) {
    if (number && !ready(kWriteMs)) return kNoAnswer;
    std::uint8_t frame[6] = {static_cast<std::uint8_t>(0x40 | number), static_cast<std::uint8_t>(argument >> 24),
                             static_cast<std::uint8_t>(argument >> 16), static_cast<std::uint8_t>(argument >> 8),
                             static_cast<std::uint8_t>(argument)};
    frame[5] = crc7(frame, 5);
    spi_write_blocking(spi0, frame, sizeof frame);
    std::uint8_t r = kNoAnswer;
    for (int i = 0; i < 10 && r & 0x80; ++i) r = exchange();
    return r;
}

std::uint8_t SdCard::appCommand(std::uint8_t number, std::uint32_t argument) {
    const std::uint8_t r = command(55, 0);
    return r & ~kIdle ? r : command(number, argument);
}

// A block of data after a command.
bool SdCard::receive(std::uint8_t* to, std::size_t size) {
    const absolute_time_t end = make_timeout_time_ms(kReadMs);
    std::uint8_t token;
    do token = exchange();
    while (token == 0xFF && !time_reached(end));
    if (token != kDataToken) return fail("no data came", token);
    spi_read_blocking(spi0, 0xFF, to, size);
    const std::uint8_t high = exchange(), low = exchange();
    if (crc16(to, size) != (high << 8 | low)) return fail("wrong checksum of data read", low);
    return true;
}

bool SdCard::readRegister(std::uint8_t number, std::array<std::uint8_t, 16>& to) {
    if (const std::uint8_t r = command(number, 0)) return fail("a register can't be read", r);
    return receive(to.data(), to.size());
}

bool SdCard::start() {
    started_ = highCapacity_ = false;
    blocks_ = slowestWrite_ = 0;
    error_ = nullptr;
    gpio_init(kSdSelect);
    gpio_put(kSdSelect, true);
    gpio_set_dir(kSdSelect, GPIO_OUT);
    spi_init(spi0, 400'000);
    for (const uint pin : {kSdClock, kSdToCard, kSdFromCard}) gpio_set_function(pin, GPIO_FUNC_SPI);
    // High when nobody answers, so that this doesn't look like an answer.
    gpio_pull_up(kSdFromCard);
    sleep_ms(2);
    for (int i = 0; i < 10; ++i) exchange();   // it wants 74 clocks, not selected
    const Selected selected;
    return started_ = startCard();
}

bool SdCard::startCard() {
    std::uint8_t r = kNoAnswer;
    for (int i = 0; i < 10 && r != kIdle; ++i) {
        r = command(0, 0);
        if (r != kIdle) {
            deselect();
            sleep_ms(10);
            select();
        }
    }
    if (r != kIdle) return fail(r == kNoAnswer ? "no answer: no card, or CLK, DI, DO or CS is wrong" : "wrong answer to the reset", r);

    // The cards before version 2 don't know this one.
    bool version2 = false;
    r = command(8, 0x1AA);
    if (!(r & kIllegal)) {
        std::uint8_t echo[4];
        for (std::uint8_t& b : echo) b = exchange();
        if (r != kIdle || (echo[2] & 0x0F) != 1 || echo[3] != 0xAA) return fail("wrong answer to the voltage check", echo[3]);
        version2 = true;
    }
    const absolute_time_t end = make_timeout_time_ms(kStartMs);
    while ((r = appCommand(41, version2 ? 1u << 30 : 0)) == kIdle && !time_reached(end)) sleep_ms(5);
    if (r) return fail("it doesn't get ready", r);
    if ((r = command(59, 1))) return fail("it refuses to check checksums", r);
    if ((r = command(58, 0))) return fail("its voltage register can't be read", r);
    highCapacity_ = (exchange() & 0x40) != 0;
    for (int i = 0; i < 3; ++i) exchange();
    if (!highCapacity_ && (r = command(16, kBlock))) return fail("it refuses blocks of 512 bytes", r);

    std::array<std::uint8_t, 16> csd;
    if (!readRegister(9, csd) || !readRegister(10, id_)) return false;
    if (csd[0] >> 6 == 1) {
        blocks_ = (((csd[7] & 0x3Fu) << 16 | csd[8] << 8 | csd[9]) + 1) << 10;
    } else {
        const std::uint32_t size = (csd[6] & 3u) << 10 | csd[7] << 2 | csd[8] >> 6;
        const std::uint32_t shift = ((csd[9] & 3u) << 1 | csd[10] >> 7) + 2 + (csd[5] & 0xFu) - 9;
        blocks_ = (size + 1) << shift;
    }
    return true;
}

bool SdCard::stillIn() {
    if (!started_) return false;
    const Selected selected;
    const std::uint8_t first = command(13, 0);
    exchange();   // the second byte tells of an earlier error, not of another card
    return started_ = first == 0;
}

std::uint32_t SdCard::setClock(std::uint32_t hertz) { return spi_set_baudrate(spi0, hertz); }

bool SdCard::read(std::uint32_t block, std::uint8_t* to) {
    if (!started_) return false;
    const Selected selected;
    if (const std::uint8_t r = command(17, address(block))) return fail("it refuses to read", r);
    return receive(to, kBlock);
}

bool SdCard::write(std::uint32_t block, const std::uint8_t* from) {
    if (!started_) return false;
    const Selected selected;
    if (const std::uint8_t r = command(24, address(block))) return fail("it refuses to write", r);
    exchange();
    exchange(kDataToken);
    spi_write_blocking(spi0, from, kBlock);
    const std::uint16_t crc = crc16(from, kBlock);
    exchange(static_cast<std::uint8_t>(crc >> 8));
    exchange(static_cast<std::uint8_t>(crc));
    const std::uint8_t r = exchange() & 0x1F;
    if (r != 0x05) return fail(r == 0x0B ? "wrong checksum of data written" : "it didn't take the data", r);
    const std::uint32_t since = time_us_32();
    if (!ready(kWriteMs)) return fail("a write doesn't end", 0);
    if (const std::uint32_t took = time_us_32() - since; took > slowestWrite_) slowestWrite_ = took;
    // Whether it is really written: two bytes.
    const std::uint8_t first = command(13, 0), second = exchange();
    if (first || second) return fail("a write failed", first ? first : second);
    return true;
}

// What FatFs asks for. A card is started by its user, not by a mount.
extern "C" {

DSTATUS disk_status(BYTE drive) { return drive == 0 && sdCard.started() ? 0 : STA_NOINIT; }
DSTATUS disk_initialize(BYTE drive) { return disk_status(drive); }

DRESULT disk_read(BYTE drive, BYTE* to, LBA_t block, UINT count) {
    if (disk_status(drive)) return RES_NOTRDY;
    for (; count; --count, ++block, to += SdCard::kBlock)
        if (!sdCard.read(block, to)) return RES_ERROR;
    return RES_OK;
}

DRESULT disk_write(BYTE drive, const BYTE* from, LBA_t block, UINT count) {
    if (disk_status(drive)) return RES_NOTRDY;
    for (; count; --count, ++block, from += SdCard::kBlock)
        if (!sdCard.write(block, from)) return RES_ERROR;
    return RES_OK;
}

DRESULT disk_ioctl(BYTE drive, BYTE what, void*) {
    if (disk_status(drive)) return RES_NOTRDY;
    return what == CTRL_SYNC ? RES_OK : RES_PARERR;   // write() waits until it is written
}

} // extern "C"
