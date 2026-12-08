#include "internal_clock.h"
#include "phone_status_ble.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>

namespace InternalClock {
namespace {

constexpr time_t   MIN_VALID_EPOCH   = 1767225600;  // 2026-01-01 00:00:00 UTC
constexpr uint32_t FIRST_SYNC_DELAY  = 15000UL;     // let BLE/display settle after boot
constexpr uint32_t CONNECT_TIMEOUT   = 30000UL;
constexpr uint32_t NTP_TIMEOUT       = 15000UL;
constexpr uint32_t RETRY_INTERVAL    = 5UL * 60UL * 1000UL;
constexpr uint32_t RESYNC_INTERVAL   = 6UL * 60UL * 60UL * 1000UL;

enum class SyncState : uint8_t { Idle, Connecting, WaitingNtp };

Preferences prefs;
bool prefsReady = false;
bool clockValid = false;
bool synced = false;
bool autoSync = true;
int16_t offsetMinutes = 0;
char ssid[33] = "";
char password[65] = "";

SyncState state = SyncState::Idle;
uint32_t stateStartedAt = 0;
uint32_t nextAttemptAt = 0;
bool forceSyncRequested = false;
volatile uint8_t lastDisconnectReason = 0;  // written from the Wi-Fi event task
uint32_t lastProgressLogAt = 0;

time_t localEpoch() { return time(nullptr) + static_cast<time_t>(offsetMinutes) * 60; }

void setLocalHourMinute(uint8_t hour, uint8_t minute) {
    time_t local = clockValid ? localEpoch() : MIN_VALID_EPOCH;
    local -= local % 86400;                         // start of the local day
    local += static_cast<time_t>(hour) * 3600 + static_cast<time_t>(minute) * 60;
    timeval tv{};
    tv.tv_sec = local - static_cast<time_t>(offsetMinutes) * 60;  // system time stays UTC
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);
    clockValid = true;
}

const char* statusName(wl_status_t st) {
    switch (st) {
        case WL_NO_SHIELD:       return "NO_SHIELD";
        case WL_IDLE_STATUS:     return "IDLE";
        case WL_NO_SSID_AVAIL:   return "NO_SSID_AVAIL (network not found)";
        case WL_SCAN_COMPLETED:  return "SCAN_COMPLETED";
        case WL_CONNECTED:       return "CONNECTED";
        case WL_CONNECT_FAILED:  return "CONNECT_FAILED (wrong password / security mismatch)";
        case WL_CONNECTION_LOST: return "CONNECTION_LOST";
        case WL_DISCONNECTED:    return "DISCONNECTED";
        default:                 return "UNKNOWN";
    }
}

const char* reasonName(uint8_t reason) {
    switch (reason) {
        case 2:   return "AUTH_EXPIRE";
        case 15:  return "4WAY_HANDSHAKE_TIMEOUT (usually wrong password)";
        case 201: return "NO_AP_FOUND";
        case 202: return "AUTH_FAIL (wrong password / security mode)";
        case 203: return "ASSOC_FAIL";
        case 204: return "HANDSHAKE_TIMEOUT";
        case 205: return "CONNECTION_FAIL";
        case 210: return "NO_AP_FOUND_W_COMPATIBLE_SECURITY (set the AP to WPA2)";
        case 211: return "NO_AP_FOUND_IN_AUTHMODE_THRESHOLD";
        case 212: return "NO_AP_FOUND_IN_RSSI_THRESHOLD";
        default:  return "other";
    }
}

const char* authName(wifi_auth_mode_t mode) {
    switch (mode) {
        case WIFI_AUTH_OPEN:            return "OPEN";
        case WIFI_AUTH_WEP:             return "WEP";
        case WIFI_AUTH_WPA_PSK:         return "WPA";
        case WIFI_AUTH_WPA2_PSK:        return "WPA2";
        case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA/WPA2";
        case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-ENTERPRISE (not supported)";
        case WIFI_AUTH_WPA3_PSK:        return "WPA3";
        case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2/WPA3";
        default:                        return "other";
    }
}

// Lists nearby 2.4 GHz networks and marks the configured one (blocking ~2-4 s).
void scanAndReport(const char* highlight) {
    WiFi.mode(WIFI_STA);
    const int count = WiFi.scanNetworks(false, true);
    Serial.printf("[Clock] scan: %d network(s) on 2.4 GHz\n", count);
    bool found = false;
    for (int i = 0; i < count; ++i) {
        const bool match = highlight && highlight[0] && WiFi.SSID(i) == highlight;
        found = found || match;
        Serial.printf("[Clock]  %s\"%s\"  ch%d  %ddBm  %s\n", match ? ">> " : "   ",
                      WiFi.SSID(i).c_str(), WiFi.channel(i), WiFi.RSSI(i),
                      authName(WiFi.encryptionType(i)));
    }
    if (highlight && highlight[0] && !found) {
        Serial.println("[Clock] The configured SSID was NOT seen: check spelling/case, "
                       "hidden network, or 5 GHz-only (ESP32 supports 2.4 GHz only).");
    }
    WiFi.scanDelete();
}

void stopWifi() {
    PhoneStatusBle::setAdvertisingPaused(false);
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
    state = SyncState::Idle;
}

void finishAttempt(bool ok) {
    stopWifi();
    nextAttemptAt = millis() + (ok ? RESYNC_INTERVAL : RETRY_INTERVAL);
    Serial.printf("[Clock] sync %s\n", ok ? "OK" : "FAILED (will retry)");
}

bool wifiConfigured() { return ssid[0] != '\0'; }

void startAttempt() {
    forceSyncRequested = false;
    // BLE advertising competes with Wi-Fi for the single radio and can make the
    // Wi-Fi handshake time out (AUTH_EXPIRE); keep BLE quiet during the sync.
    PhoneStatusBle::setAdvertisingPaused(true);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.begin(ssid, password);
    WiFi.setTxPower(WIFI_POWER_11dBm);  // very close/strong AP: avoid overdriving the receiver
    state = SyncState::Connecting;
    stateStartedAt = millis();
    lastProgressLogAt = stateStartedAt;
    lastDisconnectReason = 0;
    Serial.printf("[Clock] connecting to Wi-Fi \"%s\" for time sync\n", ssid);
}

void savePrefs() {
    if (!prefsReady) return;
    prefs.putShort("off", offsetMinutes);
    prefs.putBool("auto", autoSync);
}

} // namespace

void begin() {
    prefsReady = prefs.begin("clock", false);
    if (prefsReady) {
        offsetMinutes = prefs.getShort("off", 0);
        autoSync = prefs.getBool("auto", true);
        prefs.getString("ssid", ssid, sizeof(ssid));
        prefs.getString("pass", password, sizeof(password));
    }
    nextAttemptAt = millis() + FIRST_SYNC_DELAY;
    WiFi.persistent(false);
    WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) {
        lastDisconnectReason = info.wifi_sta_disconnected.reason;
    }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

void update() {
    const uint32_t now = millis();
    switch (state) {
        case SyncState::Idle:
            if ((autoSync || forceSyncRequested) && wifiConfigured() &&
                static_cast<int32_t>(now - nextAttemptAt) >= 0) {
                startAttempt();
            }
            break;
        case SyncState::Connecting:
            if (now - lastProgressLogAt >= 5000UL) {
                lastProgressLogAt = now;
                Serial.printf("[Clock] connecting... status=%s reason=%u %s\n",
                              statusName(WiFi.status()), static_cast<unsigned>(lastDisconnectReason),
                              reasonName(lastDisconnectReason));
            }
            if (WiFi.status() == WL_CONNECTED) {
                Serial.printf("[Clock] Wi-Fi connected, IP %s - waiting for NTP\n",
                              WiFi.localIP().toString().c_str());
                configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
                state = SyncState::WaitingNtp;
                stateStartedAt = now;
            } else if (now - stateStartedAt > CONNECT_TIMEOUT) {
                const wl_status_t st = WiFi.status();
                Serial.printf("[Clock] connect failed: status=%d %s, last disconnect reason=%u %s\n",
                              static_cast<int>(st), statusName(st),
                              static_cast<unsigned>(lastDisconnectReason),
                              reasonName(lastDisconnectReason));
                scanAndReport(ssid);
                finishAttempt(false);
            }
            break;
        case SyncState::WaitingNtp:
            if (time(nullptr) >= MIN_VALID_EPOCH) {
                clockValid = true;
                synced = true;
                finishAttempt(true);
            } else if (now - stateStartedAt > NTP_TIMEOUT) {
                finishAttempt(false);
            }
            break;
    }
}

bool getHourMinute(uint8_t& hour, uint8_t& minute) {
    if (!clockValid) return false;
    const time_t local = localEpoch();
    tm parts{};
    gmtime_r(&local, &parts);
    hour = static_cast<uint8_t>(parts.tm_hour);
    minute = static_cast<uint8_t>(parts.tm_min);
    return true;
}

bool isValid() { return clockValid; }
bool wasSynced() { return synced; }

void adjustHour(int32_t steps) {
    uint8_t h = 12, m = 0;
    if (!getHourMinute(h, m)) { h = 12; m = 0; }
    h = static_cast<uint8_t>(((static_cast<int32_t>(h) + steps) % 24 + 24) % 24);
    setLocalHourMinute(h, m);
}

void adjustMinute(int32_t steps) {
    uint8_t h = 12, m = 0;
    if (!getHourMinute(h, m)) { h = 12; m = 0; }
    m = static_cast<uint8_t>(((static_cast<int32_t>(m) + steps) % 60 + 60) % 60);
    setLocalHourMinute(h, m);
}

int16_t utcOffsetMinutes() { return offsetMinutes; }

void adjustUtcOffset(int32_t halfHourSteps) {
    int32_t next = static_cast<int32_t>(offsetMinutes) + halfHourSteps * 30;
    if (next < -720) next = -720;
    if (next > 840) next = 840;
    offsetMinutes = static_cast<int16_t>(next);
    savePrefs();
}

bool autoSyncEnabled() { return autoSync; }

void setAutoSync(bool enabled) {
    autoSync = enabled;
    savePrefs();
    if (enabled) nextAttemptAt = millis();  // sync soon after switching on
}

bool handleSerialLine(const char* line) {
    if (line == nullptr) return false;
    if (strncasecmp(line, "wifi set ", 9) == 0) {
        const char* body = line + 9;
        const char* bar = strchr(body, '|');
        const size_t ssidLen = bar ? static_cast<size_t>(bar - body) : strlen(body);
        const char* pass = bar ? bar + 1 : "";
        if (ssidLen == 0 || ssidLen > 32 || strlen(pass) > 64) {
            Serial.println("[Clock] Usage: wifi set <ssid>|<password>  (ssid 1-32, password up to 64 chars)");
            return true;
        }
        memcpy(ssid, body, ssidLen);
        ssid[ssidLen] = '\0';
        strncpy(password, pass, sizeof(password) - 1);
        password[sizeof(password) - 1] = '\0';
        if (prefsReady) {
            prefs.putString("ssid", ssid);
            prefs.putString("pass", password);
        }
        forceSyncRequested = true;
        nextAttemptAt = millis();
        Serial.printf("[Clock] Wi-Fi saved: \"%s\". Syncing now.\n", ssid);
        return true;
    }
    if (strncasecmp(line, "wifi clear", 10) == 0) {
        ssid[0] = '\0';
        password[0] = '\0';
        if (prefsReady) { prefs.remove("ssid"); prefs.remove("pass"); }
        if (state != SyncState::Idle) stopWifi();
        Serial.println("[Clock] Wi-Fi credentials removed.");
        return true;
    }
    if (strncasecmp(line, "wifi scan", 9) == 0) {
        if (state != SyncState::Idle) {
            Serial.println("[Clock] Busy: a sync attempt is running. Wait for its result, then scan.");
            return true;
        }
        scanAndReport(ssid);
        WiFi.mode(WIFI_OFF);
        return true;
    }
    if (strncasecmp(line, "wifi status", 11) == 0 || strncasecmp(line, "time status", 11) == 0) {
        uint8_t h = 0, m = 0;
        const bool ok = getHourMinute(h, m);
        Serial.printf("[Clock] time=%s%02u:%02u utcOffset=%+d min autoSync=%s wifi=%s synced=%s\n",
                      ok ? "" : "(not set) ", h, m, offsetMinutes, autoSync ? "ON" : "OFF",
                      wifiConfigured() ? ssid : "(none)", synced ? "yes" : "no");
        return true;
    }
    if (strncasecmp(line, "time sync", 9) == 0) {
        if (!wifiConfigured()) {
            Serial.println("[Clock] No Wi-Fi configured. Use: wifi set <ssid>|<password>");
        } else if (state != SyncState::Idle) {
            Serial.println("[Clock] A sync attempt is already running.");
        } else {
            forceSyncRequested = true;
            nextAttemptAt = millis();
            Serial.println("[Clock] Sync requested.");
        }
        return true;
    }
    return false;
}

} // namespace InternalClock
