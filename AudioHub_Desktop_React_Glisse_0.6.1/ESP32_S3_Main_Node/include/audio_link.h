#pragma once

#include <Arduino.h>
#include "interboard_protocol.h"

namespace AudioLink {

struct Stats {
    uint32_t rxFrames = 0;
    uint32_t txFrames = 0;
    uint32_t parseErrors = 0;
    uint32_t queueDrops = 0;
    uint32_t txErrors = 0;
    uint32_t coverArtFrames = 0;
    uint32_t coverArtErrors = 0;

    uint32_t queueCoalesced = 0;
    uint32_t queueEvictions = 0;
    uint32_t ignoredPongFrames = 0;
    uint32_t queueHighWater = 0;

    uint32_t lastRxAtMs = 0;
    uint32_t lastPongAtMs = 0;
    uint32_t pongResponses = 0;

    uint16_t queuedFrames = 0;
    bool ready = false;
};

bool begin(HardwareSerial& uart = Serial1);

void update();

bool receive(InterboardProtocol::Frame& frame);

bool sendRequest(
    InterboardProtocol::MessageId id,
    const uint8_t* payload = nullptr,
    uint16_t payloadLength = 0
);

bool sendPlaybackCommand(uint8_t command);

bool setVolumePercent(uint8_t volume);

bool sendSeek(int8_t direction); // legacy one-shot seek
bool sendSeekState(int8_t direction, bool pressed);

// RGB profile wire payload: enabled, effect, brightness, speed, R, G, B, sensitivity.
bool sendRgbConfig(bool enabled, uint8_t effect, uint8_t brightness, uint8_t speed,
                   uint8_t red, uint8_t green, uint8_t blue, uint8_t sensitivity);
bool requestRgbStatus();

bool requestDeviceStatus();

bool sendPing();

bool isConnected(uint32_t timeoutMs = 3500);

Stats getStats();

} // namespace AudioLink
