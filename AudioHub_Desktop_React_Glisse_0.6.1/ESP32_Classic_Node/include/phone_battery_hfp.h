#pragma once
#include <stdint.h>

// Phone battery over the existing Bluetooth link (HFP Hands-Free client).
// The phone (Audio Gateway) reports its battery as a 0..5 indicator. This module
// only listens to that indicator: it never carries call audio and it hands any
// call-audio (SCO) link straight back to the phone.
namespace PhoneBatteryHfp {

void begin();                          // call once after the A2DP sink has started
void update();                         // call from loop()
void onA2dpConnected(const uint8_t* peerAddress);  // 6-byte BD_ADDR of the phone
void onA2dpDisconnected();

// -1 = unknown / not connected, otherwise 0..5 (HFP battery charge indicator).
int8_t getLevel();

} // namespace PhoneBatteryHfp
