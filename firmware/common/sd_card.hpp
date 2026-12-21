#pragma once
#include <array>
#include <cstdint>

#include "pico/stdlib.h"

// An SD card on SPI (hardware/Wiring.md, "Not used now"), block by block. Commands and data
// carry their checksums both ways, so a bad wire shows as an error and not as bad data.
// Include sd_card.cpp in the build, with FatFs from the SDK's TinyUSB: it is FatFs's disk 0.

constexpr uint kSdClock = 2, kSdToCard = 3, kSdFromCard = 4, kSdSelect = 5, kSdDetect = 8;

class SdCard {
public:
    static constexpr std::uint32_t kBlock = 512;

    // The pins, and a card's start at 400 kHz. False: error().
    bool start();
    // The clock from now on; returns the one that is possible.
    std::uint32_t setClock(std::uint32_t hertz);
    bool read(std::uint32_t block, std::uint8_t* to);
    bool write(std::uint32_t block, const std::uint8_t* from);

    // Whether the card that was started is still in: a new one, or this one after it was out, isn't.
    bool stillIn();

    bool started() const { return started_; }
    std::uint32_t blocks() const { return blocks_; }
    // SDHC or SDXC: addressed in blocks.
    bool highCapacity() const { return highCapacity_; }
    const std::array<std::uint8_t, 16>& id() const { return id_; }
    // The first thing that went wrong since start(), or null; `answer`: the card's byte with it.
    const char* error() const { return error_; }
    std::uint8_t answer() const { return answer_; }
    // The longest a card took over a write, µs.
    std::uint32_t slowestWrite() const { return slowestWrite_; }

private:
    bool fail(const char* what, std::uint8_t answer);
    std::uint8_t command(std::uint8_t number, std::uint32_t argument);
    std::uint8_t appCommand(std::uint8_t number, std::uint32_t argument);
    bool receive(std::uint8_t* to, std::size_t size);
    bool startCard();
    bool readRegister(std::uint8_t number, std::array<std::uint8_t, 16>& to);
    std::uint32_t address(std::uint32_t block) const { return highCapacity_ ? block : block * kBlock; }

    bool started_ = false, highCapacity_ = false;
    std::uint32_t blocks_ = 0, slowestWrite_ = 0;
    std::array<std::uint8_t, 16> id_{};
    const char* error_ = nullptr;
    std::uint8_t answer_ = 0;
};

extern SdCard sdCard;
