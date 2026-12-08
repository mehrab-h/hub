#include "phone_battery_hfp.h"

#include <Arduino.h>
#include <atomic>
#include <string.h>

#include "config.h"

#if AH_ENABLE_HFP_BATTERY && __has_include(<esp_hf_client_api.h>)
#include <esp_hf_client_api.h>
#define AH_HFP_ACTIVE 1
#else
#define AH_HFP_ACTIVE 0
#endif

namespace PhoneBatteryHfp {

#if AH_HFP_ACTIVE
namespace {

constexpr uint32_t INIT_SETTLE_MS = 1500;
constexpr uint32_t CONNECT_RETRY_MS = 8000;

std::atomic<int8_t> batteryLevel{-1};
std::atomic<bool> slcConnected{false};
std::atomic<bool> peerValid{false};
std::atomic<bool> audioReleasePending{false};
volatile uint8_t peerAddress[6] = {};
volatile uint8_t audioPeerAddress[6] = {};
bool started = false;
uint32_t startedAt = 0;
uint32_t lastConnectTryAt = 0;

// Runs in the Bluetooth task: only store values here, never block.
void hfClientCallback(esp_hf_client_cb_event_t event, esp_hf_client_cb_param_t* param) {
    if (param == nullptr) return;
    switch (event) {
        case ESP_HF_CLIENT_CONNECTION_STATE_EVT:
            if (param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_SLC_CONNECTED) {
                slcConnected.store(true);
            } else if (param->conn_stat.state == ESP_HF_CLIENT_CONNECTION_STATE_DISCONNECTED) {
                slcConnected.store(false);
                batteryLevel.store(-1);
            }
            break;

        case ESP_HF_CLIENT_CIND_BATTERY_LEVEL_EVT: {
            const int value = param->battery_level.value;  // 0..5
            batteryLevel.store(static_cast<int8_t>(value < 0 ? 0 : (value > 5 ? 5 : value)));
            break;
        }

        case ESP_HF_CLIENT_AUDIO_STATE_EVT:
            // This device has no call-audio path. If the phone moves call audio
            // here, give it back so calls keep playing on the phone.
            if (param->audio_stat.state != ESP_HF_CLIENT_AUDIO_STATE_DISCONNECTED) {
                for (int i = 0; i < 6; ++i) audioPeerAddress[i] = param->audio_stat.remote_bda[i];
                audioReleasePending.store(true);
            }
            break;

        default:
            break;
    }
}

} // namespace

void begin() {
    if (started) return;
    esp_err_t result = esp_hf_client_register_callback(hfClientCallback);
    if (result == ESP_OK) result = esp_hf_client_init();
    started = (result == ESP_OK);
    startedAt = millis();
    Serial.printf("[Phone Battery] HFP client %s\n", started ? "READY" : "FAILED");
}

void update() {
    if (!started) return;
    const uint32_t now = millis();

    if (audioReleasePending.exchange(false)) {
        esp_bd_addr_t address;
        for (int i = 0; i < 6; ++i) address[i] = audioPeerAddress[i];
        esp_hf_client_disconnect_audio(address);
    }

    // Most phones open HFP themselves; if not, ask for it once A2DP is up.
    if (peerValid.load() && !slcConnected.load() &&
        now - startedAt >= INIT_SETTLE_MS && now - lastConnectTryAt >= CONNECT_RETRY_MS) {
        lastConnectTryAt = now;
        esp_bd_addr_t address;
        for (int i = 0; i < 6; ++i) address[i] = peerAddress[i];
        esp_hf_client_connect(address);
    }
}

void onA2dpConnected(const uint8_t* address) {
    if (address == nullptr) return;
    for (int i = 0; i < 6; ++i) peerAddress[i] = address[i];
    lastConnectTryAt = 0;
    peerValid.store(true);
}

void onA2dpDisconnected() {
    peerValid.store(false);
    batteryLevel.store(-1);
}

int8_t getLevel() { return batteryLevel.load(); }

#else  // HFP disabled or header unavailable: keep the API, report "unknown".

void begin() {
    Serial.println("[Phone Battery] HFP disabled in this build");
}
void update() {}
void onA2dpConnected(const uint8_t*) {}
void onA2dpDisconnected() {}
int8_t getLevel() { return -1; }

#endif

} // namespace PhoneBatteryHfp
