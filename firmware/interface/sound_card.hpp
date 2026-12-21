#pragma once
#include <cstdint>

// The sound card (Specification §7): the samples of USB on one side, the
// cassette's lines on the other.

// In the descriptors: the clock's number, the interface that records, and the endpoint, one number for both ways.
constexpr std::uint8_t kSoundClock = 1, kRecordInterface = 4, kSoundEndpoint = 3;

void setUpSoundCard();
// On the port's core, all the time: XOUT as it is now, and whether the cassette is on. Returns XIN.
bool stepSoundCard(std::uint64_t now, bool xout, bool on);
// Whether the tape's tone lights the LED now, either way.
bool tapeLamp();
// Played edges that found no room, since the start.
std::uint32_t lostEdges();
