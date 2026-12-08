#pragma once
#include <Arduino.h>
namespace AudioStateManager {
    enum class PlaybackState : uint8_t { Unknown, Stopped, Playing, Paused };
    struct State {
        PlaybackState playback;
        uint8_t volume;
        uint32_t trackNumber;
    };
    bool begin();
    void update();
    bool handleCommand(const char* command);
    bool setVolume(int volume);
    void setPlaybackFromBackend(PlaybackState state);
    void setVolumeFromBackend(uint8_t volume);
    void setTrackFromBackend(uint32_t trackNumber);
    State getState();
    const char* playbackStateName();
    void printStatus(Stream& out);
}
