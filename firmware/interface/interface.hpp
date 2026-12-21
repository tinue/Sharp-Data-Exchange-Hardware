#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

#include "messages.hpp"

// The computer's side of the interface, without any hardware (Specification
// §6, §4.4): answers the program's requests, sends it what the Sharp prints, and
// asks it for the drive's files.
// interface_test.cpp runs it on the computer.

class Interface {
public:
    static constexpr std::uint8_t kProtocol = 1, kHardware = 1;
    static constexpr std::array<std::uint8_t, 3> kFirmware = {0, 5, 0};
    static constexpr std::size_t kKept = 32768;         // printer codes kept with nobody listening
    static constexpr std::size_t kHold = kKept - 2048;  // the Sharp waits from here on; the rest is for what is under way
    static constexpr std::uint32_t kLongest = 100'000;  // µs until a line without its 0D is sent
    static constexpr std::uint32_t kPatience = 8'000'000;   // µs for an answer: the Sharp waits about 10 s

    // How it sends: `room` is what write() takes at once.
    class Out {
    public:
        virtual std::size_t room() = 0;
        virtual void write(const std::uint8_t* data, std::size_t size) = 0;
        // Called again and again while ask() waits: passes on what comes over USB.
        // False: the Sharp doesn't wait any more (BRK).
        virtual bool wait() = 0;
        virtual std::uint64_t now() = 0;

    protected:
        ~Out() = default;
    };

    Interface(Out& out, const std::array<std::uint8_t, 8>& serial) : out_(out), serial_(serial) {}

    // The program opened or closed the port.
    void connected(bool on) {
        if (on == connected_) return;
        connected_ = on;
        hello_ = false;
        startAfresh();
        reader_.reset();
    }
    // Ready for a byte: the answer to what it may complete has room.
    bool ready() { return out_.room() >= usb::kMaxFrame; }
    void received(std::uint8_t byte) {
        if (const usb::Frame* f = reader_.push(byte)) request(*f);
    }

    // A code the Sharp printed.
    void printed(std::uint8_t code, std::uint64_t now) {
        if (size_ == kKept) {   // only with nobody listening: else the Sharp waits before
            start_ = (start_ + 1) % kKept;
            --size_;
            ++dropped_;
        }
        if (!size_) oldest_ = now;
        kept_[(start_ + size_++) % kKept] = code;
        if (code == 0x0D) lineEnded_ = true;
    }
    // The Sharp switched the cassette recorder's motor on or off.
    void cassette(bool on) { cassette_ = on; }
    // The Sharp must wait: the program doesn't read fast enough.
    bool full() const { return listening_ && size_ >= kHold; }

    // Sends what is due. Call it all the time.
    void poll(std::uint64_t now) {
        if (cassetteWanted_ && cassette_ != cassetteTold_ && ready()) {
            const std::uint8_t on = cassetteTold_ = cassette_;
            send(usb::kCassette, nextId_++, &on, 1);
        }
        if (!listening_ || !size_ || !ready()) return;
        if (!lineEnded_ && size_ < kCodes && now - oldest_ < kLongest) return;
        std::array<std::uint8_t, usb::kMaxBody>& body = printBody_;
        for (int i = 0; i < 4; ++i) body[i] = static_cast<std::uint8_t>(dropped_ >> 8 * i);
        dropped_ = 0;
        std::size_t n = 4;
        for (; size_ && n < body.size(); --size_, start_ = (start_ + 1) % kKept) body[n++] = kept_[start_];
        if (!size_) lineEnded_ = false;
        oldest_ = now;
        send(usb::kPrint, nextId_++, body.data(), n);
    }

    // What the program wants of the drive. It is done where no command of the
    // Sharp is under way, and not from wait(): a disk goes out with its files.
    struct Order {
        enum class Kind : std::uint8_t { TakeAllOut, Serve, Drives } kind;
        std::uint16_t id = 0;
        std::uint8_t drive = 0;   // Serve
        std::uint8_t value = 0;   // Serve: on; Drives: how many
    };
    bool nextOrder(Order& o) {
        if (!orderCount_) return false;
        o = orders_[0];
        std::copy(orders_.begin() + 1, orders_.end(), orders_.begin());
        --orderCount_;
        return true;
    }
    // Its answer.
    void done(const Order& o, std::uint8_t status) {
        if (o.kind == Order::Kind::TakeAllOut) return;
        while (!ready())
            if (!connected_ || !out_.wait()) return;
        send((o.kind == Order::Kind::Serve ? usb::kServe : usb::kDrives) | usb::kReply, o.id, &status, 1);
    }

    // One program's connection, from its HELLO on. Handles belong to it.
    std::uint32_t session() const { return session_; }
    std::uint16_t newHandle() { return ++handle_; }

    // Asks the program and waits for its answer. `data`: what follows the status,
    // valid until the next call.
    struct Answer {
        std::uint8_t status;
        const std::uint8_t* data;
        std::size_t size;
    };
    Answer ask(std::uint32_t session, std::uint8_t type, const std::uint8_t* body, std::size_t size) {
        constexpr Answer failed = {usb::kFailed, nullptr, 0};
        const std::uint64_t since = out_.now();
        const auto goesOn = [&] { return hello_ && session == session_ && out_.now() - since < kPatience; };
        do {
            if (!goesOn()) return failed;
            if (ready()) break;
        } while (out_.wait());
        if (!ready()) return failed;
        asked_ = static_cast<std::uint8_t>(type | usb::kReply);
        askedId_ = nextId_;
        send(type, nextId_++, body, size);
        while (asked_ && goesOn() && out_.wait()) {}
        const bool answered = !asked_ && session == session_;
        asked_ = 0;
        return answered ? Answer{answer_[0], &answer_[1], answerSize_ - 1} : failed;
    }
    // A request whose answer doesn't matter: a CLOSE.
    void tell(std::uint32_t session, std::uint8_t type, const std::uint8_t* body, std::size_t size) {
        if (hello_ && session == session_ && ready()) send(type, nextId_++, body, size);
    }

    bool listening() const { return listening_; }
    // The program asked for the restart that loads a new firmware.
    bool updateWanted() const { return update_; }

private:
    static constexpr std::size_t kCodes = usb::kMaxBody - 4;   // in one PRINT

    void request(const usb::Frame& f) {
        const auto is = [&](std::uint8_t type, std::size_t size) { return f.type == type && f.size == size; };
        if (is(usb::kHello, 1)) {
            startAfresh();
            hello_ = true;
            std::array<std::uint8_t, 15> body = {usb::kOk, kProtocol, kFirmware[0], kFirmware[1], kFirmware[2], kHardware, 1};
            std::memcpy(&body[7], serial_.data(), serial_.size());
            return send(f.type | usb::kReply, f.id, body.data(), body.size());
        }
        if (!hello_) return;
        if (asked_ && f.type == asked_ && f.id == askedId_ && f.size) {
            std::memcpy(answer_.data(), f.body, f.size);
            answerSize_ = f.size;
            asked_ = 0;
        }
        if (f.type >= usb::kReply) return;
        std::uint8_t status = usb::kOk;
        if (is(usb::kListen, 1)) {
            listening_ = f.body[0] & 1;
            cassetteWanted_ = f.body[0] & 2;
            if (!cassetteWanted_) cassetteTold_ = false;   // asked for again, one that is on is told
        }
        else if (is(usb::kUpdate, 4) && !std::memcmp(f.body, "UPDT", 4)) update_ = true;
        else if (is(usb::kServe, 2) && f.body[0] < 2 && f.body[1] < 2) return order({Order::Kind::Serve, f.id, f.body[0], f.body[1]});
        else if (is(usb::kDrives, 1) && (f.body[0] == 1 || f.body[0] == 2)) return order({Order::Kind::Drives, f.id, 0, f.body[0]});
        else status = usb::kUnknown;
        send(f.type | usb::kReply, f.id, &status, 1);
    }

    // Nothing of what the program before had asked for is left.
    void startAfresh() {
        listening_ = cassetteWanted_ = cassetteTold_ = false;
        ++session_;
        orderCount_ = 0;
        order({Order::Kind::TakeAllOut});
    }

    void order(const Order& o) {
        if (orderCount_ < orders_.size()) orders_[orderCount_++] = o;
        else done(o, usb::kRefused);   // a program that doesn't wait for its answers
    }

    void send(int type, std::uint16_t id, const std::uint8_t* body, std::size_t size) {
        const std::size_t length = usb::encode({static_cast<std::uint8_t>(type), id, body, size}, frame_);
        out_.write(frame_.data(), length);
    }

    Out& out_;
    std::array<std::uint8_t, 8> serial_;
    usb::FrameReader reader_;
    bool connected_ = false, hello_ = false, listening_ = false, update_ = false;
    bool cassette_ = false, cassetteWanted_ = false, cassetteTold_ = false;
    std::uint16_t nextId_ = 0;
    std::array<std::uint8_t, usb::kMaxFrame> frame_;   // here and not on the stack, which is small
    std::array<std::uint8_t, usb::kMaxBody> printBody_;
    std::uint32_t session_ = 0;
    std::uint16_t handle_ = 0;
    std::uint8_t asked_ = 0;                            // the reply's type ask() waits for
    std::uint16_t askedId_ = 0;
    std::array<std::uint8_t, usb::kMaxBody> answer_;
    std::size_t answerSize_ = 0;
    std::array<Order, 4> orders_{};
    std::size_t orderCount_ = 0;
    std::array<std::uint8_t, kKept> kept_;   // a ring
    std::size_t start_ = 0, size_ = 0;
    bool lineEnded_ = false;                 // there is a 0D in it
    std::uint64_t oldest_ = 0;
    std::uint32_t dropped_ = 0;
};
