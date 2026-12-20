#pragma once
#include "Port11/Ce140fDrive.hpp"
#include "usb_volume.hpp"

// The CE-140F whose disks the program serves. It takes the select codes and
// bytes of the port as they come, and the program's orders between them.

class Drive {
public:
    // `send`: bytes for the Sharp. `log`: an error, as a line.
    Drive(Interface& program, std::function<void(const std::vector<std::uint8_t>&)> send,
          std::function<void(const std::string&, std::uint8_t)> log)
        : program_(program), drive_(std::move(send), std::move(log), "Drive") {}

    c1403::Ce140fWire::Link& link() { return drive_; }

    // Does what the program has asked for. Not while the link is being called.
    void doOrders() {
        for (Interface::Order o; program_.nextOrder(o);) program_.done(o, carryOut(o));
    }
    bool hasDisk() const { return served_[0] || served_[1]; }

private:
    std::uint8_t carryOut(const Interface::Order& o) {
        switch (o.kind) {
        case Interface::Order::Kind::TakeAllOut:
            takeOut(0);
            takeOut(1);
            setDrives(1);
            break;
        case Interface::Order::Kind::Drives:
            if (hasDisk()) return usb::kRefused;
            setDrives(o.value);
            break;
        case Interface::Order::Kind::Serve:
            if (o.drive >= drives_) return usb::kNoDisk;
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
    }
    void setDrives(int count) {
        drives_ = count;
        drive_.setDrives(count);
    }

    Interface& program_;
    c1403::Ce140fDrive drive_;
    int drives_ = 1;
    bool served_[2] = {false, false};
};
