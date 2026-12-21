#pragma once
#include "Port11/Ce140fDrive.hpp"
#include "usb_volume.hpp"

// What is in X: while no program serves it.
class LocalDisk {
public:
    // Whether the disk that disk() gave last isn't the right one any more.
    virtual bool changed() = 0;
    // Null: the drive is empty.
    virtual std::unique_ptr<c1403::Ce140fVolume> disk() = 0;

protected:
    ~LocalDisk() = default;
};

// The CE-140F whose disks the program serves, and without one the interface itself. It takes the
// select codes and bytes of the port as they come, and the program's orders between them.

class Drive {
public:
    // `local` may be null: then X: is empty without a program.
    // `send`: bytes for the Sharp. `log`: an error, as a line.
    Drive(Interface& program, std::function<void(const std::vector<std::uint8_t>&)> send,
          std::function<void(const std::string&, std::uint8_t)> log, LocalDisk* local = nullptr)
        : program_(program), local_(local), drive_(std::move(send), std::move(log), "Drive") {}

    c1403::Ce140fWire::Link& link() { return drive_; }

    // Before the link hears of a disk command: the card may have come, gone or changed.
    void checkLocalDisk() {
        if (served_[0] || !local_ || (localIn_ && !local_->changed())) return;
        drive_.insert(0, nullptr);   // first, for the files open on the old one
        drive_.insert(0, local_->disk());
        localIn_ = true;
    }

    // Does what the program has asked for. Not while the link is being called.
    void doOrders() {
        for (Interface::Order o; program_.nextOrder(o);) program_.done(o, carryOut(o));
    }
    bool hasDisk() const { return served_[0] || served_[1]; }
    // Whether the motor of a CE-140F would run now, which is when its busy lamp is lit: from an
    // access to a disk until three seconds after the last one (service manual, busy lamp control).
    bool motorOn(std::uint64_t now) {
        if (const std::uint64_t uses = drive_.uses(0) + drive_.uses(1); uses != uses_) {
            uses_ = uses;
            motorUntil_ = now + kMotorRunsOn;
        }
        return now < motorUntil_;
    }

private:
    static constexpr std::uint64_t kMotorRunsOn = 3'000'000;

    std::uint8_t carryOut(const Interface::Order& o) {
        switch (o.kind) {
        case Interface::Order::Kind::TakeAllOut:
            // The interface's own disk stays: `sde printer` connects too.
            if (served_[0]) takeOut(0);
            if (served_[1]) takeOut(1);
            setDrives(1);
            break;
        case Interface::Order::Kind::Drives:
            if (hasDisk()) return usb::kRefused;
            setDrives(o.value);
            break;
        case Interface::Order::Kind::Serve:
            if (o.drive >= drives_) return usb::kNoDisk;
            if (!o.value && !served_[o.drive]) break;
            takeOut(o.drive);   // open files are written first
            if (o.value) {
                drive_.insert(o.drive, std::make_unique<UsbVolume>(program_, o.drive));
                served_[o.drive] = true;
            }
            break;
        }
        return usb::kOk;
    }
    void takeOut(int letter) {
        drive_.insert(letter, nullptr);
        served_[letter] = false;
        if (letter == 0) localIn_ = false;
    }
    void setDrives(int count) {
        drives_ = count;
        drive_.setDrives(count);
    }

    Interface& program_;
    LocalDisk* local_;
    bool localIn_ = false;
    c1403::Ce140fDrive drive_;
    int drives_ = 1;
    bool served_[2] = {false, false};
    std::uint64_t uses_ = 0, motorUntil_ = 0;
};
