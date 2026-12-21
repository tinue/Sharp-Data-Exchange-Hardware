#include "sound_card.hpp"

#include <iterator>

#include "hardware/structs/usb_dpram.h"
#include "pico/stdlib.h"
#include "pico/util/queue.h"
#include "tape.hpp"
#include "tusb.h"

namespace {

// Between the cores: room for some 60 ms of the fastest tone.
queue_t toXin, fromXout;
std::uint32_t lost = 0;
volatile bool lampLit = false;
tape::Player player;
tape::Recorder recorder;

auto from(queue_t& q) {
    return [&q](tape::Edge& e) { return queue_try_remove(&q, &e); };
}

} // namespace

void setUpSoundCard() {
    queue_init(&toXin, sizeof(tape::Edge), 512);
    queue_init(&fromXout, sizeof(tape::Edge), 512);
}

bool stepSoundCard(std::uint64_t now, bool xout, bool on) {
    static tape::Xin xin;
    static tape::Lamp lamp;
    static bool was = false;
    const bool level = xin.step(now, on, from(toXin));
#if SOUND_LOOP
    xout = level;
#endif
    // Both lines: while it reads, the Sharp repeats XIN on XOUT, a little later.
    lampLit = lamp.step(now, on && (level || xout));
    if (xout != was) {
        was = xout;
        const tape::Edge e{now, xout};
        // Full: nobody records. The recorder throws old edges away when it starts.
        if (on) queue_try_add(&fromXout, &e);
    }
    return level;
}

bool tapeLamp() { return lampLit; }

std::uint32_t lostEdges() { return lost; }

extern "C" {

// Samples have come.
bool tud_audio_rx_done_post_read_cb(std::uint8_t, std::uint16_t, std::uint8_t, std::uint8_t, std::uint8_t) {
    std::int16_t samples[SOUND_PACKET / 2];
    while (const unsigned n = tud_audio_read(samples, sizeof samples) / 2)
        player.play(samples, n, time_us_64(), [](const tape::Edge& e) {
            if (!queue_try_add(&toXin, &e)) ++lost;
        });
    return true;
}

// The next packet is due.
bool tud_audio_tx_done_pre_load_cb(std::uint8_t, std::uint8_t, std::uint8_t, std::uint8_t) {
    std::int16_t samples[tape::kRate / 1000];
    recorder.record(samples, std::size(samples), time_us_64(), from(fromXout));
    tud_audio_write(samples, sizeof samples);
    return true;
}

// A program has stopped playing or recording. The packet that waited for the computer must go:
// TinyUSB 0.18 leaves it, and panics ("already available") when the next one starts. The
// computer doesn't ask for it any more, so it needs no abort (Specification §8.3, E2).
bool tud_audio_set_itf_close_EP_cb(std::uint8_t, tusb_control_request_t const* request) {
    auto& waiting = usb_dpram->ep_buf_ctrl[kSoundEndpoint];
    (tu_u16_low(request->wIndex) == kRecordInterface ? waiting.in : waiting.out) = 0;
    return true;
}

// The clock: 48 kHz and nothing else.
bool tud_audio_get_req_entity_cb(std::uint8_t rhport, tusb_control_request_t const* request) {
    const auto& r = *reinterpret_cast<audio_control_request_t const*>(request);
    if (r.bEntityID != kSoundClock) return false;
    if (r.bControlSelector == AUDIO_CS_CTRL_SAM_FREQ && r.bRequest == AUDIO_CS_REQ_CUR) {
        audio_control_cur_4_t rate = {tape::kRate};
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &rate, sizeof rate);
    }
    if (r.bControlSelector == AUDIO_CS_CTRL_SAM_FREQ && r.bRequest == AUDIO_CS_REQ_RANGE) {
        audio_control_range_4_n_t(1) rates = {1, {{tape::kRate, tape::kRate, 0}}};
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &rates, sizeof rates);
    }
    if (r.bControlSelector == AUDIO_CS_CTRL_CLK_VALID && r.bRequest == AUDIO_CS_REQ_CUR) {
        audio_control_cur_1_t valid = {1};
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &valid, sizeof valid);
    }
    return false;
}

// A computer may set the rate although there is only one.
bool tud_audio_set_req_entity_cb(std::uint8_t, tusb_control_request_t const* request, std::uint8_t* data) {
    const auto& r = *reinterpret_cast<audio_control_request_t const*>(request);
    return r.bEntityID == kSoundClock && r.bControlSelector == AUDIO_CS_CTRL_SAM_FREQ && r.bRequest == AUDIO_CS_REQ_CUR
        && r.wLength == 4 && tu_unaligned_read32(data) == tape::kRate;
}

} // extern "C"
