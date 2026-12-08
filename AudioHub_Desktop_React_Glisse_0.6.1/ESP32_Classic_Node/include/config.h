#pragma once
#include <Arduino.h>

// ============================================================
// AUDIO HUB STAGE 6.0 - ESP32 DevKit V1 CLASSIC NODE
// Role: A2DP Sink + AVRCP, UART to S3, I2S PCM out to S3, WS2812 RGB
// Status: pinout PROPOSAL, not yet verified on hardware
// ============================================================

// Phone battery via HFP (Hands-Free client). Set to 0 if the build fails to link
// esp_hf_client_* (HFP not compiled into the framework) - the rest keeps working.
#ifndef AH_ENABLE_HFP_BATTERY
#define AH_ENABLE_HFP_BATTERY 1
#endif

namespace AHConfig {

constexpr uint32_t SERIAL_BAUD = 115200;
constexpr uint32_t UART_BAUD = 115200;

// UART2 to S3 (3.3V, shared GND, no 5V tie)
constexpr int PIN_UART_RX = 16;   // <- S3 TX17
constexpr int PIN_UART_TX = 17;   // -> S3 RX18

constexpr bool ENABLE_UART_LINK = true;
constexpr bool ENABLE_A2DP_AUDIO = true;

// Proposed future I2S OUT to S3 (not wired or enabled in this Stage).
constexpr int PIN_I2S_BCLK = 26;
constexpr int PIN_I2S_LRCK = 25;
constexpr int PIN_I2S_DOUT = 22;

constexpr uint32_t AUDIO_SAMPLE_RATE = 44100;

// Deferred: current graphics-only callback does not forward PCM samples.
constexpr bool ENABLE_I2S_OUTPUT = false; // deferred until PCM transport is implemented and tested

// WS2812 stays safely disabled until the actual strip, data pin and LED count are verified.
// Do not enable with placeholder pin/count values.
constexpr bool ENABLE_RGB = false;
constexpr int8_t PIN_RGB_DATA = -1;
constexpr uint16_t RGB_LED_COUNT = 0;
constexpr uint8_t RGB_DEFAULT_BRIGHTNESS = 35;

constexpr uint32_t STATUS_INTERVAL_MS = 5000;

} // namespace AHConfig
