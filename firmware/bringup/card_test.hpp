#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "ff.h"
#include "sd_card.hpp"

// The test of the SD card: what card it is, its file system, and a file written, read back
// and compared at rising clocks. It touches no other file, and deletes its own.

namespace card_test {

constexpr const char* kName = "SHARP-INTERFACE-TEST.TMP";
constexpr UINT kPiece = 2048;
struct Round {
    std::uint32_t hertz, bytes;
};
constexpr Round kRounds[] = {{1'000'000, 64 * 1024}, {4'000'000, 256 * 1024}, {12'500'000, 1024 * 1024}};

inline const char* meaning(FRESULT r) {
    switch (r) {
    case FR_DISK_ERR: return "the card failed";
    case FR_NOT_READY: return "the card isn't ready";
    case FR_NO_FILESYSTEM: return "no FAT file system: format the card as FAT32 (MBR), not exFAT";
    case FR_DENIED: return "denied: the card or its root folder is full";
    default: return "FatFs error";
    }
}

inline bool ok(const char* what, FRESULT r) {
    if (r == FR_OK) return true;
    printf("  FAILED: %s: %s (%d)\n", what, meaning(r), r);
    if (sdCard.error()) printf("  the card: %s (%02X)\n", sdCard.error(), sdCard.answer());
    return false;
}

// Different in every block and every round.
inline void fill(std::uint8_t* to, std::uint32_t at, std::uint32_t seed) {
    std::uint32_t x = (at + 1) * 2654435761u ^ seed;
    for (UINT i = 0; i < kPiece; ++i) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        to[i] = static_cast<std::uint8_t>(x);
    }
}

// Not on the stack, which is small.
inline FATFS fs;
inline FIL file;
inline std::uint8_t expected[kPiece], got[kPiece];

inline unsigned rate(std::uint32_t bytes, std::uint64_t us) {
    return static_cast<unsigned>(bytes * 1'000'000ull / 1024 / std::max<std::uint64_t>(us, 1));
}

inline bool writeFile(const Round& r, std::uint32_t seed, std::uint64_t& us) {
    if (!ok("create the test file", f_open(&file, kName, FA_WRITE | FA_CREATE_ALWAYS))) return false;
    us = 0;
    for (std::uint32_t at = 0; at < r.bytes; at += kPiece) {
        fill(expected, at, seed);
        UINT n = 0;
        const std::uint64_t since = time_us_64();
        const FRESULT result = f_write(&file, expected, kPiece, &n);
        us += time_us_64() - since;
        if (!ok("write", result)) return false;
        if (n != kPiece) return printf("  FAILED: the card is full\n"), f_close(&file), false;
    }
    const std::uint64_t since = time_us_64();
    const FRESULT result = f_close(&file);
    us += time_us_64() - since;
    return ok("close the file", result);
}

inline bool readFile(const Round& r, std::uint32_t seed, std::uint64_t& us) {
    if (!ok("open the test file", f_open(&file, kName, FA_READ))) return false;
    if (f_size(&file) != r.bytes) return printf("  FAILED: the file has the wrong size\n"), f_close(&file), false;
    us = 0;
    for (std::uint32_t at = 0; at < r.bytes; at += kPiece) {
        fill(expected, at, seed);
        UINT n = 0;
        const std::uint64_t since = time_us_64();
        const FRESULT result = f_read(&file, got, kPiece, &n);
        us += time_us_64() - since;
        if (!ok("read", result)) return false;
        if (n != kPiece || std::memcmp(got, expected, kPiece)) {
            printf("  FAILED: different content between bytes %lu and %lu\n", static_cast<unsigned long>(at),
                   static_cast<unsigned long>(at + kPiece));
            f_close(&file);
            return false;
        }
    }
    return ok("close the file", f_close(&file));
}

inline bool round(const Round& r) {
    printf("  %5lu kHz, %4lu KB: ", static_cast<unsigned long>(sdCard.setClock(r.hertz) / 1000),
           static_cast<unsigned long>(r.bytes / 1024));
    const std::uint32_t seed = time_us_32();
    std::uint64_t wrote = 0, read = 0;
    if (!writeFile(r, seed, wrote)) return false;
    // Mounted afresh, so that nothing comes from memory.
    if (!ok("mount again", f_mount(&fs, "", 1)) || !readFile(r, seed, read)) return false;
    printf("same content. Written with %u KB/s, read with %u KB/s\n", rate(r.bytes, wrote), rate(r.bytes, read));
    return true;
}

inline bool showCard() {
    gpio_init(kSdDetect);
    gpio_pull_up(kSdDetect);
    sleep_ms(1);
    printf("SD card\n  card detect: %s\n", gpio_get(kSdDetect) ? "card in, or CD not wired" : "NO card, says CD");
    if (!sdCard.start()) {
        printf("  FAILED: %s (%02X)\n", sdCard.error(), sdCard.answer());
        return false;
    }
    const auto& id = sdCard.id();
    printf("  %s, %lu MB, maker %02X, name \"%.5s\"\n", sdCard.highCapacity() ? "SDHC/SDXC" : "SD",
           static_cast<unsigned long>(sdCard.blocks() / 2048), id[0], reinterpret_cast<const char*>(&id[3]));
    return true;
}

// What is on a card without a FAT file system: its partitions, and how the first one starts.
inline void showContent() {
    if (!sdCard.read(0, got)) return;
    if (got[510] != 0x55 || got[511] != 0xAA) {
        const bool empty = std::all_of(got, got + SdCard::kBlock, [&](std::uint8_t b) { return b == got[0]; });
        printf("  block 0: no boot signature%s\n", empty ? ", all bytes the same: the card looks empty" : "");
        return;
    }
    printf("  block 0 starts %02X %02X %02X \"%.8s\"\n", got[0], got[1], got[2], reinterpret_cast<const char*>(got + 3));
    std::uint32_t first = 0;
    for (int i = 0; i < 4; ++i) {
        const std::uint8_t* p = got + 446 + 16 * i;
        const auto number = [](const std::uint8_t* b) { return b[0] | b[1] << 8 | b[2] << 16 | static_cast<std::uint32_t>(b[3]) << 24; };
        if (!p[4]) continue;
        printf("  partition %d: type %02X, from block %lu, %lu MB\n", i + 1, p[4], static_cast<unsigned long>(number(p + 8)),
               static_cast<unsigned long>(number(p + 12) / 2048));
        if (!first) first = number(p + 8);
    }
    if (first && first < sdCard.blocks() && sdCard.read(first, got))
        printf("  the first one starts %02X %02X %02X \"%.8s\"\n", got[0], got[1], got[2], reinterpret_cast<const char*>(got + 3));
}

inline bool showFileSystem() {
    const FRESULT mounted = f_mount(&fs, "", 1);
    if (!ok("mount", mounted)) {
        if (mounted == FR_NO_FILESYSTEM) showContent();
        return false;
    }
    DWORD clusters = 0;
    FATFS* same = nullptr;
    // At the slow clock this can take seconds, if the card doesn't keep the number.
    if (!ok("count the free space", f_getfree("", &clusters, &same))) return false;
    printf("  %s, %lu MB free, clusters of %u KB\n",
           fs.fs_type == FS_FAT32 ? "FAT32" : fs.fs_type == FS_FAT16 ? "FAT16" : "FAT12",
           static_cast<unsigned long>(static_cast<std::uint64_t>(clusters) * fs.csize / 2048), fs.csize / 2);
    return true;
}

inline void run() {
    if (!showCard()) return;
    bool good = showFileSystem();
    if (good) {
        for (const Round& r : kRounds)
            if (!(good = round(r))) break;
        // Also after a failure, at the slowest clock.
        sdCard.setClock(kRounds[0].hertz);
        const FRESULT r = f_unlink(kName);
        if (r != FR_NO_FILE && !ok("delete the test file", r)) good = false;
        printf("  slowest write of a block: %lu ms\n", static_cast<unsigned long>(sdCard.slowestWrite() / 1000));
    }
    f_mount(nullptr, "", 0);
    printf("%s\n", good ? "SD card PASSED" : "SD card FAILED");
}

} // namespace card_test
