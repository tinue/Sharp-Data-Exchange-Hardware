#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Port11/Ce140fVolume.hpp"
#include "ff.h"

// A FAT card's root folder as a disk, for when no program serves one. It holds files as the Sharp saves them, as a host drive of sde does. Nothing here knows
// the card itself: card_volume_test.cpp runs it on a disk in memory.

class CardVolume final : public c1403::Ce140fVolume {
    using Error = c1403::VolumeError;

public:
    static constexpr std::size_t kMaxListed = 255;         // the Sharp counts in one byte
    static constexpr std::uint32_t kMostFree = 0xFFFFFF;   // and has three for DSKF

    // Each open file takes 600 bytes, and a COPY of all files to Y: opens them all at once.
    static constexpr std::size_t kMaxOpen = 16;

    // Mounts the card that is in now. Files that are open on one before it fail from then on.
    CardVolume() : mounted_(f_mount(&fileSystem(), "", 1) == FR_OK) {}

    bool formatted() override { return mounted_; }

    std::vector<c1403::VolumeEntry> list(const std::string& pattern, Error& why) override {
        std::vector<c1403::VolumeEntry> out;
        DIR folder;
        FRESULT r = f_opendir(&folder, "");
        for (FILINFO info; r == FR_OK && (r = f_readdir(&folder, &info)) == FR_OK && info.fname[0];) {
            const std::string name = info.fattrib & (AM_DIR | AM_HID | AM_SYS) ? "" : shortName(info.fname);
            if (name.empty() || !std::equal(pattern.begin(), pattern.end(), name.begin(), name.end(),
                                            [](char p, char c) { return p == '?' || p == c; }))
                continue;
            // Sorted, and never more in memory than the Sharp can show.
            const auto at = std::lower_bound(out.begin(), out.end(), name, [](const auto& e, const std::string& n) { return e.name < n; });
            out.insert(at, {name, (info.fattrib & AM_RDO) != 0, info.fsize});
            if (out.size() > kMaxListed) out.pop_back();
        }
        f_closedir(&folder);
        why = errorOf(r);
        if (why != Error::None) out.clear();
        return out;
    }

    std::unique_ptr<c1403::VolumeReader> open(const std::string& name, Error& why) override {
        FILINFO info;
        if ((why = find(name, info)) != Error::None) return nullptr;
        if (readers_->size() >= kMaxOpen) {
            why = Error::Io;
            return nullptr;
        }
        auto reader = std::make_unique<Reader>(readers_, name, (info.fattrib & AM_RDO) != 0);
        why = reader->open(pathOf(name));
        if (why != Error::None) return nullptr;
        return reader;
    }

    std::unique_ptr<c1403::VolumeWriter> create(const std::string& name, c1403::NewFile, std::uint32_t keep, Error& why) override {
        why = writable(name);
        if (why == Error::NotFound && !keep) why = Error::None;
        if (why != Error::None) return nullptr;
        auto writer = std::make_unique<Writer>(readers_, name);
        why = writer->open(pathOf(name), keep);
        if (why != Error::None) return nullptr;
        return writer;
    }

    Error remove(const std::string& name) override {
        const Error e = writable(name);
        return e != Error::None ? e : errorOf(f_unlink(pathOf(name).c_str()));
    }
    Error rename(const std::string& from, const std::string& to) override {
        if (const Error e = writable(from); e != Error::None || from == to) return e;
        const std::string path = pathOf(to);
        return path.empty() ? Error::BadName : errorOf(f_rename(pathOf(from).c_str(), path.c_str()));
    }
    Error setProtected(const std::string& name, bool on) override {
        FILINFO info;
        const Error e = find(name, info);
        return e != Error::None ? e : errorOf(f_chmod(pathOf(name).c_str(), on ? AM_RDO : 0, AM_RDO));
    }
    std::uint64_t freeBytes() override {
        // Counted only if the card has kept the number: else it could take longer than the Sharp waits.
        const FATFS& fs = fileSystem();
        if (fs.free_clst > fs.n_fatent - 2) return kMostFree;
        return std::min<std::uint64_t>(static_cast<std::uint64_t>(fs.free_clst) * fs.csize * FF_MAX_SS, kMostFree);
    }
    Error format() override { return Error::Refused; }
    std::string where() const override { return "card"; }

private:
    // A file open for reading. It stays as it is when a new one takes its name: the old one
    // then has a name of its own until the last reader is done.
    struct Open {
        FIL file{};
        std::string name;    // empty: it has been replaced
        std::string aside;   // and is called this now
    };
    using Readers = std::shared_ptr<std::list<Open>>;

    class Reader final : public c1403::VolumeReader {
    public:
        Reader(Readers readers, const std::string& name, bool isProtected)
            : readers_(std::move(readers)), protected_(isProtected) {
            readers_->emplace_front();
            open_ = readers_->begin();
            open_->name = name;
        }
        ~Reader() override {
            const bool sameCard = isOpen_ && f_close(&open_->file) == FR_OK;
            const std::string aside = open_->aside;
            readers_->erase(open_);
            if (sameCard && !aside.empty() && std::none_of(readers_->begin(), readers_->end(), [&](const Open& o) { return o.aside == aside; }))
                f_unlink(aside.c_str());
        }
        Error open(const std::string& path) {
            const FRESULT r = f_open(&open_->file, path.c_str(), FA_READ);
            isOpen_ = r == FR_OK;
            return errorOf(r);
        }
        std::uint32_t size() const override { return static_cast<std::uint32_t>(f_size(&open_->file)); }
        bool isProtected() const override { return protected_; }
        Error read(std::uint32_t at, std::uint8_t* to, std::size_t n) override {
            UINT got = 0;
            FRESULT r = f_lseek(&open_->file, at);
            if (r == FR_OK) r = f_read(&open_->file, to, static_cast<UINT>(n), &got);
            return r != FR_OK ? errorOf(r) : got == n ? Error::None : Error::Io;
        }

    private:
        Readers readers_;
        std::list<Open>::iterator open_;
        bool protected_, isOpen_ = false;
    };

    // Writes to a file with a name the Sharp doesn't see. Commit gives it its name.
    class Writer final : public c1403::VolumeWriter {
    public:
        Writer(Readers readers, std::string name) : readers_(std::move(readers)), name_(std::move(name)) {}
        ~Writer() override {
            if (isOpen_ && f_close(&file_) == FR_OK) f_unlink(temporary_.c_str());
        }
        Error open(const std::string& old, std::uint32_t keep) {
            temporary_ = freeName();
            const FRESULT r = f_open(&file_, temporary_.c_str(), FA_WRITE | FA_CREATE_NEW);
            isOpen_ = r == FR_OK;
            if (r != FR_OK) return errorOf(r);
            return keep ? copy(old, keep) : Error::None;
        }
        std::uint32_t size() const override { return static_cast<std::uint32_t>(f_size(&file_)); }
        Error write(const std::uint8_t* bytes, std::size_t n) override {
            UINT wrote = 0;
            const FRESULT r = f_write(&file_, bytes, static_cast<UINT>(n), &wrote);
            return r != FR_OK ? errorOf(r) : wrote == n ? Error::None : Error::DiskFull;
        }
        Error commit() override {
            isOpen_ = false;
            if (const FRESULT r = f_close(&file_); r != FR_OK) return errorOf(r);
            const Error e = giveWay();
            if (e != Error::None) {
                f_unlink(temporary_.c_str());
                return e;
            }
            // Should this fail, the file is still there under its temporary name.
            return errorOf(f_rename(temporary_.c_str(), pathOf(name_).c_str()));
        }

    private:
        // The old file of that name.
        Error giveWay() {
            const std::string path = pathOf(name_);
            FILINFO info;
            const FRESULT found = f_stat(path.c_str(), &info);
            if (found == FR_NO_FILE) return Error::None;
            if (found != FR_OK) return errorOf(found);
            if (info.fattrib & AM_RDO) return Error::Protected;
            const auto reads = [&](const Open& o) { return o.name == name_; };
            if (std::none_of(readers_->begin(), readers_->end(), reads)) return errorOf(f_unlink(path.c_str()));
            const std::string aside = freeName();
            if (const FRESULT r = f_rename(path.c_str(), aside.c_str()); r != FR_OK) return errorOf(r);
            for (Open& o : *readers_)
                if (reads(o)) {
                    o.name.clear();
                    o.aside = aside;
                }
            return Error::None;
        }
        Error copy(const std::string& from, std::uint32_t n) {
            const auto old = std::make_unique<FIL>();
            FRESULT r = f_open(old.get(), from.c_str(), FA_READ);
            if (r != FR_OK) return errorOf(r);
            std::vector<std::uint8_t> piece;
            Error e = Error::None;
            for (; n && e == Error::None; n -= static_cast<std::uint32_t>(piece.size())) {
                piece.resize(std::min<std::uint32_t>(n, 512));
                UINT got = 0;
                r = f_read(old.get(), piece.data(), static_cast<UINT>(piece.size()), &got);
                e = r != FR_OK ? errorOf(r) : got != piece.size() ? Error::Io : write(piece.data(), piece.size());
            }
            f_close(old.get());
            return e;
        }

        Readers readers_;
        std::string name_, temporary_;
        FIL file_{};
        bool isOpen_ = false;
    };

    static FATFS& fileSystem() {
        static FATFS fs;
        return fs;
    }

    static bool fits(char c) { return c > ' ' && c < 0x7F && !std::strchr("\"*./:<>?\\|", c); }
    // "NAME.EXT" to the 11 characters; empty: the Sharp can't have such a name.
    static std::string shortName(const std::string& file) {
        const std::size_t dot = std::min(file.rfind('.'), file.size());
        const std::string base = file.substr(0, dot), ext = dot < file.size() ? file.substr(dot + 1) : "";
        if (base.empty() || base.size() > 8 || ext.size() > 3 || !std::all_of(base.begin(), base.end(), fits)
            || !std::all_of(ext.begin(), ext.end(), fits))
            return {};
        std::string out = base + std::string(8 - base.size(), ' ') + ext + std::string(3 - ext.size(), ' ');
        for (char& c : out)
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        return out;
    }
    // And back; empty: the card can't have such a name.
    static std::string pathOf(const std::string& name) {
        const auto field = [&](std::size_t at, std::size_t n) {
            const std::string f = name.substr(at, n);
            return f.substr(0, f.find_last_not_of(' ') + 1);
        };
        const std::string base = field(0, 8), ext = field(8, 3);
        const std::string path = ext.empty() ? base : base + "." + ext;
        return shortName(path) == name ? path : std::string();
    }
    // Too long for the Sharp. One that is there is left from a loss of power, and may hold a file.
    static std::string freeName() {
        for (unsigned i = 1;; ++i) {
            char name[40];
            std::snprintf(name, sizeof name, "sharp-interface-%u.tmp", i);
            FILINFO info;
            if (f_stat(name, &info) != FR_OK) return name;
        }
    }

    static Error find(const std::string& name, FILINFO& info) {
        const std::string path = pathOf(name);
        if (path.empty()) return Error::BadName;
        const Error e = errorOf(f_stat(path.c_str(), &info));
        return e == Error::None && info.fattrib & AM_DIR ? Error::NotFound : e;
    }
    static Error writable(const std::string& name) {
        FILINFO info;
        const Error e = find(name, info);
        return e == Error::None && info.fattrib & AM_RDO ? Error::Protected : e;
    }

    static Error errorOf(FRESULT r) {
        switch (r) {
        case FR_OK: return Error::None;
        case FR_NO_FILE: case FR_NO_PATH: return Error::NotFound;
        case FR_EXIST: return Error::Exists;
        case FR_INVALID_NAME: return Error::BadName;
        case FR_DENIED: return Error::DiskFull;   // the protected ones are found before
        case FR_WRITE_PROTECTED: return Error::WriteProtected;
        case FR_NO_FILESYSTEM: return Error::NotFormatted;
        default: return Error::Io;
        }
    }

    bool mounted_;
    Readers readers_ = std::make_shared<std::list<Open>>();
};
