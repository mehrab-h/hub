#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "audio_state.h"

namespace Controls {

bool begin();
void update(const AudioHubState::PlaybackInfo& playback);
void setMenuMode(bool enabled);
bool consumeMenuRequest();
int32_t consumeMenuNavigation();
bool consumeMenuSelectRequest();
bool consumeSettingsClickRequest();
bool consumeVolumeChanged(int16_t& volume);
bool consumePlaybackOverlay(uint8_t& command);
bool consumeSeekDirection(int8_t& direction);
void setSettingsMode(bool enabled);
void setMusicPlayerMode(bool enabled);
int32_t consumeSettingsSteps();
int32_t consumeSettingsGestureSteps();
bool consumeSettingsGestureEnd();
bool consumeSettingsToggle();
void printStatus(Stream& out);
bool isReady();

} // namespace Controls
