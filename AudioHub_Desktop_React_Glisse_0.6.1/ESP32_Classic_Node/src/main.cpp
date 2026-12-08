// ============================================================
// AUDIO HUB STAGE 6.9.5 - ESP32 CLASSIC NODE - main.cpp
// Serial commands: help | status | rgb status/on/off/effect/color/brightness/speed/sensitivity
// ============================================================

#include <Arduino.h>
#include <string.h>
#include <stdlib.h>

#include "config.h"

#include "bluetooth_audio.h"
#include "audio_state_manager.h"
#include "communication.h"
#include "message_handler.h"
#include "event_system.h"
#include "telemetry_manager.h"
#include "phone_battery_hfp.h"
#include "i2s_out.h"
#include "rgb_driver.h"

namespace {

uint32_t lastReport = 0;

void printHelp() {
    Serial.println();
    Serial.println("Classic node commands:");
    Serial.println("  help");
    Serial.println("  status");
    Serial.println("  rgb status");
    Serial.println("  rgb on | off");
    Serial.println("  rgb effect solid|breathing|rainbow|cycle|pulse|meter");
    Serial.println("  rgb color R G B");
    Serial.println("  rgb brightness 0-100 | speed 1-10 | sensitivity 1-10");
    Serial.println();
}

void printRgbStatus() {
    const RgbDriver::Status status = RgbDriver::getStatus();
    const RgbDriver::Config& cfg = status.config;
    Serial.printf("[RGB] hardware=%s LEDs=%u power=%s effect=%u brightness=%u%% speed=%u color=#%02X%02X%02X sensitivity=%u\n",
                  status.ready ? "READY" : "NOT CONFIGURED",
                  static_cast<unsigned int>(status.ledCount),
                  cfg.enabled ? "ON" : "OFF",
                  static_cast<unsigned int>(cfg.effect),
                  static_cast<unsigned int>(cfg.brightness),
                  static_cast<unsigned int>(cfg.speed),
                  static_cast<unsigned int>(cfg.red),
                  static_cast<unsigned int>(cfg.green),
                  static_cast<unsigned int>(cfg.blue),
                  static_cast<unsigned int>(cfg.sensitivity));
    if (!AHConfig::ENABLE_RGB) {
        Serial.println("[RGB] Physical output is intentionally disabled in config.h.");
    }
}

bool parseRgbComponent(const char* text, uint8_t& value) {
    if (text == nullptr || *text == '\0') return false;
    char* end = nullptr;
    const long parsed = strtol(text, &end, 10);
    if (end == text || *end != '\0' || parsed < 0 || parsed > 255) return false;
    value = static_cast<uint8_t>(parsed);
    return true;
}

bool parseRgbRange(const char* text, uint8_t minimum, uint8_t maximum, uint8_t& value) {
    if (text == nullptr || *text == '\0') return false;
    char* end = nullptr;
    const long parsed = strtol(text, &end, 10);
    if (end == text || *end != '\0' || parsed < minimum || parsed > maximum) return false;
    value = static_cast<uint8_t>(parsed);
    return true;
}

void handleRgbCommand(char* args) {
    char* command = strtok(args, " \t");
    if (command == nullptr || strcmp(command, "status") == 0) {
        printRgbStatus();
        return;
    }

    RgbDriver::Config next = RgbDriver::getConfig();
    if (strcmp(command, "on") == 0 || strcmp(command, "off") == 0) {
        if (strtok(nullptr, " \t") != nullptr) {
            Serial.println("[RGB] Usage: rgb on|off");
            return;
        }
        next.enabled = strcmp(command, "on") == 0;
    } else if (strcmp(command, "effect") == 0 || strcmp(command, "mode") == 0) {
        const char* value = strtok(nullptr, " \t");
        if (value == nullptr || strtok(nullptr, " \t") != nullptr) {
            Serial.println("[RGB] Usage: rgb effect solid|breathing|rainbow|cycle|pulse|meter");
            return;
        }
        if (strcmp(value, "solid") == 0 || strcmp(value, "static") == 0) next.effect = RgbDriver::Effect::Static;
        else if (strcmp(value, "breathing") == 0) next.effect = RgbDriver::Effect::Breathing;
        else if (strcmp(value, "rainbow") == 0) next.effect = RgbDriver::Effect::Rainbow;
        else if (strcmp(value, "cycle") == 0) next.effect = RgbDriver::Effect::ColorCycle;
        else if (strcmp(value, "pulse") == 0 || strcmp(value, "bass") == 0) next.effect = RgbDriver::Effect::AudioPulse;
        else if (strcmp(value, "meter") == 0) next.effect = RgbDriver::Effect::AudioMeter;
        else { Serial.println("[RGB] Unknown effect."); return; }
        next.enabled = true;
    } else if (strcmp(command, "color") == 0 || strcmp(command, "static") == 0) {
        const char* rText = strtok(nullptr, " \t");
        const char* gText = strtok(nullptr, " \t");
        const char* bText = strtok(nullptr, " \t");
        uint8_t r = 0, g = 0, b = 0;
        if (!parseRgbComponent(rText, r) || !parseRgbComponent(gText, g) ||
            !parseRgbComponent(bText, b) || strtok(nullptr, " \t") != nullptr) {
            Serial.println("[RGB] Usage: rgb color R G B (each 0-255)");
            return;
        }
        next.red = r; next.green = g; next.blue = b;
        next.effect = RgbDriver::Effect::Static;
        next.enabled = true;
    } else if (strcmp(command, "brightness") == 0) {
        if (!parseRgbRange(strtok(nullptr, " \t"), 0, 100, next.brightness) ||
            strtok(nullptr, " \t") != nullptr) {
            Serial.println("[RGB] Usage: rgb brightness 0-100"); return;
        }
    } else if (strcmp(command, "speed") == 0) {
        if (!parseRgbRange(strtok(nullptr, " \t"), 1, 10, next.speed) ||
            strtok(nullptr, " \t") != nullptr) {
            Serial.println("[RGB] Usage: rgb speed 1-10"); return;
        }
    } else if (strcmp(command, "sensitivity") == 0) {
        if (!parseRgbRange(strtok(nullptr, " \t"), 1, 10, next.sensitivity) ||
            strtok(nullptr, " \t") != nullptr) {
            Serial.println("[RGB] Usage: rgb sensitivity 1-10"); return;
        }
    } else {
        Serial.println("[RGB] Unknown command. Type help.");
        return;
    }

    if (!RgbDriver::applyConfig(next)) {
        Serial.println("[RGB] Profile rejected: value out of range.");
        return;
    }
    Serial.printf("[RGB] Profile updated | hardware=%s\n",
                  RgbDriver::isReady() ? "READY" : "NOT CONFIGURED");
}

void processSerialCommand(char* line) {
    if (line == nullptr) return;
    char* command = line;
    char* cursor = line;
    while (*cursor && *cursor != ' ' && *cursor != '\t') ++cursor;
    if (*cursor) {
        *cursor++ = '\0';
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
    } else {
        cursor = line + strlen(line);
    }

    if (strcmp(command, "help") == 0) {
        printHelp();
    } else if (strcmp(command, "status") == 0) {
        const auto comm = Communication::getStats();
        const auto telemetry = TelemetryManager::getStats();
        Serial.printf("[Status] A2DP=%s AVRCP=%s | UART RX=%lu TX=%lu | Telemetry TX errors=%lu\n",
                      BluetoothAudio::isA2dpConnected() ? "up" : "down",
                      BluetoothAudio::isAvrcConnected() ? "up" : "down",
                      static_cast<unsigned long>(comm.rxFrames),
                      static_cast<unsigned long>(comm.txFrames),
                      static_cast<unsigned long>(telemetry.txErrors));
        Serial.printf("[Status] I2S out dropped bytes=%lu\n",
                      static_cast<unsigned long>(I2sOut::droppedBytes()));
    } else if (strcmp(command, "rgb") == 0) {
        handleRgbCommand(cursor);
    } else {
        Serial.println("[System] Unknown command. Type help.");
    }
}

void processSerialCommands() {
    static char buffer[64];
    static uint8_t pos = 0;

    while (Serial.available() > 0) {
        const char c = static_cast<char>(Serial.read());

        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            if (pos > 0) {
                buffer[pos] = '\0';
                processSerialCommand(buffer);
            }
            pos = 0;
            continue;
        }
        if (pos < sizeof(buffer) - 1) {
            buffer[pos++] = c;
        }
    }
}

} // namespace

void setup() {
    Serial.begin(AHConfig::SERIAL_BAUD);
    delay(700);

    Serial.println();
    Serial.println("========================================");
    Serial.println(" AUDIO HUB STAGE 6.9.5 | ESP32 CLASSIC NODE");
    Serial.println("========================================");

    EventSystem::begin();
    AudioStateManager::begin();
    MessageHandler::begin();

    if (AHConfig::ENABLE_UART_LINK) {
        Communication::begin();
    }

    if (AHConfig::ENABLE_I2S_OUTPUT) {
        I2sOut::begin(AHConfig::PIN_I2S_BCLK, AHConfig::PIN_I2S_LRCK,
                      AHConfig::PIN_I2S_DOUT, AHConfig::AUDIO_SAMPLE_RATE);
    }

    if (AHConfig::ENABLE_RGB) {
        RgbDriver::begin(AHConfig::PIN_RGB_DATA, AHConfig::RGB_LED_COUNT,
                         AHConfig::RGB_DEFAULT_BRIGHTNESS);
    } else {
        Serial.println("[RGB] Driver disabled by configuration; UI profiles can still be edited on the S3.");
    }

    if (AHConfig::ENABLE_A2DP_AUDIO) {
        BluetoothAudio::begin();
    }

    TelemetryManager::begin();

    Serial.println("[System] Classic node started. Type help.");
}

void loop() {
    if (AHConfig::ENABLE_UART_LINK) {
        Communication::update();
    }

    MessageHandler::update();

    if (AHConfig::ENABLE_A2DP_AUDIO) {
        BluetoothAudio::update();
        PhoneBatteryHfp::update();
    }

    TelemetryManager::update();
    EventSystem::update();
    AudioStateManager::update();

    if (AHConfig::ENABLE_RGB) {
        RgbDriver::update();
    }

    processSerialCommands();

    if (millis() - lastReport >= AHConfig::STATUS_INTERVAL_MS) {
        lastReport = millis();

        Serial.printf("[Runtime] A2DP=%s AVRCP=%s heap=%lu\n",
                      BluetoothAudio::isA2dpConnected() ? "up" : "down",
                      BluetoothAudio::isAvrcConnected() ? "up" : "down",
                      static_cast<unsigned long>(ESP.getFreeHeap()));
    }

    // Yield so the Bluetooth/IDLE tasks get CPU time instead of the loop spinning flat out.
    delay(2);
}
