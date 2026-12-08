#pragma once
// I2S RX (from Classic, S3 = slave) and I2S TX (to PCM5102A, S3 = master).
// Passthrough for now. DSP hook is marked in i2s_audio.cpp.

#include <Arduino.h>

namespace I2sAudio {

// Start RX on I2S_NUM_0 (slave) and TX on I2S_NUM_1 (master) and the pump task.
bool begin();

// Stats for the status command.
uint32_t rxBytes();
uint32_t txBytes();
uint32_t underruns();

} // namespace I2sAudio
