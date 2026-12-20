// What the device tells the computer about itself (Specification §10, H3 and H4).
#include <cstdint>

#include "pico/unique_id.h"
#include "tusb.h"

namespace {

// pid.codes' ID for tests. Before others build the device it needs one of its own.
constexpr std::uint16_t kVendor = 0x1209, kProduct = 0x0001;

constexpr tusb_desc_device_t kDevice = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    // Several functions in one device: the serial port is already two interfaces.
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = kVendor,
    .idProduct = kProduct,
    .bcdDevice = 0x0010,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

enum { kControl, kData, kInterfaces };
constexpr std::uint8_t kConfiguration[] = {
    TUD_CONFIG_DESCRIPTOR(1, kInterfaces, 0, TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN, 0, 250),
    TUD_CDC_DESCRIPTOR(kControl, 2, 0x81, 8, 0x02, 0x82, 64),
};

} // namespace

extern "C" {

std::uint8_t const* tud_descriptor_device_cb() { return reinterpret_cast<std::uint8_t const*>(&kDevice); }

std::uint8_t const* tud_descriptor_configuration_cb(std::uint8_t) { return kConfiguration; }

std::uint16_t const* tud_descriptor_string_cb(std::uint8_t index, std::uint16_t) {
    static std::uint16_t out[33];
    char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    const char* text;
    switch (index) {
    case 0: text = ""; break;
    case 1: text = "Sharp-Data-Exchange"; break;
    case 2: text = "Sharp Pocket Interface"; break;
    case 3:
        pico_get_unique_board_id_string(serial, sizeof serial);
        text = serial;
        break;
    default: return nullptr;
    }
    std::size_t n = 0;
    if (index == 0) out[++n] = 0x0409;   // English
    else
        for (; text[n] && n < 32; ++n) out[n + 1] = static_cast<std::uint8_t>(text[n]);
    out[0] = static_cast<std::uint16_t>(TUSB_DESC_STRING << 8 | (2 * n + 2));
    return out;
}

} // extern "C"
