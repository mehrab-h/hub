#pragma once

#include <Arduino.h>

// ============================================================
// AUDIO HUB STAGE 6.9.12 - ESP32-S3 MAIN NODE (ECA ESP32-S3 Nano N16R8)
// Role: UI, controls, inter-board link and display management.
// Display SPI and GPIO1 PWM backlight have been verified by the user.
// ============================================================

namespace AHConfig {

constexpr uint32_t SERIAL_BAUD = 115200;
constexpr uint32_t INTERBOARD_BAUD = 115200;

constexpr uint32_t LINK_PING_INTERVAL_MS = 1000;
constexpr uint32_t DEVICE_STATUS_INTERVAL_MS = 5000;
constexpr uint32_t DISPLAY_UPDATE_INTERVAL_MS = 16; // 62.5 Hz UI service for smoother transitions

// UART1 to Classic node: Classic TX17 -> S3 RX18, S3 TX17 -> Classic RX16
constexpr int8_t PIN_LINK_RX = 18;
constexpr int8_t PIN_LINK_TX = 17;

// ST7789 (SPI, 3.3V). The module LED input is driven by tested GPIO1 PWM.
constexpr int8_t PIN_TFT_SCLK = 12;
constexpr int8_t PIN_TFT_MOSI = 11;
constexpr int8_t PIN_TFT_MISO = -1;
constexpr int8_t PIN_TFT_CS  = 8;
constexpr int8_t PIN_TFT_DC  = 10;
constexpr int8_t PIN_TFT_RST = 9;
constexpr int8_t PIN_TFT_BL  = 1; // Verified on hardware: display LED/BL pin is driven by GPIO1 PWM.
constexpr bool TFT_BACKLIGHT_ACTIVE_HIGH = true;
constexpr bool ENABLE_TFT_DISPLAY = true;   // previous display test passed; re-test after Stage 6 UI update
constexpr uint8_t TFT_ROTATION = 1;
constexpr uint16_t TFT_NATIVE_WIDTH  = 240;
constexpr uint16_t TFT_NATIVE_HEIGHT = 320;

// EC11 encoder + buttons
constexpr int8_t PIN_ENCODER_A  = 4;
constexpr int8_t PIN_ENCODER_B  = 5;
constexpr int8_t PIN_ENCODER_SW = 6;
constexpr uint8_t ENCODER_STEPS_PER_DETENT = 4;
constexpr uint8_t ENCODER_VOLUME_STEP = 1;
constexpr bool ENCODER_INVERT_DIRECTION = false; // single polarity setting for current A/B wiring
constexpr uint32_t ENCODER_DEBOUNCE_MS = 35;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 35;
constexpr uint32_t ENCODER_LONG_PRESS_MS = 800; // short-click vs long-press threshold

constexpr int8_t PIN_BUTTON_PREVIOUS   = 13;
constexpr int8_t PIN_BUTTON_PLAY_PAUSE = 14;
constexpr int8_t PIN_BUTTON_NEXT       = 16;

// I2S IN: PCM from Classic (S3 = slave). 44.1 kHz, 16-bit, stereo, Philips.
constexpr int8_t PIN_I2S_IN_BCLK  = 2;
constexpr int8_t PIN_I2S_IN_LRCLK = 15;
constexpr int8_t PIN_I2S_IN_DATA  = 38;

// I2S OUT: processed PCM to PCM5102A (S3 = master).
// NOTE: GPIO40/41 are JTAG-related; I2S is disabled and these pins are not wired.
constexpr int8_t PIN_DAC_BCK  = 40;
constexpr int8_t PIN_DAC_LRCK = 41;
constexpr int8_t PIN_DAC_DIN  = 21;

constexpr uint32_t AUDIO_SAMPLE_RATE = 44100;
constexpr uint8_t  AUDIO_BITS_PER_SAMPLE = 16;
constexpr uint8_t  AUDIO_CHANNELS = 2;

// Leave disabled until clock ownership, pinout and PCM transport are validated on hardware.
constexpr bool ENABLE_I2S_INPUT  = false;
constexpr bool ENABLE_I2S_OUTPUT = false;

} // namespace AHConfig
