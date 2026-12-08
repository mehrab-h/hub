#include "audio_state_manager.h"
#include "event_system.h"
#include <string.h>

namespace {
    AudioStateManager::State audioState = { AudioStateManager::PlaybackState::Unknown, 75, 0 };
}

namespace AudioStateManager {
    bool begin() {
        audioState = { PlaybackState::Unknown, 75, 0 };
        Serial.println("[Audio State] Waiting for AVRCP playback and volume reports.");
        return true;
    }
    void update() {}
    bool handleCommand(const char* command) {
        if (!command) return false;
        if (!strcmp(command,"play")) return EventSystem::post(EventSystem::Type::PlaybackChanged,1,"play");
        if (!strcmp(command,"pause")) return EventSystem::post(EventSystem::Type::PlaybackChanged,2,"pause");
        if (!strcmp(command,"toggle")) return EventSystem::post(EventSystem::Type::PlaybackChanged,3,"toggle");
        if (!strcmp(command,"stop")) return EventSystem::post(EventSystem::Type::PlaybackChanged,4,"stop");
        if (!strcmp(command,"next")) return EventSystem::post(EventSystem::Type::PlaybackChanged,5,"next");
        if (!strcmp(command,"previous")) return EventSystem::post(EventSystem::Type::PlaybackChanged,6,"previous");
        return false;
    }
    bool setVolume(int volume) {
        if (volume < 0 || volume > 150) return false;
        return EventSystem::post(EventSystem::Type::VolumeChanged, volume, "volume");
    }
    void setPlaybackFromBackend(PlaybackState state) {
        if (audioState.playback == state) return;
        audioState.playback = state;
        Serial.printf("[Audio State] Confirmed playback: %s\n", playbackStateName());
    }
    void setVolumeFromBackend(uint8_t volume) {
        if (volume > 150 || audioState.volume == volume) return;
        audioState.volume = volume;
        Serial.printf("[Audio State] Confirmed volume: %u/150\n", (unsigned)volume);
    }
    void setTrackFromBackend(uint32_t trackNumber) {
        if (trackNumber == 0 || audioState.trackNumber == trackNumber) return;
        audioState.trackNumber = trackNumber;
        EventSystem::post(EventSystem::Type::TrackChanged, (int32_t)trackNumber, "avrcp");
    }
    State getState() { return audioState; }
    const char* playbackStateName() {
        switch(audioState.playback) {
            case PlaybackState::Stopped: return "Stopped";
            case PlaybackState::Playing: return "Playing";
            case PlaybackState::Paused: return "Paused";
            default: return "Unknown (awaiting phone)";
        }
    }
    void printStatus(Stream& out) {
        out.println(); out.println("========== AUDIO STATE ==========");
        out.printf("Playback: %s\n", playbackStateName());
        out.printf("Volume: %u/150\n", (unsigned)audioState.volume);
        out.printf("Track Number: %lu\n", (unsigned long)audioState.trackNumber);
        out.println("================================="); out.println();
    }
}
