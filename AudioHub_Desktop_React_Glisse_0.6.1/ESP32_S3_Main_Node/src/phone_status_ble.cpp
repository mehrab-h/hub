#include "phone_status_ble.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <string>

#include "display_engine.h"

namespace {
constexpr char BLE_DEVICE_NAME[] = "Audio Hub Status";
constexpr char PHONE_STATUS_SERVICE_UUID[] = "8f4e3a10-6f7a-4db8-ae89-9d6cb2f0a100";
constexpr char PHONE_STATUS_CHAR_UUID[]    = "8f4e3a10-6f7a-4db8-ae89-9d6cb2f0a101";
constexpr uint8_t PHONE_STATUS_PACKET_VERSION = 1;

portMUX_TYPE statusMux = portMUX_INITIALIZER_UNLOCKED;
bool serviceReady = false;
bool phoneConnected = false;
bool pendingStatusReady = false;
volatile bool advertisingPaused = false;
DisplayEngine::PhoneStatus pendingStatus{};

class PhoneStatusCharacteristicCallbacks final : public BLECharacteristicCallbacks {
    void onWrite(BLECharacteristic* characteristic) override {
        if (characteristic == nullptr) return;
        const std::string value = characteristic->getValue();
        if (value.size() != 4) return;
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(value.data());
        if (bytes[0] != PHONE_STATUS_PACKET_VERSION || bytes[1] > 100 ||
            bytes[2] > 23 || bytes[3] > 59) {
            return;
        }

        DisplayEngine::PhoneStatus next{};
        next.available = true;
        next.batteryPercent = bytes[1];
        next.hour = bytes[2];
        next.minute = bytes[3];
        next.receivedAtMs = millis();

        // BLE callbacks run outside the UI loop. Hand off a small value snapshot;
        // the display is updated only by PhoneStatusBle::update() on the main task.
        portENTER_CRITICAL(&statusMux);
        pendingStatus = next;
        pendingStatusReady = true;
        portEXIT_CRITICAL(&statusMux);
    }
};

class PhoneStatusServerCallbacks final : public BLEServerCallbacks {
    void onConnect(BLEServer*) override {
        portENTER_CRITICAL(&statusMux);
        phoneConnected = true;
        portEXIT_CRITICAL(&statusMux);
    }

    void onDisconnect(BLEServer*) override {
        portENTER_CRITICAL(&statusMux);
        phoneConnected = false;
        pendingStatus = DisplayEngine::PhoneStatus{};
        pendingStatusReady = true;
        portEXIT_CRITICAL(&statusMux);
        // Re-advertise so the companion app can reconnect after the phone sleeps.
        if (!advertisingPaused) BLEDevice::startAdvertising();
    }
};
} // namespace

namespace PhoneStatusBle {

bool begin() {
    if (serviceReady) return true;

    BLEDevice::init(BLE_DEVICE_NAME);
    BLEDevice::setPower(ESP_PWR_LVL_P6);

    BLEServer* server = BLEDevice::createServer();
    if (server == nullptr) return false;
    server->setCallbacks(new PhoneStatusServerCallbacks());

    BLEService* service = server->createService(PHONE_STATUS_SERVICE_UUID);
    if (service == nullptr) return false;

    BLECharacteristic* characteristic = service->createCharacteristic(
        PHONE_STATUS_CHAR_UUID,
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
    );
    if (characteristic == nullptr) return false;
    characteristic->setCallbacks(new PhoneStatusCharacteristicCallbacks());

    service->start();
    BLEAdvertising* advertising = BLEDevice::getAdvertising();
    advertising->addServiceUUID(PHONE_STATUS_SERVICE_UUID);
    advertising->setScanResponse(true);
    BLEDevice::startAdvertising();

    serviceReady = true;
    Serial.printf("[Phone BLE] READY name=\"%s\" service=%s char=%s\n",
                  BLE_DEVICE_NAME, PHONE_STATUS_SERVICE_UUID, PHONE_STATUS_CHAR_UUID);
    return true;
}

void update() {
    DisplayEngine::PhoneStatus next{};
    bool hasPending = false;
    portENTER_CRITICAL(&statusMux);
    if (pendingStatusReady) {
        next = pendingStatus;
        pendingStatusReady = false;
        hasPending = true;
    }
    portEXIT_CRITICAL(&statusMux);

    if (hasPending) DisplayEngine::setPhoneStatus(next);
}

void setAdvertisingPaused(bool paused) {
    if (!serviceReady) { advertisingPaused = paused; return; }
    if (paused == advertisingPaused) return;
    advertisingPaused = paused;
    if (paused) {
        BLEDevice::getAdvertising()->stop();
    } else if (!isConnected()) {
        BLEDevice::startAdvertising();
    }
}

bool isConnected() {
    bool connected;
    portENTER_CRITICAL(&statusMux);
    connected = phoneConnected;
    portEXIT_CRITICAL(&statusMux);
    return connected;
}

} // namespace PhoneStatusBle
