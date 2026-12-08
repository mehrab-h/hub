#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "interboard_protocol.h"

namespace CoverArtReceiver {

constexpr uint32_t MAX_IMAGE_BYTES = 48U * 1024U;

struct Stats {
    uint32_t starts = 0;
    uint32_t chunks = 0;
    uint32_t completed = 0;
    uint32_t rejected = 0;
    uint32_t bytesReceived = 0;
    bool bufferReady = false;
    bool transferActive = false;
    bool imageReady = false;
};

bool begin();
void update();
void clear();
// Returns true when a Cover Art frame was handled successfully.
bool handleFrame(const InterboardProtocol::Frame& frame);
// Consumes a state-change notification; ready=false means clear prior artwork.
bool consumeStateUpdate(bool& ready);
const uint8_t* data();
uint32_t size();
uint32_t generation();
Stats getStats();

} // namespace CoverArtReceiver
