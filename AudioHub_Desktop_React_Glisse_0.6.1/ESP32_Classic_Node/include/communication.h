
#pragma once

#include <Arduino.h>
#include "interboard_protocol.h"

namespace Communication {

struct Stats {
    uint32_t rxBytes = 0;
    uint32_t rxFrames = 0;
    uint32_t txFrames = 0;
    uint32_t parseErrors = 0;
    uint32_t txErrors = 0;
};

bool begin();
void update();

bool sendFrame(const InterboardProtocol::Frame& frame);

Stats getStats();

}
