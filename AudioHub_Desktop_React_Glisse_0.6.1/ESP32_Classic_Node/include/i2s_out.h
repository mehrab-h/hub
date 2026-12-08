#pragma once
// I2S TX from Classic node to S3 (Classic = I2S master).
// Uses the ESP-IDF legacy driver available in Arduino-ESP32 2.0.x.

#include <Arduino.h>
#include <stdint.h>

namespace I2sOut {

// Install the TX driver. Returns false on failure.
bool begin(int bclkPin, int lrckPin, int doutPin, uint32_t sampleRate = 44100);

// Push PCM (16-bit stereo, little endian) into the DMA ring.
// Blocks at most 10 ms. Returns bytes accepted; drops are counted.
size_t write(const uint8_t* data, size_t length);

// Change clock when the phone negotiates another sample rate.
void setSampleRate(uint32_t sampleRate);

uint32_t droppedBytes();

} // namespace I2sOut
