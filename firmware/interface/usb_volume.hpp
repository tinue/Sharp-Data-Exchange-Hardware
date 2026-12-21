#pragma once
#include <algorithm>
#include <cstring>

#include "Port11/Ce140fDrive.hpp"
#include "Port11/Ce140fVolume.hpp"
#include "interface.hpp"

// What the program serves as a disk (Specification §6.4). Every call is a
// request to it, so each takes a moment, and fails when the program is gone.

class UsbVolume final : public c1403::Ce140fVolume {
    using Error = c1403::VolumeError;

public:
    static constexpr std::size_t kMaxListed = 255;   // the Sharp counts in one byte

    UsbVolume(Interface& program, std::uint8_t drive) : at_{&program, program.session()}, drive_(drive) {}

    std::vector<c1403::VolumeEntry> list(const std::string& pattern, Error& why) override {
        std::vector<c1403::VolumeEntry> out;
        for (unsigned first = 0, total = 1; first < total && out.size() < kMaxListed;) {
            Body body;
            body.byte(drive_).number(first, 2);
            const Interface::Answer a = at_.ask(usb::kList, body);
            if (a.status != usb::kOk || a.size < 2) {
                why = errorOf(a.status);
                return {};
            }
            total = number(a.data, 2);
            const std::size_t count = (a.size - 2) / kEntry;
            if (!count) break;
            for (std::size_t i = 0; i < count && out.size() < kMaxListed; ++i) {
                const char* name = reinterpret_cast<const char*>(a.data + 2 + i * kEntry);
                if (std::equal(pattern.begin(), pattern.end(), name, name + kName,
                               [](char p, char c) { return p == '?' || p == c; }))
                    out.push_back({std::string(name, kName), (name[kName] & 1) != 0, 0});
            }
            first += static_cast<unsigned>(count);
        }
        return out;
    }
    std::unique_ptr<c1403::VolumeReader> open(const std::string& name, Error& why) override {
        File file(at_);
        Body body;
        body.number(file.handle, 2).byte(drive_).name(name);
        const Interface::Answer a = at_.ask(usb::kOpen, body);
        if (a.status != usb::kOk || a.size != 5) {
            why = errorOf(a.status);
            return nullptr;
        }
        return std::make_unique<Reader>(std::move(file), number(a.data, 4), (a.data[4] & 1) != 0);
    }
    std::unique_ptr<c1403::VolumeWriter> create(const std::string& name, c1403::NewFile kind, std::uint32_t keep,
                                                Error& why) override {
        File file(at_);
        Body body;
        body.number(file.handle, 2).byte(drive_).name(name).byte(kind == c1403::NewFile::Data).number(keep, 4);
        why = errorOf(at_.ask(usb::kCreate, body).status);
        if (why != Error::None) return nullptr;
        return std::make_unique<Writer>(std::move(file), keep);
    }
    Error remove(const std::string& name) override {
        Body body;
        return errorOf(at_.ask(usb::kDelete, body.byte(drive_).name(name)).status);
    }
    Error rename(const std::string& from, const std::string& to) override {
        Body body;
        return errorOf(at_.ask(usb::kRename, body.byte(drive_).name(from).name(to)).status);
    }
    Error setProtected(const std::string& name, bool on) override {
        Body body;
        return errorOf(at_.ask(usb::kProtect, body.byte(drive_).name(name).byte(on)).status);
    }
    std::uint64_t freeBytes() override {
        Body body;
        const Interface::Answer a = at_.ask(usb::kFree, body.byte(drive_));
        return a.status == usb::kOk && a.size == 4 ? number(a.data, 4) : 0;
    }
    Error format() override { return Error::Refused; }
    std::string where() const override { return "USB"; }

private:
    static constexpr std::size_t kName = 11, kEntry = kName + 1;

    struct Body {
        std::array<std::uint8_t, usb::kMaxBody> bytes;
        std::size_t size = 0;
        Body& byte(int v) { return number(static_cast<std::uint32_t>(v), 1); }
        Body& number(std::uint32_t v, int count) {
            for (; count; --count, v >>= 8) bytes[size++] = static_cast<std::uint8_t>(v);
            return *this;
        }
        Body& name(const std::string& n) { return add(reinterpret_cast<const std::uint8_t*>(n.data()), kName); }
        Body& add(const std::uint8_t* from, std::size_t n) {
            std::memcpy(&bytes[size], from, n);
            size += n;
            return *this;
        }
    };
    static std::uint32_t number(const std::uint8_t* b, int count) {
        std::uint32_t v = 0;
        for (int i = 0; i < count; ++i) v |= static_cast<std::uint32_t>(b[i]) << 8 * i;
        return v;
    }

    // The program of one connection. It is gone for good when that ends.
    struct Program {
        Interface* interface;
        std::uint32_t session;
        Interface::Answer ask(std::uint8_t type, const Body& b) const { return interface->ask(session, type, b.bytes.data(), b.size); }
    };
    // A handle, closed when nobody has it any more. That is also right after a
    // request that got no answer: the program takes them in order.
    struct File {
        Program at;
        std::uint16_t handle;
        explicit File(const Program& p) : at(p), handle(p.interface->newHandle()) {}
        File(File&& o) noexcept : at(o.at), handle(o.handle) { o.at.interface = nullptr; }
        File& operator=(File&&) = delete;
        ~File() {
            if (!at.interface) return;
            const std::uint8_t body[] = {static_cast<std::uint8_t>(handle), static_cast<std::uint8_t>(handle >> 8)};
            at.interface->tell(at.session, usb::kClose, body, sizeof body);
        }
    };

    class Reader final : public c1403::VolumeReader {
    public:
        Reader(File file, std::uint32_t size, bool isProtected) : file_(std::move(file)), size_(size), protected_(isProtected) {}
        std::uint32_t size() const override { return size_; }
        bool isProtected() const override { return protected_; }
        Error read(std::uint32_t at, std::uint8_t* to, std::size_t n) override {
            while (n) {
                const std::size_t part = std::min(n, usb::kMaxBody - 1);
                Body body;
                body.number(file_.handle, 2).number(at, 4).number(static_cast<std::uint32_t>(part), 2);
                const Interface::Answer a = file_.at.ask(usb::kRead, body);
                if (a.status != usb::kOk) return errorOf(a.status);
                if (a.size != part) return Error::Io;
                std::memcpy(to, a.data, part);
                to += part;
                at += static_cast<std::uint32_t>(part);
                n -= part;
            }
            return Error::None;
        }

    private:
        File file_;
        std::uint32_t size_;
        bool protected_;
    };
    class Writer final : public c1403::VolumeWriter {
    public:
        Writer(File file, std::uint32_t size) : file_(std::move(file)), size_(size) {}
        std::uint32_t size() const override { return size_; }
        Error write(const std::uint8_t* bytes, std::size_t n) override {
            while (n) {
                const std::size_t part = std::min(n, usb::kMaxBody - 6);
                Body body;
                body.number(file_.handle, 2).number(size_, 4).add(bytes, part);
                if (const Error e = errorOf(file_.at.ask(usb::kWrite, body).status); e != Error::None) return e;
                size_ += static_cast<std::uint32_t>(part);
                bytes += part;
                n -= part;
            }
            return Error::None;
        }
        Error commit() override {
            Body body;
            return errorOf(file_.at.ask(usb::kCommit, body.number(file_.handle, 2)).status);
        }

    private:
        File file_;
        std::uint32_t size_;
    };

    // The program's status codes are the drive's.
    using Drive = c1403::Ce140fDrive;
    static_assert(usb::kOk == Drive::kOk && usb::kNoDisk == Drive::kNoDisk && usb::kUnknown == Drive::kUnknownCommand
                  && usb::kRefused == Drive::kRefused && usb::kFailed == Drive::kIoError);
    static Error errorOf(std::uint8_t status) {
        switch (status) {
        case Drive::kOk: return Error::None;
        case Drive::kNotFound: return Error::NotFound;
        case Drive::kExists: return Error::Exists;
        case Drive::kProtected: return Error::Protected;
        case Drive::kDiskFull: return Error::DiskFull;
        case Drive::kWriteProtected: return Error::WriteProtected;
        case Drive::kBadName: return Error::BadName;
        case Drive::kRefused: return Error::Refused;
        case Drive::kNotFormatted: return Error::NotFormatted;
        default: return Error::Io;
        }
    }

    Program at_;
    std::uint8_t drive_;
};
