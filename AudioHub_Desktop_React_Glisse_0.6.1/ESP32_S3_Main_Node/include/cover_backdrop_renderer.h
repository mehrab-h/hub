#pragma once

#include <stddef.h>
#include <stdint.h>

// Portable, incremental RGB565 cover-to-wallpaper renderer.
// It intentionally has no TFT/Arduino dependencies so the exact pixel pipeline
// can be compiled and tested on the host as well as on ESP32-S3.
namespace CoverBackdrop {

static constexpr uint16_t OUTPUT_WIDTH = 320;
static constexpr uint16_t OUTPUT_HEIGHT = 240; // Full-screen 320x240 wallpaper, including the header
static constexpr uint16_t LOW_WIDTH = 80;
static constexpr uint16_t LOW_HEIGHT = 60;
static constexpr size_t OUTPUT_PIXELS = static_cast<size_t>(OUTPUT_WIDTH) * OUTPUT_HEIGHT;
static constexpr size_t LOW_PIXELS = static_cast<size_t>(LOW_WIDTH) * LOW_HEIGHT;

class Builder {
public:
    Builder();

    bool begin(const uint16_t* source, uint16_t sourceWidth, uint16_t sourceHeight,
               uint16_t* output, uint16_t* lowA, uint16_t* lowB,
               uint32_t generation, bool darkMode);
    bool process(size_t pixelBudget);
    void cancel();

    bool active() const;
    bool complete() const;
    uint32_t generation() const;
    uint8_t progressPercent() const;

private:
    enum class Phase : uint8_t { Idle, Sample, BlurHorizontal, BlurVertical, Upscale, Complete };

    const uint16_t* source_;
    uint16_t sourceWidth_;
    uint16_t sourceHeight_;
    uint16_t* output_;
    uint16_t* lowA_;
    uint16_t* lowB_;
    uint32_t generation_;
    bool darkMode_;
    Phase phase_;
    size_t cursor_;
    float cropX_;
    float cropY_;
    float cropWidth_;
    float cropHeight_;

    uint16_t sampleSource(uint16_t x, uint16_t y) const;
    uint16_t blurHorizontal(uint16_t x, uint16_t y) const;
    uint16_t blurVertical(uint16_t x, uint16_t y) const;
    uint16_t upscalePixel(uint16_t x, uint16_t y) const;
};

} // namespace CoverBackdrop
