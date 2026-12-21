// What the device tells the computer about itself (Specification §10, H3 and H4).
#include <cstdint>

#include "pico/unique_id.h"
#include "sound_card.hpp"
#include "tusb.h"

namespace {

// pid.codes' ID for tests. Before others build the device it needs one of its own.
constexpr std::uint16_t kVendor = 0x1209, kProduct = 0x0001;

// Not a speaker or a microphone, so that the computer doesn't choose it for its own sounds (H6).
constexpr std::uint16_t kLineConnector = 0x0603;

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
    .bcdDevice = 0x0030,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

enum { kControl, kData, kSound, kPlay, kRecord, kInterfaces };
static_assert(kRecord == kRecordInterface);
constexpr std::uint8_t kSoundName = 4;   // a string of its own: the sound settings show it
enum { kPlayIn = 2, kPlayOut, kRecordIn, kRecordOut };   // the sound card's terminals; 1 is its clock

// One way of the sound card: silent, and with 48 kHz, 16 bit, mono.
#define SOUND_WAY(interface, terminal, endpoint, timing) \
    TUD_AUDIO_DESC_STD_AS_INT(interface, 0, 0, 0), \
    TUD_AUDIO_DESC_STD_AS_INT(interface, 1, 1, 0), \
    TUD_AUDIO_DESC_CS_AS_INT(terminal, AUDIO_CTRL_NONE, AUDIO_FORMAT_TYPE_I, AUDIO_DATA_FORMAT_TYPE_I_PCM, 1, \
                             AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0), \
    TUD_AUDIO_DESC_TYPE_I_FORMAT(2, 16), \
    TUD_AUDIO_DESC_STD_AS_ISO_EP(endpoint, TUSB_XFER_ISOCHRONOUS | static_cast<std::uint8_t>(timing), SOUND_PACKET, 1), \
    TUD_AUDIO_DESC_CS_AS_ISO_EP(AUDIO_CS_AS_ISO_DATA_EP_ATT_NON_MAX_PACKETS_OK, AUDIO_CTRL_NONE, \
                                AUDIO_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_UNDEFINED, 0)

constexpr std::uint8_t kConfiguration[] = {
    TUD_CONFIG_DESCRIPTOR(1, kInterfaces, 0, TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + SOUND_DESCRIPTOR_LENGTH, 0, 250),
    TUD_CDC_DESCRIPTOR(kControl, 2, 0x81, 8, 0x02, 0x82, 64),
    TUD_AUDIO_DESC_IAD(kSound, 3, kSoundName),
    TUD_AUDIO_DESC_STD_AC(kSound, 0, kSoundName),
    TUD_AUDIO_DESC_CS_AC(0x0200, AUDIO_FUNC_CONVERTER, SOUND_ENTITIES_LENGTH, 0),
    TUD_AUDIO_DESC_CLK_SRC(kSoundClock, AUDIO_CLOCK_SOURCE_ATT_INT_FIX_CLK,
                           AUDIO_CTRL_R << AUDIO_CLOCK_SOURCE_CTRL_CLK_FRQ_POS | AUDIO_CTRL_R << AUDIO_CLOCK_SOURCE_CTRL_CLK_VAL_POS, 0, 0),
    TUD_AUDIO_DESC_INPUT_TERM(kPlayIn, AUDIO_TERM_TYPE_USB_STREAMING, 0, kSoundClock, 1, AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0, 0, 0),
    TUD_AUDIO_DESC_OUTPUT_TERM(kPlayOut, kLineConnector, 0, kPlayIn, kSoundClock, 0, 0),
    TUD_AUDIO_DESC_INPUT_TERM(kRecordIn, kLineConnector, 0, kSoundClock, 1, AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0, 0, 0),
    TUD_AUDIO_DESC_OUTPUT_TERM(kRecordOut, AUDIO_TERM_TYPE_USB_STREAMING, 0, kRecordIn, kSoundClock, 0, 0),
    // The device keeps to the computer's rate (tape.hpp's Clock), so it needs no feedback endpoint.
    SOUND_WAY(kPlay, kPlayIn, kSoundEndpoint, TUSB_ISO_EP_ATT_ADAPTIVE),
    SOUND_WAY(kRecord, kRecordOut, 0x80 | kSoundEndpoint, TUSB_ISO_EP_ATT_ASYNCHRONOUS),
};
static_assert(sizeof kConfiguration == TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + SOUND_DESCRIPTOR_LENGTH);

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
    case kSoundName: text = "Calc-U Audio"; break;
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
