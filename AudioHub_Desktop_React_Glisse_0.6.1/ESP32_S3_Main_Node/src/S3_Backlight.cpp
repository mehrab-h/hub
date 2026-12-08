#include "S3_Backlight.h"

namespace {

// Arduino-ESP32 2.0.x (espressif32@6.5.0) LEDC API.
constexpr uint32_t PWM_FREQUENCY_HZ = 5000;
constexpr uint8_t PWM_RESOLUTION_BITS = 8;
constexpr uint8_t PWM_CHANNEL = 7;

int8_t backlightPin = -1;
bool backlightActiveHigh = true;
uint8_t currentLevel = 0;
bool fadeActive = false;
uint8_t fadeStart = 0;
uint8_t fadeTarget = 0;
uint32_t fadeStartedAt = 0;
uint16_t fadeDurationMs = 0;

uint8_t clampLevel(uint8_t level) { return level; }
uint8_t toDuty(uint8_t level) {
    return backlightActiveHigh ? level : static_cast<uint8_t>(255U - level);
}

} // namespace

namespace Backlight {

bool begin(int8_t pin, bool activeHigh, uint8_t initialBrightness) {
    backlightPin = pin;
    backlightActiveHigh = activeHigh;
    fadeActive = false;
    if (backlightPin < 0) {
        currentLevel = 0;
        Serial.println("[Backlight] PWM unavailable: PIN_TFT_BL is not assigned.");
        return false;
    }

    ledcSetup(PWM_CHANNEL, PWM_FREQUENCY_HZ, PWM_RESOLUTION_BITS);
    ledcAttachPin(backlightPin, PWM_CHANNEL);
    currentLevel = clampLevel(initialBrightness);
    ledcWrite(PWM_CHANNEL, toDuty(currentLevel));
    Serial.printf("[Backlight] PWM ready on GPIO%d | brightness=%u\n",
                  backlightPin, static_cast<unsigned int>(currentLevel));
    return true;
}

bool isAvailable() { return backlightPin >= 0; }

void setBrightness(uint8_t level) {
    if (!isAvailable()) return;
    fadeActive = false;
    currentLevel = clampLevel(level);
    ledcWrite(PWM_CHANNEL, toDuty(currentLevel));
}

uint8_t getBrightness() { return currentLevel; }

void fadeTo(uint8_t target, uint16_t durationMs) {
    if (!isAvailable()) return;
    target = clampLevel(target);
    if (durationMs < 5 || target == currentLevel) {
        setBrightness(target);
        return;
    }
    fadeStart = currentLevel;
    fadeTarget = target;
    fadeStartedAt = millis();
    fadeDurationMs = durationMs;
    fadeActive = true;
}

void update() {
    if (!fadeActive || !isAvailable()) return;
    const uint32_t elapsed = millis() - fadeStartedAt;
    if (elapsed >= fadeDurationMs) {
        currentLevel = fadeTarget;
        ledcWrite(PWM_CHANNEL, toDuty(currentLevel));
        fadeActive = false;
        return;
    }
    const int16_t delta = static_cast<int16_t>(fadeTarget) - static_cast<int16_t>(fadeStart);
    const int32_t interpolated = static_cast<int32_t>(fadeStart) +
        (static_cast<int32_t>(delta) * static_cast<int32_t>(elapsed)) / fadeDurationMs;
    currentLevel = static_cast<uint8_t>(interpolated < 0 ? 0 : (interpolated > 255 ? 255 : interpolated));
    ledcWrite(PWM_CHANNEL, toDuty(currentLevel));
}

} // namespace Backlight
