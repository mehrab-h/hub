#include "i2s_audio.h"

#include "driver/i2s.h"
#include "board_config.h"

namespace {

constexpr i2s_port_t RX_PORT = I2S_NUM_0;   // from Classic
constexpr i2s_port_t TX_PORT = I2S_NUM_1;   // to PCM5102A
constexpr size_t CHUNK = 512;               // bytes per pump step

uint32_t rxTotal = 0;
uint32_t txTotal = 0;
uint32_t underrunCount = 0;
bool started = false;

// DSP hook: process interleaved 16-bit stereo in place.
// Replace the body with the DSP chain (EQ, crossover, etc.) later.
void dspProcess(int16_t* samples, size_t sampleCount) {
    (void)samples;
    (void)sampleCount;
}

void pumpTask(void*) {
    static uint8_t buffer[CHUNK];

    for (;;) {
        size_t bytesRead = 0;
        i2s_read(RX_PORT, buffer, CHUNK, &bytesRead, pdMS_TO_TICKS(20));

        if (bytesRead == 0) {
            underrunCount++;
            continue;
        }

        rxTotal += bytesRead;

        dspProcess(reinterpret_cast<int16_t*>(buffer), bytesRead / sizeof(int16_t));

        size_t bytesWritten = 0;
        i2s_write(TX_PORT, buffer, bytesRead, &bytesWritten, pdMS_TO_TICKS(20));
        txTotal += bytesWritten;
    }
}

bool installRx() {
    i2s_config_t config = {};
    config.mode = static_cast<i2s_mode_t>(I2S_MODE_SLAVE | I2S_MODE_RX);
    config.sample_rate = AHConfig::AUDIO_SAMPLE_RATE;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    config.dma_buf_count = 8;
    config.dma_buf_len = 256;
    config.use_apll = false;
    config.tx_desc_auto_clear = false;
    config.fixed_mclk = 0;

    if (i2s_driver_install(RX_PORT, &config, 0, nullptr) != ESP_OK) {
        return false;
    }

    i2s_pin_config_t pins = {};
    pins.mck_io_num = I2S_PIN_NO_CHANGE;
    pins.bck_io_num = AHConfig::PIN_I2S_IN_BCLK;
    pins.ws_io_num = AHConfig::PIN_I2S_IN_LRCLK;
    pins.data_out_num = I2S_PIN_NO_CHANGE;
    pins.data_in_num = AHConfig::PIN_I2S_IN_DATA;

    return i2s_set_pin(RX_PORT, &pins) == ESP_OK;
}

bool installTx() {
    i2s_config_t config = {};
    config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
    config.sample_rate = AHConfig::AUDIO_SAMPLE_RATE;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    config.dma_buf_count = 8;
    config.dma_buf_len = 256;
    config.use_apll = false;
    config.tx_desc_auto_clear = true;
    config.fixed_mclk = 0;

    if (i2s_driver_install(TX_PORT, &config, 0, nullptr) != ESP_OK) {
        return false;
    }

    i2s_pin_config_t pins = {};
    pins.mck_io_num = I2S_PIN_NO_CHANGE;
    pins.bck_io_num = AHConfig::PIN_DAC_BCK;
    pins.ws_io_num = AHConfig::PIN_DAC_LRCK;
    pins.data_out_num = AHConfig::PIN_DAC_DIN;
    pins.data_in_num = I2S_PIN_NO_CHANGE;

    return i2s_set_pin(TX_PORT, &pins) == ESP_OK;
}

} // namespace

namespace I2sAudio {

bool begin() {
    if (started) {
        return true;
    }

    if (!AHConfig::ENABLE_I2S_INPUT || !AHConfig::ENABLE_I2S_OUTPUT) {
        Serial.println("[I2S] Disabled in board_config (ENABLE_I2S_INPUT / ENABLE_I2S_OUTPUT).");
        return false;
    }

    if (!installRx()) {
        Serial.println("[I2S] RX (from Classic) install failed.");
        return false;
    }

    if (!installTx()) {
        Serial.println("[I2S] TX (to DAC) install failed.");
        return false;
    }

    xTaskCreatePinnedToCore(pumpTask, "i2s_pump", 4096, nullptr, 5, nullptr, 1);

    started = true;
    Serial.printf("[I2S] RX slave ready | BCLK=%d LRCK=%d DIN=%d\n",
                  AHConfig::PIN_I2S_IN_BCLK,
                  AHConfig::PIN_I2S_IN_LRCLK,
                  AHConfig::PIN_I2S_IN_DATA);
    Serial.printf("[I2S] TX master ready | BCK=%d LRCK=%d DIN=%d (PCM5102A)\n",
                  AHConfig::PIN_DAC_BCK,
                  AHConfig::PIN_DAC_LRCK,
                  AHConfig::PIN_DAC_DIN);
    return true;
}

uint32_t rxBytes() { return rxTotal; }
uint32_t txBytes() { return txTotal; }
uint32_t underruns() { return underrunCount; }

} // namespace I2sAudio
