#include "controls.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include "audio_link.h"
#include "board_config.h"

namespace {

portMUX_TYPE encoderMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint8_t previousEncoderState = 0;
volatile int8_t quarterSteps = 0;
volatile int32_t pendingDetents = 0;
// Sticky flag set by the ISR for ANY quadrature movement while the encoder
// switch is physically down, even before a complete detent is reached.
volatile bool encoderMovedWhilePressed = false;

DRAM_ATTR const int8_t transitionTable[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};

struct ButtonState {
    int8_t pin;
    uint8_t command;
    bool rawState;
    bool stableState;
    uint32_t lastChangeAt;
};

ButtonState buttons[] = {
    {AHConfig::PIN_BUTTON_PREVIOUS, 6, HIGH, HIGH, 0},
    {AHConfig::PIN_BUTTON_PLAY_PAUSE, 3, HIGH, HIGH, 0},
    {AHConfig::PIN_BUTTON_NEXT, 5, HIGH, HIGH, 0}
};

bool initialized = false;
bool encoderRawState = HIGH;
bool encoderStableState = HIGH;
bool encoderPressed = false;
bool encoderRotated = false;
bool menuRequested = false;
bool menuMode = false;
bool menuSelectRequested = false;
bool settingsMode = false;
bool musicPlayerMode = false;
bool settingsToggleRequested = false;
bool settingsClickRequested = false;
bool settingsGestureEndRequested = false;
bool settingsMenuHoldTriggered = false;
int32_t menuNavigationSteps = 0;
int8_t requestedSeekDirection = 0;
bool seekDirectionChanged = false;
uint32_t lastSeekDetentAt = 0;
int32_t settingsSteps = 0;
int32_t settingsGestureSteps = 0;
constexpr uint32_t SETTINGS_NAVIGATION_HOLD_MS = 1000;
constexpr uint32_t ENCODER_SEEK_IDLE_RELEASE_MS = 600; // tolerate slower detents without interrupting AVRCP seek
constexpr int32_t MAX_PENDING_CONTROL_STEPS = 64;
uint32_t encoderRawChangedAt = 0;
uint32_t encoderPressedAt = 0;

int currentVolume = 75;
int16_t lastRemoteVolume = -1;
bool volumeInitialized = false;
bool volumeOptimistic = false;
uint32_t volumeCommandAt = 0;
int16_t changedVolume = -1;
bool volumeChanged = false;
uint8_t playbackOverlayCommand = 0;
bool playbackOverlayPending = false;

uint32_t rotationEvents = 0;
uint32_t seekEvents = 0;
uint32_t buttonEvents = 0;

void addMenuSteps(int32_t steps) {
    const int64_t next = static_cast<int64_t>(menuNavigationSteps) + steps;
    if (next < -32) menuNavigationSteps = -32;
    else if (next > 32) menuNavigationSteps = 32;
    else menuNavigationSteps = static_cast<int32_t>(next);
}

void addBoundedSteps(int32_t& destination, int32_t steps) {
    const int64_t next = static_cast<int64_t>(destination) + steps;
    if (next < -MAX_PENDING_CONTROL_STEPS) destination = -MAX_PENDING_CONTROL_STEPS;
    else if (next > MAX_PENDING_CONTROL_STEPS) destination = MAX_PENDING_CONTROL_STEPS;
    else destination = static_cast<int32_t>(next);
}

void requestSeekDirection(int8_t direction) {
    if (direction > 0) direction = 1;
    else if (direction < 0) direction = -1;
    else direction = 0;

    if (requestedSeekDirection != direction) {
        requestedSeekDirection = direction;
        seekDirectionChanged = true;
    }
    if (direction != 0) lastSeekDetentAt = millis();
}

void IRAM_ATTR encoderISR() {
    const uint8_t a = gpio_get_level(static_cast<gpio_num_t>(AHConfig::PIN_ENCODER_A));
    const uint8_t b = gpio_get_level(static_cast<gpio_num_t>(AHConfig::PIN_ENCODER_B));
    const uint8_t currentState = static_cast<uint8_t>((a << 1) | b);

    portENTER_CRITICAL_ISR(&encoderMux);
    const uint8_t index = static_cast<uint8_t>((previousEncoderState << 2) | currentState);
    const int8_t movement = transitionTable[index];
    previousEncoderState = currentState;
    if (movement != 0) {
        // Do not wait for a full detent to classify hold+turn. Slow turns can
        // otherwise reach the 1 s sidebar threshold before the detent completes.
        if (gpio_get_level(static_cast<gpio_num_t>(AHConfig::PIN_ENCODER_SW)) == LOW) {
            encoderMovedWhilePressed = true;
        }
        quarterSteps += movement;
        if (quarterSteps >= AHConfig::ENCODER_STEPS_PER_DETENT) {
            if (pendingDetents < 64) ++pendingDetents;
            quarterSteps = 0;
        } else if (quarterSteps <= -static_cast<int8_t>(AHConfig::ENCODER_STEPS_PER_DETENT)) {
            if (pendingDetents > -64) --pendingDetents;
            quarterSteps = 0;
        }
    }
    portEXIT_CRITICAL_ISR(&encoderMux);
}

void updateRemoteVolume(const AudioHubState::PlaybackInfo& playback) {
    if (playback.volumePercent < 0 || playback.volumePercent > 150) return;
    const uint32_t now = millis();
    const int16_t remote = playback.volumePercent;

    if (!volumeInitialized) {
        currentVolume = remote;
        lastRemoteVolume = remote;
        volumeInitialized = true;
        return;
    }

    if (remote != lastRemoteVolume) {
        lastRemoteVolume = remote;
        // Ignore a delayed old telemetry value briefly after a local command.
        if (!(volumeOptimistic && now - volumeCommandAt < 1600 && remote != currentVolume)) {
            currentVolume = remote;
            volumeOptimistic = false;
        }
    } else if (volumeOptimistic && now - volumeCommandAt >= 1600) {
        currentVolume = remote;
        volumeOptimistic = false;
    }
}

void updateEncoderButton() {
    const uint32_t now = millis();
    const bool raw = digitalRead(AHConfig::PIN_ENCODER_SW);
    if (raw != encoderRawState) {
        encoderRawState = raw;
        encoderRawChangedAt = now;
        if (raw == LOW) {
            // Start the gesture at the electrical edge. Preserve any motion
            // already sampled by the ISR during the first debounce window.
            encoderRotated = encoderMovedWhilePressed;
            encoderMovedWhilePressed = false;
            settingsMenuHoldTriggered = false;
        } else if (encoderMovedWhilePressed) {
            encoderRotated = true;
            encoderMovedWhilePressed = false;
        }
    }

    // Promote even sub-detent quadrature movement to a hold+turn gesture.
    // This is intentionally independent of the debounced detent queue.
    if (encoderMovedWhilePressed) {
        encoderRotated = true;
        encoderMovedWhilePressed = false;
    }

    if (raw != encoderStableState && now - encoderRawChangedAt >= AHConfig::ENCODER_DEBOUNCE_MS) {
        encoderStableState = raw;
        if (encoderStableState == LOW) {
            encoderPressed = true;
            // Do not clear encoderRotated here: a slow turn may have started
            // during the debounce window and must still suppress long-press.
            settingsMenuHoldTriggered = false;
            encoderPressedAt = now;
        } else if (encoderPressed) {
            const uint32_t duration = now - encoderPressedAt;
            if (encoderRotated) {
                // A hold+turn gesture ends when the switch is released.
                // Settings edit highlighting is cleared without a second click.
                if (settingsMode) settingsGestureEndRequested = true;
                if (musicPlayerMode) requestSeekDirection(0);
            } else if (!settingsMenuHoldTriggered) {
                if (menuMode) {
                    if (duration < AHConfig::ENCODER_LONG_PRESS_MS) {
                        menuSelectRequested = true;
                    } else {
                        menuRequested = true; // long press closes the open sidebar
                    }
                } else if (settingsMode) {
                    if (duration < SETTINGS_NAVIGATION_HOLD_MS) {
                        settingsClickRequested = true;
                    } else {
                        menuRequested = true;
                    }
                } else if (duration < AHConfig::ENCODER_LONG_PRESS_MS) {
                    menuRequested = true;
                }
            }
            encoderPressed = false;
            encoderRotated = false;
            encoderMovedWhilePressed = false;
            settingsMenuHoldTriggered = false;
        }
    }

    // In Settings, a deliberate 1-second hold opens the left navigation rail.
    // Trigger once while held; release must not toggle the rail a second time.
    if (encoderPressed && encoderStableState == LOW && settingsMode &&
        !encoderRotated && !settingsMenuHoldTriggered &&
        now - encoderPressedAt >= SETTINGS_NAVIGATION_HOLD_MS) {
        menuRequested = true;
        settingsMenuHoldTriggered = true;
    }
}

void updatePhysicalButtons() {
    const uint32_t now = millis();
    for (ButtonState& button : buttons) {
        const bool raw = digitalRead(button.pin);
        if (raw != button.rawState) {
            button.rawState = raw;
            button.lastChangeAt = now;
        }
        if (raw == button.stableState || now - button.lastChangeAt < AHConfig::BUTTON_DEBOUNCE_MS) continue;
        button.stableState = raw;
        if (button.stableState != LOW) continue;

        ++buttonEvents;
        // The three dedicated keys always control playback, including while
        // the navigation panel is open. Menu navigation/confirmation belongs
        // exclusively to the rotary encoder.
        playbackOverlayCommand = button.command;
        playbackOverlayPending = true;
        if (!AudioLink::sendPlaybackCommand(button.command)) {
            Serial.printf("[Controls] Playback command %u could not be queued.\n", static_cast<unsigned int>(button.command));
        }
    }
}

void handleRotation(int32_t detents, const AudioHubState::PlaybackInfo& playback) {
    if (detents == 0) return;
    rotationEvents += static_cast<uint32_t>(detents > 0 ? detents : -static_cast<int64_t>(detents));

    // Inversion is applied once here. board_config defaults to non-inverted
    // for the current A/B wiring direction; verify the physical encoder.
    if (AHConfig::ENCODER_INVERT_DIRECTION) detents = -detents;

    const bool holdGesture = encoderPressed || encoderRawState == LOW;

    if (menuMode) {
        if (holdGesture) encoderRotated = true;
        addMenuSteps(detents);
        return;
    }

    if (settingsMode) {
        if (holdGesture) {
            encoderRotated = true;
            addBoundedSteps(settingsGestureSteps, detents);
        } else {
            addBoundedSteps(settingsSteps, detents);
        }
        return;
    }

    if (holdGesture) {
        // In the Music Player, hold+turn controls an AVRCP seek key state.
        // The key stays pressed while detents continue and is released on
        // button-up or after a short rotation-idle interval. Other pages keep
        // their previous hold+turn behaviour (no volume/brightness changes).
        encoderRotated = true;
        if (musicPlayerMode && playback.a2dpConnected && playback.avrcConnected) {
            requestSeekDirection(detents > 0 ? 1 : -1);
            seekEvents += static_cast<uint32_t>(detents > 0 ? detents : -static_cast<int64_t>(detents));
        }
        return;
    }

    updateRemoteVolume(playback);
    if (!volumeInitialized) {
        currentVolume = 75;
        volumeInitialized = true;
    }

    const int64_t target = static_cast<int64_t>(currentVolume) +
        static_cast<int64_t>(detents) * AHConfig::ENCODER_VOLUME_STEP;
    const int newVolume = target < 0 ? 0 : (target > 150 ? 150 : static_cast<int>(target));

    if (newVolume != currentVolume && AudioLink::setVolumePercent(static_cast<uint8_t>(newVolume))) {
        currentVolume = newVolume;
        volumeCommandAt = millis();
        volumeOptimistic = true;
        changedVolume = static_cast<int16_t>(newVolume);
        volumeChanged = true;
    }
}

} // namespace

namespace Controls {

void setSettingsMode(bool enabled) {
    settingsMode = enabled;
    if (!enabled) {
        settingsGestureEndRequested = false;
    }
}

void setMusicPlayerMode(bool enabled) {
    if (!enabled) requestSeekDirection(0);
    musicPlayerMode = enabled;
}

bool consumeSettingsToggle() {
    const bool requested = settingsToggleRequested;
    settingsToggleRequested = false;
    return requested;
}

int32_t consumeSettingsSteps() {
    int32_t steps = 0;
    portENTER_CRITICAL(&encoderMux);
    steps = settingsSteps;
    settingsSteps = 0;
    portEXIT_CRITICAL(&encoderMux);
    return steps;
}

int32_t consumeSettingsGestureSteps() {
    int32_t steps = 0;
    portENTER_CRITICAL(&encoderMux);
    steps = settingsGestureSteps;
    settingsGestureSteps = 0;
    portEXIT_CRITICAL(&encoderMux);
    return steps;
}

bool consumeSeekDirection(int8_t& direction) {
    if (!seekDirectionChanged) return false;
    direction = requestedSeekDirection;
    seekDirectionChanged = false;
    return true;
}

bool consumeSettingsGestureEnd() {
    const bool requested = settingsGestureEndRequested;
    settingsGestureEndRequested = false;
    return requested;
}

bool begin() {
    initialized = false;
    menuRequested = false;
    menuMode = false;
    menuSelectRequested = false;
    menuNavigationSteps = 0;
    requestedSeekDirection = 0;
    seekDirectionChanged = false;
    lastSeekDetentAt = 0;
    settingsSteps = 0;
    settingsGestureSteps = 0;
    settingsClickRequested = false;
    settingsGestureEndRequested = false;
    settingsMenuHoldTriggered = false;
    settingsMode = false;
    musicPlayerMode = false;
    settingsToggleRequested = false;
    volumeInitialized = false;
    volumeOptimistic = false;
    volumeChanged = false;
    playbackOverlayPending = false;

    if (AHConfig::PIN_ENCODER_A < 0 || AHConfig::PIN_ENCODER_B < 0 || AHConfig::PIN_ENCODER_SW < 0) {
        Serial.println("[Controls] Encoder GPIO configuration is invalid.");
        return false;
    }
    pinMode(AHConfig::PIN_ENCODER_A, INPUT_PULLUP);
    pinMode(AHConfig::PIN_ENCODER_B, INPUT_PULLUP);
    pinMode(AHConfig::PIN_ENCODER_SW, INPUT_PULLUP);

    for (ButtonState& button : buttons) {
        if (button.pin < 0) {
            Serial.println("[Controls] A physical button GPIO is invalid.");
            return false;
        }
        pinMode(button.pin, INPUT_PULLUP);
        button.rawState = digitalRead(button.pin);
        button.stableState = button.rawState;
        button.lastChangeAt = millis();
    }

    const uint8_t a = digitalRead(AHConfig::PIN_ENCODER_A);
    const uint8_t b = digitalRead(AHConfig::PIN_ENCODER_B);
    previousEncoderState = static_cast<uint8_t>((a << 1) | b);
    encoderRawState = digitalRead(AHConfig::PIN_ENCODER_SW);
    encoderStableState = encoderRawState;
    encoderPressed = false;
    encoderRotated = false;
    encoderRawChangedAt = millis();
    encoderPressedAt = 0;
    quarterSteps = 0;
    pendingDetents = 0;
    encoderMovedWhilePressed = false;

    attachInterrupt(digitalPinToInterrupt(AHConfig::PIN_ENCODER_A), encoderISR, CHANGE);
    attachInterrupt(digitalPinToInterrupt(AHConfig::PIN_ENCODER_B), encoderISR, CHANGE);
    initialized = true;

    Serial.printf("[Controls] Encoder A=%d B=%d SW=%d | PREV=%d PLAY=%d NEXT=%d\n",
        AHConfig::PIN_ENCODER_A, AHConfig::PIN_ENCODER_B, AHConfig::PIN_ENCODER_SW,
        AHConfig::PIN_BUTTON_PREVIOUS, AHConfig::PIN_BUTTON_PLAY_PAUSE, AHConfig::PIN_BUTTON_NEXT);
    Serial.println("[Controls] Rotate=Volume/Menu/Settings | Settings click=enter/back | Settings hold 1.0s=sidebar | Settings hold+turn=adjust | Music Player hold+turn=AVRCP seek.");
    return true;
}

void update(const AudioHubState::PlaybackInfo& playback) {
    if (!initialized) return;
    updateEncoderButton();
    updatePhysicalButtons();
    updateRemoteVolume(playback);

    int32_t detents = 0;
    portENTER_CRITICAL(&encoderMux);
    detents = pendingDetents;
    pendingDetents = 0;
    portEXIT_CRITICAL(&encoderMux);
    handleRotation(detents, playback);

    const uint32_t now = millis();
    if (requestedSeekDirection != 0 &&
        (!musicPlayerMode || !playback.a2dpConnected || !playback.avrcConnected ||
         now - lastSeekDetentAt >= ENCODER_SEEK_IDLE_RELEASE_MS)) {
        requestSeekDirection(0);
    }
}

void setMenuMode(bool enabled) {
    menuMode = enabled;
    if (enabled) requestSeekDirection(0);
    menuNavigationSteps = 0;
    menuSelectRequested = false;
}

bool consumeMenuRequest() {
    const bool requested = menuRequested;
    menuRequested = false;
    return requested;
}

int32_t consumeMenuNavigation() {
    const int32_t steps = menuNavigationSteps;
    menuNavigationSteps = 0;
    return steps;
}

bool consumeMenuSelectRequest() {
    const bool requested = menuSelectRequested;
    menuSelectRequested = false;
    return requested;
}

bool consumeSettingsClickRequest() {
    const bool requested = settingsClickRequested;
    settingsClickRequested = false;
    return requested;
}

bool consumeVolumeChanged(int16_t& volume) {
    if (!volumeChanged) return false;
    volume = changedVolume;
    volumeChanged = false;
    return true;
}

bool consumePlaybackOverlay(uint8_t& command) {
    if (!playbackOverlayPending) return false;
    command = playbackOverlayCommand;
    playbackOverlayPending = false;
    return true;
}

void printStatus(Stream& out) {
    out.println();
    out.println("[Controls]");
    out.printf("  State: %s\n", initialized ? "READY" : "NOT READY");
    out.printf("  Volume cache: %d/150\n", currentVolume);
    out.printf("  Menu mode: %s\n", menuMode ? "ON" : "OFF");
    out.printf("  Settings mode: %s\n", settingsMode ? "ON" : "OFF");
    out.printf("  Music Player mode: %s\n", musicPlayerMode ? "ON" : "OFF");
    out.printf("  Seek direction: %d\n", static_cast<int>(requestedSeekDirection));
    out.printf("  Encoder rotations: %lu\n", static_cast<unsigned long>(rotationEvents));
    out.printf("  Seek requests: %lu\n", static_cast<unsigned long>(seekEvents));
    out.printf("  Button presses: %lu\n", static_cast<unsigned long>(buttonEvents));
    out.println();
}

bool isReady() { return initialized; }

} // namespace Controls
