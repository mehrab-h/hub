#pragma once

#include <Arduino.h>

namespace Backlight {

constexpr uint8_t DEFAULT_BRIGHTNESS = 200;
constexpr uint8_t MIN_BRIGHTNESS = 0;
constexpr uint8_t MAX_BRIGHTNESS = 255;

bool begin(int8_t pin, bool activeHigh, uint8_t initialBrightness = DEFAULT_BRIGHTNESS);
bool isAvailable();
void setBrightness(uint8_t level);
uint8_t getBrightness();
void fadeTo(uint8_t target, uint16_t durationMs);
void update(); // Non-blocking fade service; call from loop().

} // namespace Backlight
