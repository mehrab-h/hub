#pragma once

#include <Arduino.h>
#include <stdint.h>

// WS2812/NeoPixel lighting engine on the ESP32 Classic node.
// The driver remains uninitialised until ENABLE_RGB, the data pin and LED
// count are explicitly configured in config.h.
namespace RgbDriver {

enum class Effect : uint8_t {
    Static = 0,
    Breathing = 1,
    Rainbow = 2,
    ColorCycle = 3,
    AudioPulse = 4,
    AudioMeter = 5,
    Off = 0xFF
};

struct Config {
    bool enabled = false;
    Effect effect = Effect::Static;
    uint8_t brightness = 35;   // 0..100 percent
    uint8_t speed = 5;         // 1..10
    uint8_t red = 32;
    uint8_t green = 180;
    uint8_t blue = 255;
    uint8_t sensitivity = 5;   // 1..10
};

struct Status {
    bool ready = false;
    uint16_t ledCount = 0;
    Config config{};
};

bool begin(int8_t pin, uint16_t ledCount, uint8_t brightness = 80);
bool isReady();

// Atomically validates and applies a complete lighting profile.
bool applyConfig(const Config& next);
Config getConfig();
Status getStatus();

// Lightweight audio envelope input. Safe to call from the A2DP data callback.
void setAudioLevel(uint8_t level);

// Compatibility helpers for the Classic-node serial console.
void setEffect(Effect effect);
void setStaticColor(uint8_t r, uint8_t g, uint8_t b);
void setBassLevel(uint8_t level);

// Call frequently from loop(); the engine limits its own refresh rate.
void update();

} // namespace RgbDriver
