#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

// The frames on the USB serial port (Specification §6.1):
//   COBS( type:1  id:2  body:0…512  crc:2 )  00

namespace usb {

constexpr std::size_t kMaxBody = 512;
constexpr std::size_t kMaxRaw = 3 + kMaxBody + 2;
constexpr std::size_t kMaxFrame = kMaxRaw + kMaxRaw / 254 + 2;   // with the 00

enum Type : std::uint8_t {
    kHello = 0x01,
    kServe = 0x02,
    kListen = 0x03,
    kUpdate = 0x04,
    kDrives = 0x05,
    // To the program: its files.
    kList = 0x20,
    kOpen = 0x21,
    kRead = 0x22,
    kCreate = 0x23,
    kWrite = 0x24,
    kCommit = 0x25,
    kClose = 0x26,
    kDelete = 0x27,
    kRename = 0x28,
    kProtect = 0x29,
    kFree = 0x2A,
    kPrint = 0x40,
    kCassette = 0x41,
    kReply = 0x80,   // added to the request's type
};
constexpr std::uint8_t kOk = 0x00, kNoDisk = 0x15, kUnknown = 0x19, kRefused = 0x1A, kFailed = 0x1D;

inline std::uint16_t crc16(const std::uint8_t* data, std::size_t size) {   // CCITT-FALSE
    std::uint16_t crc = 0xFFFF;
    for (; size; --size) {
        crc = static_cast<std::uint16_t>(crc ^ *data++ << 8);
        for (int i = 0; i < 8; ++i) crc = static_cast<std::uint16_t>(crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1);
    }
    return crc;
}

struct Frame {
    std::uint8_t type;
    std::uint16_t id;
    const std::uint8_t* body;
    std::size_t size;
};

// Returns the frame's length in `out`, its 00 included. `size` is at most kMaxBody.
inline std::size_t encode(const Frame& f, std::array<std::uint8_t, kMaxFrame>& out) {
    std::array<std::uint8_t, kMaxRaw> raw;
    raw[0] = f.type;
    raw[1] = static_cast<std::uint8_t>(f.id);
    raw[2] = static_cast<std::uint8_t>(f.id >> 8);
    if (f.size) std::memcpy(&raw[3], f.body, f.size);
    std::size_t size = 3 + f.size;
    const std::uint16_t crc = crc16(raw.data(), size);
    raw[size++] = static_cast<std::uint8_t>(crc);
    raw[size++] = static_cast<std::uint8_t>(crc >> 8);

    std::size_t code = 0, at = 1;   // where the block's length goes, and its next byte
    for (std::size_t i = 0; i < size; ++i) {
        if (raw[i]) out[at++] = raw[i];
        if (!raw[i] || (at - code == 255 && i + 1 < size)) {
            out[code] = static_cast<std::uint8_t>(at - code);
            code = at++;
        }
    }
    out[code] = static_cast<std::uint8_t>(at - code);
    out[at++] = 0;
    return at;
}

// Finds the frames in what arrives. A damaged one is dropped.
class FrameReader {
public:
    // The frame that this byte completes, else nullptr. Valid until the next call.
    const Frame* push(std::uint8_t byte) {
        if (byte) {
            if (size_ < buffer_.size()) buffer_[size_] = byte;
            ++size_;   // past the end: too long, dropped at its 00
            return nullptr;
        }
        const std::size_t size = size_;
        size_ = 0;
        return size <= buffer_.size() && decode(size) ? &frame_ : nullptr;
    }
    void reset() { size_ = 0; }

private:
    bool decode(std::size_t size) {
        std::size_t out = 0;   // in place: it never overtakes `in`
        for (std::size_t in = 0; in < size;) {
            const std::uint8_t code = buffer_[in++];
            if (in + code - 1 > size) return false;
            for (int i = 1; i < code; ++i) buffer_[out++] = buffer_[in++];
            if (code != 255 && in < size) buffer_[out++] = 0;
        }
        if (out < 5 || out > kMaxRaw) return false;
        const std::uint16_t crc = static_cast<std::uint16_t>(buffer_[out - 2] | buffer_[out - 1] << 8);
        if (crc != crc16(buffer_.data(), out - 2)) return false;
        frame_ = {buffer_[0], static_cast<std::uint16_t>(buffer_[1] | buffer_[2] << 8), &buffer_[3], out - 5};
        return true;
    }

    std::array<std::uint8_t, kMaxFrame> buffer_;
    std::size_t size_ = 0;
    Frame frame_{};
};

} // namespace usb
