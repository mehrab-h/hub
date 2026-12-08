#pragma once

#include <Arduino.h>
#include <stdint.h>

namespace BluetoothAudio {

constexpr uint32_t MAX_COVER_ART_BYTES = 48U * 1024U;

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

struct PlaybackInfo {
    Metadata metadata;
    PlaybackStatus playbackStatus = PlaybackStatus::Unknown;
    uint32_t positionMs = 0;
    uint32_t durationMs = 0;
    uint32_t positionUpdatedAtMs = 0;
    PositionSource positionSource = PositionSource::Unknown;
    // Internal Audio Hub volume scale: 0..150; converted to/from AVRCP 0..127.
    int16_t volumePercent = -1;
    bool a2dpConnected = false;
    bool avrcConnected = false;
};

void begin();
bool isStarted();
bool isA2dpConnected();
bool isAvrcConnected();
bool sendPlaybackCommand(int32_t command);
bool setVolumePercent(uint8_t volume);
bool seekStep(int8_t direction); // legacy 100ms one-shot
bool beginSeek(int8_t direction);
bool endSeek();
void getMetadata(Metadata& out);
void getPlaybackInfo(PlaybackInfo& out);
void update();
void printStatus(Stream& out);

// Completed AVRCP Cover Art snapshots are copied in bounded pieces by the UART sender.
bool getCoverArtInfo(uint32_t& generation, uint32_t& size, uint32_t& crc32);
bool copyCoverArtChunk(uint32_t generation, uint32_t offset,
                       uint8_t* destination, uint16_t capacity, uint16_t& copied);
void releaseCoverArt(uint32_t generation);

} // namespace BluetoothAudio
