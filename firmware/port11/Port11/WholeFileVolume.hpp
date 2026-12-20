#pragma once
#include <algorithm>
#include <optional>
#include <utility>

#include "Port11/Ce140fVolume.hpp"

// A volume that reads and writes a file whole. It derives from this and gives
// read() and write(); the pieces are made here.

namespace c1403 {

class WholeFileVolume : public Ce140fVolume {
public:
    // The file of that name (no wildcards), if there is one.
    std::optional<VolumeEntry> find(const std::string& name) {
        VolumeError why = VolumeError::None;
        auto found = list(name, why);
        if (found.empty()) return std::nullopt;
        return std::move(found.front());
    }
    virtual std::optional<std::vector<std::uint8_t>> read(const std::string& name, VolumeError& why) = 0;
    // Creates or replaces the file; a protected one is refused.
    virtual VolumeError write(const std::string& name, const std::vector<std::uint8_t>& bytes) = 0;

    std::unique_ptr<VolumeReader> open(const std::string& name, VolumeError& why) final {
        const auto entry = find(name);
        if (!entry) {
            why = VolumeError::NotFound;
            return nullptr;
        }
        auto bytes = read(name, why);
        if (!bytes) return nullptr;
        return std::make_unique<Reader>(std::move(*bytes), entry->isProtected);
    }
    std::unique_ptr<VolumeWriter> create(const std::string& name, NewFile, std::uint32_t keep, VolumeError& why) final {
        if (const auto entry = find(name); entry && entry->isProtected) {
            why = VolumeError::Protected;
            return nullptr;
        }
        std::vector<std::uint8_t> bytes;
        if (keep > 0) {
            auto old = read(name, why);
            if (!old) return nullptr;
            if (old->size() < keep) {
                why = VolumeError::Io;
                return nullptr;
            }
            bytes = std::move(*old);
            bytes.resize(keep);
        }
        return std::make_unique<Writer>(*this, name, std::move(bytes));
    }

private:
    class Reader final : public VolumeReader {
    public:
        Reader(std::vector<std::uint8_t> bytes, bool isProtected) : bytes_(std::move(bytes)), protected_(isProtected) {}
        std::uint32_t size() const override { return static_cast<std::uint32_t>(bytes_.size()); }
        bool isProtected() const override { return protected_; }
        VolumeError read(std::uint32_t at, std::uint8_t* to, std::size_t n) override {
            if (at > bytes_.size() || n > bytes_.size() - at) return VolumeError::Io;
            std::copy_n(bytes_.begin() + static_cast<std::ptrdiff_t>(at), n, to);
            return VolumeError::None;
        }

    private:
        std::vector<std::uint8_t> bytes_;
        bool protected_;
    };
    class Writer final : public VolumeWriter {
    public:
        Writer(WholeFileVolume& volume, std::string name, std::vector<std::uint8_t> bytes)
            : volume_(volume), name_(std::move(name)), bytes_(std::move(bytes)) {}
        std::uint32_t size() const override { return static_cast<std::uint32_t>(bytes_.size()); }
        VolumeError write(const std::uint8_t* bytes, std::size_t n) override {
            bytes_.insert(bytes_.end(), bytes, bytes + n);
            return VolumeError::None;
        }
        VolumeError commit() override { return volume_.write(name_, bytes_); }

    private:
        WholeFileVolume& volume_;
        std::string name_;
        std::vector<std::uint8_t> bytes_;
    };
};

} // namespace c1403
