#pragma once

#include <Arduino.h>
#include <stdint.h>

namespace AudioHubState {

struct Metadata {
    char title[64] = {};
    char artist[64] = {};
    char album[64] = {};
    char genre[40] = {};
    uint16_t trackNumber = 0;
    uint16_t totalTracks = 0;
};

enum class PlaybackStatus : uint8_t {
    Stopped = 0,
    Playing = 1,
    Paused = 2,
    Unknown = 255
};

enum class PositionSource : uint8_t {
    Unknown = 0,
    AvrcpNotification = 1,
    AudioStreamClock = 2
};

enum class AudioSource : uint8_t {
    Unknown = 0,
    Bluetooth = 1,
    Aux = 2
};

struct PlaybackInfo {
    Metadata metadata;
    PlaybackStatus playbackStatus = PlaybackStatus::Unknown;
    uint32_t positionMs = 0;
    uint32_t durationMs = 0;
    uint32_t positionUpdatedAtMs = 0;
    PositionSource positionSource = PositionSource::Unknown;
    AudioSource audioSource = AudioSource::Unknown;
    // Internal Audio Hub volume scale: 0..150; Classic maps this to AVRCP 0..127.
    int16_t volumePercent = -1;
    bool a2dpConnected = false;
    bool avrcConnected = false;
};

} // namespace AudioHubState
