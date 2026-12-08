#pragma once

namespace PhoneStatusBle {

// Starts a small BLE GATT service used only for phone status (battery + local time).
// The A2DP audio connection remains on the Classic ESP32 node.
bool begin();
void update();
bool isConnected();
// Stops/starts BLE advertising. Used so Wi-Fi gets the radio to itself while it syncs the clock.
void setAdvertisingPaused(bool paused);

} // namespace PhoneStatusBle
