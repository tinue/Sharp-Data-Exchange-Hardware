#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "Port11/Ce140fVolume.hpp"

// A small disk in memory, to try the drive with a Sharp before there is a
// connection to the computer. Its files are there again after every start.
class TestDisk final : public c1403::Ce140fVolume {
    using Bytes = std::vector<std::uint8_t>;
    using Error = c1403::VolumeError;
    struct File {
        std::string name;
        Bytes bytes;
        bool isProtected = false;
    };

public:
    static constexpr std::size_t kSize = 8192;   // LOAD needs about three times a file in RAM

    TestDisk() {
        add("DATA    TXT", "ABC\r\n123\r\n\x1A");
        add("HELLO   BAS", "10 PRINT \"HELLO FROM PICO\"\r\n20 PRINT 7*6\r\n\x1A");
    }

    std::vector<c1403::VolumeEntry> list(const std::string& pattern) override {
        std::vector<c1403::VolumeEntry> out;
        for (const File& f : files_)
            if (std::equal(f.name.begin(), f.name.end(), pattern.begin(), pattern.end(),
                           [](char c, char p) { return p == '?' || p == c; }))
                out.push_back({f.name, f.isProtected, f.bytes.size()});
        return out;
    }
    std::optional<Bytes> read(const std::string& name, Error& why) override {
        if (const File* f = at(name)) return f->bytes;
        why = Error::NotFound;
        return {};
    }
    Error write(const std::string& name, const Bytes& bytes) override {
        File* f = at(name);
        if (f && f->isProtected) return Error::Protected;
        if (bytes.size() > freeBytes() + (f ? f->bytes.size() : 0)) return Error::DiskFull;
        if (f) f->bytes = bytes;
        else insert({name, bytes});
        return Error::None;
    }
    Error remove(const std::string& name) override {
        const File* f = at(name);
        if (!f) return Error::NotFound;
        if (f->isProtected) return Error::Protected;
        files_.erase(files_.begin() + (f - files_.data()));
        return Error::None;
    }
    Error rename(const std::string& from, const std::string& to) override {
        if (!at(from)) return Error::NotFound;
        if (at(to)) return Error::Exists;
        if (at(from)->isProtected) return Error::Protected;
        File f = *at(from);
        remove(from);
        f.name = to;
        insert(std::move(f));
        return Error::None;
    }
    Error setProtected(const std::string& name, bool on) override {
        File* f = at(name);
        if (!f) return Error::NotFound;
        f->isProtected = on;
        return Error::None;
    }
    std::uint64_t freeBytes() override {
        std::size_t used = 0;
        for (const File& f : files_) used += f.bytes.size();
        return kSize - used;
    }
    Error format() override { return Error::Refused; }
    std::string where() const override { return "memory"; }

private:
    File* at(const std::string& name) {
        for (File& f : files_)
            if (f.name == name) return &f;
        return nullptr;
    }
    // Sorted by name, as list() must give them.
    void insert(File f) {
        files_.insert(std::find_if(files_.begin(), files_.end(), [&](const File& o) { return o.name > f.name; }), std::move(f));
    }
    void add(const char* name, std::string_view text) { insert({name, Bytes(text.begin(), text.end())}); }

    std::vector<File> files_;
};
