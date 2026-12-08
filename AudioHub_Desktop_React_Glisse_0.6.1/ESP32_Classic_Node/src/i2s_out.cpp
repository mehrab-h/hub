#include "i2s_out.h"

#include "driver/i2s.h"

namespace {

constexpr i2s_port_t PORT = I2S_NUM_0;
constexpr TickType_t WRITE_TIMEOUT = pdMS_TO_TICKS(10);

bool installed = false;
uint32_t dropped = 0;

} // namespace

namespace I2sOut {

bool begin(int bclkPin, int lrckPin, int doutPin, uint32_t sampleRate) {
    if (installed) {
        return true;
    }

    i2s_config_t config = {};
    config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
    config.sample_rate = sampleRate;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    config.dma_buf_count = 8;
    config.dma_buf_len = 256;
    config.use_apll = false;
    config.tx_desc_auto_clear = true;
    config.fixed_mclk = 0;

    if (i2s_driver_install(PORT, &config, 0, nullptr) != ESP_OK) {
        Serial.println("[I2S-TX] driver install failed");
        return false;
    }

    i2s_pin_config_t pins = {};
    pins.mck_io_num = I2S_PIN_NO_CHANGE;
    pins.bck_io_num = bclkPin;
    pins.ws_io_num = lrckPin;
    pins.data_out_num = doutPin;
    pins.data_in_num = I2S_PIN_NO_CHANGE;

    if (i2s_set_pin(PORT, &pins) != ESP_OK) {
        Serial.println("[I2S-TX] pin config failed");
        return false;
    }

    installed = true;
    Serial.printf("[I2S-TX] ready | BCLK=%d LRCK=%d DOUT=%d | %lu Hz\n",
                  bclkPin, lrckPin, doutPin, static_cast<unsigned long>(sampleRate));
    return true;
}

size_t write(const uint8_t* data, size_t length) {
    if (!installed || data == nullptr || length == 0) {
        return 0;
    }

    size_t written = 0;
    i2s_write(PORT, data, length, &written, WRITE_TIMEOUT);

    if (written < length) {
        dropped += static_cast<uint32_t>(length - written);
    }

    return written;
}

void setSampleRate(uint32_t sampleRate) {
    if (!installed || sampleRate < 8000) {
        return;
    }

    i2s_set_clk(PORT, sampleRate, I2S_BITS_PER_SAMPLE_16BIT, I2S_CHANNEL_STEREO);
}

uint32_t droppedBytes() {
    return dropped;
}

} // namespace I2sOut
