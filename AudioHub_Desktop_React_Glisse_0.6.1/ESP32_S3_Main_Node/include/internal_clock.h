#pragma once
#include <stdint.h>

// Internal clock for the ESP32-S3 node.
//  * Runs on the chip's own timer; the time can be set by hand in Settings > CLOCK.
//  * Optionally re-syncs itself over Wi-Fi (NTP) when a network is configured.
//    The radio is switched on only for a short sync and then turned off again.
//  * The ESP32 has no battery-backed RTC: after a power loss the clock is invalid
//    (shows --:--) until it is set by hand or synced again.
namespace InternalClock {

void begin();   // load saved settings
void update();  // call from loop(): Wi-Fi/NTP state machine

// Local time (UTC + offset). Returns false while the clock has never been set/synced.
bool getHourMinute(uint8_t& hour, uint8_t& minute);
bool isValid();
bool wasSynced();            // true once an NTP sync succeeded since boot

void adjustHour(int32_t steps);    // manual edit, wraps 0-23
void adjustMinute(int32_t steps);  // manual edit, wraps 0-59 (hour unchanged), seconds reset

int16_t utcOffsetMinutes();
void adjustUtcOffset(int32_t halfHourSteps);  // clamped to UTC-12:00 .. UTC+14:00

bool autoSyncEnabled();
void setAutoSync(bool enabled);

// Case-preserving serial lines for Wi-Fi setup ("wifi set SSID|PASSWORD", "wifi clear",
// "wifi status", "time sync"). Returns true if the line was handled.
bool handleSerialLine(const char* line);

} // namespace InternalClock
