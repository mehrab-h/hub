#pragma once

#include <Arduino.h>

namespace TelemetryManager {

struct Stats {
    uint32_t statusFramesSent = 0;
    uint32_t metadataFramesSent = 0;
    uint32_t positionFramesSent = 0;
    uint32_t heartbeatFramesSent = 0;
    uint32_t extendedMetadataFramesSent = 0;
    uint32_t coverArtFramesSent = 0;
    uint32_t coverArtBytesSent = 0;
    uint32_t coverArtErrors = 0;
    uint32_t txErrors = 0;
};

bool begin();

void update();

bool sendFullSnapshot();

Stats getStats();

void printStatus(Stream& out);

}