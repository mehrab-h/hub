
#include "bluetooth_audio.h"

#include "audio_state_manager.h"
#include "config.h"
#include "metadata_text_normalizer.h"
#include "rgb_driver.h"

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY
#include "audio_buffer.h"
#include "audio_output_engine.h"
#include "audio_format_manager.h"
#include "audio_format_converter.h"
#include "audio_dsp_engine.h"
#include "audio_routing_engine.h"
#endif

#include <atomic>
#include <stdlib.h>
#include <stdint.h>
#include <BluetoothA2DPSink.h>
#include <esp_avrc_api.h>
#include "phone_battery_hfp.h"
#include <string.h>

namespace {

    // The ESP32-A2DP library owns AVRCP callback registration. A derived sink
    // intercepts only the two IDF Cover Art events and forwards all ordinary
    // AVRCP events to the library's existing handler.
    class AudioHubA2DPSink : public BluetoothA2DPSink {
    protected:
        void app_rc_ct_callback(esp_avrc_ct_cb_event_t event,
                                esp_avrc_ct_cb_param_t* param) override;
    };

    AudioHubA2DPSink a2dpSink;
    // Current AVRCP seek key. A2DP fast_forward()/rewind() in ESP32-A2DP
    // v1.8.12 emits a fixed 100ms press followed by release; the Music Player
    // uses explicit press/release so rotary seek can remain active while turning.
    std::atomic<uint8_t> activeSeekCommand(0);
    uint8_t nextSeekTransactionLabel = 0;

    uint8_t takeSeekTransactionLabel() {
        // ESP-IDF reserves transaction labels 14 and 15 for internal use.
        const uint8_t label = nextSeekTransactionLabel;
        nextSeekTransactionLabel = static_cast<uint8_t>((nextSeekTransactionLabel + 1U) % 14U);
        return label;
    }

    esp_err_t sendSeekPassthrough(uint8_t command, uint8_t state) {
        return esp_avrc_ct_send_passthrough_cmd(
            takeSeekTransactionLabel(), command, state);
    }

    bool bluetoothStarted = false;

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY
    bool audioBufferReady = false;
#endif

    std::atomic<uint32_t> activeSampleRate(44100);

    // One-pole low-pass state for the RGB bass envelope. The A2DP stream
    // callback is the sole writer; the lighting loop consumes only the
    // resulting 8-bit level through RgbDriver's atomic mailbox.
    int32_t rgbBassLowPass = 0;
    std::atomic<bool> rgbEnvelopeResetRequested(false);

    void updateRgbAudioEnvelope(const uint8_t* data, uint32_t length) {
        if (!AHConfig::ENABLE_RGB || data == nullptr || length < 4U) return;
        if (rgbEnvelopeResetRequested.exchange(false, std::memory_order_relaxed)) {
            rgbBassLowPass = 0;
        }

        uint64_t magnitudeSum = 0;
        uint32_t samples = 0;
        for (uint32_t offset = 0; offset + 3U < length; offset += 4U) {
            const uint16_t leftBits = static_cast<uint16_t>(data[offset]) |
                (static_cast<uint16_t>(data[offset + 1U]) << 8U);
            const uint16_t rightBits = static_cast<uint16_t>(data[offset + 2U]) |
                (static_cast<uint16_t>(data[offset + 3U]) << 8U);
            const int32_t left = static_cast<int16_t>(leftBits);
            const int32_t right = static_cast<int16_t>(rightBits);
            const int32_t mono = (left + right) / 2;

            const int32_t filterDifference = mono - rgbBassLowPass;
            int32_t filterStep = filterDifference / 32;
            // Avoid an integer-division dead band that could leave a residual
            // light level after the music becomes silent.
            if (filterStep == 0 && filterDifference != 0) {
                filterStep = filterDifference > 0 ? 1 : -1;
            }
            rgbBassLowPass += filterStep;
            magnitudeSum += static_cast<uint32_t>(rgbBassLowPass < 0
                ? -rgbBassLowPass : rgbBassLowPass);
            ++samples;
        }

        if (samples == 0) return;
        const uint32_t averageMagnitude = static_cast<uint32_t>(magnitudeSum / samples);
        const uint32_t scaled = averageMagnitude * 255U / 7000U;
        RgbDriver::setAudioLevel(static_cast<uint8_t>(scaled > 255U ? 255U : scaled));
    }
    std::atomic<uint32_t> totalAudioBytes(0);
    std::atomic<uint32_t> totalReceivedPcmFrames(0);

    volatile bool avrcConnected = false;

    volatile bool pendingPlayback = false;
    volatile uint8_t pendingPlaybackValue = 0xFF;

    volatile bool pendingVolume = false;
    volatile int pendingVolumeValue = -1;

    volatile bool pendingTrack = false;
    volatile uint32_t pendingTrackValue = 0;

    volatile bool pendingTitle = false;
    volatile bool pendingArtist = false;
    volatile bool pendingAlbum = false;

    volatile bool pendingDuration = false;
    volatile uint32_t pendingDurationValue = 0;

    volatile bool pendingPosition = false;
    volatile uint32_t pendingPositionValue = 0;

    char titleBuffer[64] = {0};
    char artistBuffer[64] = {0};
    char albumBuffer[64] = {0};
    char genreBuffer[40] = {0};
    char previousTitle[64] = {0};
    uint16_t currentTrackNumber = 0;
    uint16_t currentTotalTracks = 0;
    volatile bool pendingTotalTracks = false;
    volatile uint32_t pendingTotalTracksValue = 0;
    volatile bool pendingGenre = false;
    portMUX_TYPE metadataMux = portMUX_INITIALIZER_UNLOCKED;

    // Bounded single-image buffer for AVRCP Cover Art. The BT callback only
    // copies incoming bytes; UART transmission is performed by the main loop.
    uint8_t coverArtBuffer[BluetoothAudio::MAX_COVER_ART_BYTES] = {};
    portMUX_TYPE coverArtMux = portMUX_INITIALIZER_UNLOCKED;
    volatile bool coverArtPeerSupports = false;
    volatile bool coverArtConnected = false;
    volatile bool coverArtReceiving = false;
    volatile bool coverArtFinalReceived = false;
    volatile bool coverArtOverflow = false;
    volatile bool coverArtReady = false;
    volatile bool coverArtHandleValid = false;
    bool coverArtConnectAttempted = false;
    bool coverArtFetchRequested = false;
    uint32_t coverArtConnectRetryAt = 0;
    uint32_t coverArtFetchRetryAt = 0;
    uint32_t coverArtRequestAt = 0;
    uint32_t coverArtHandleAtMs = 0;
    uint8_t coverArtHandle[ESP_AVRC_CA_IMAGE_HANDLE_LEN] = {};
    uint32_t coverArtBytesReceived = 0;
    uint32_t coverArtGeneration = 0;
    uint32_t coverArtCrc = 0;
    uint32_t coverArtTrackEpoch = 0;


    uint8_t currentPlaybackValue = 0xFF;

    int16_t currentVolumePercent = -1;

    uint32_t currentPositionMs = 0;
    uint32_t currentDurationMs = 0;
    uint32_t positionUpdatedAtMs = 0;

    BluetoothAudio::PositionSource currentPositionSource =
        BluetoothAudio::PositionSource::Unknown;

    uint32_t positionBaseFrames = 0;
    uint32_t positionBaseMs = 0;
    uint32_t positionBaseSampleRate = 44100;

    // --------------------------------------------------------
    // PCM CLOCK
    // --------------------------------------------------------

    uint32_t getReceivedPcmFrames() {

        return totalReceivedPcmFrames.load(
            std::memory_order_relaxed
        );
    }

    uint32_t getActiveSampleRate() {

#if defined(AH_GRAPHICS_ONLY) && AH_GRAPHICS_ONLY

        const uint32_t rate =
            activeSampleRate.load(std::memory_order_relaxed);

        return rate >= 8000 ? rate : 44100;

#else

        const AudioFormatManager::Format format =
            AudioFormatManager::getFormat();

        return (
            format.isKnown &&
            format.sampleRate >= 8000
        )
            ? format.sampleRate
            : 44100;

#endif
    }

    void rebaseStreamClock() {

        positionBaseFrames = getReceivedPcmFrames();
        positionBaseMs = currentPositionMs;
        positionBaseSampleRate = getActiveSampleRate();
    }

    void updatePositionFromStreamClock() {

        if (currentPlaybackValue != 1) {
            return;
        }

        const uint32_t framesNow =
            getReceivedPcmFrames();

        const uint32_t elapsedFrames =
            framesNow - positionBaseFrames;

        const uint32_t sampleRate =
            positionBaseSampleRate > 0
                ? positionBaseSampleRate
                : getActiveSampleRate();

        const uint64_t elapsedMs =
            (
                static_cast<uint64_t>(elapsedFrames) *
                1000ULL
            ) / sampleRate;

        uint64_t estimatedPosition =
            static_cast<uint64_t>(positionBaseMs) +
            elapsedMs;

        if (
            currentDurationMs > 0 &&
            estimatedPosition > currentDurationMs
        ) {
            estimatedPosition = currentDurationMs;
        }

        currentPositionMs =
            static_cast<uint32_t>(estimatedPosition);

        positionUpdatedAtMs = millis();

        currentPositionSource =
            BluetoothAudio::PositionSource::AudioStreamClock;

        const uint32_t activeRate = getActiveSampleRate();

        if (activeRate != positionBaseSampleRate) {

            positionBaseFrames = framesNow;
            positionBaseMs = currentPositionMs;
            positionBaseSampleRate = activeRate;
        }
    }

    // --------------------------------------------------------
    // SAMPLE RATE
    // --------------------------------------------------------

    void onSampleRateChanged(uint16_t sampleRate) {

        if (sampleRate < 8000) {
            return;
        }

        activeSampleRate.store(
            sampleRate,
            std::memory_order_relaxed
        );

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY

        AudioFormatManager::setNegotiatedFormat(
            sampleRate,
            a2dpSink.channels()
        );

#else

        Serial.printf(
            "[Bluetooth Audio] Source sample rate: %u Hz "
            "(graphics profile; PCM discarded)\n",
            static_cast<unsigned int>(sampleRate)
        );

#endif
    }

    // --------------------------------------------------------
    // AUDIO DATA
    // --------------------------------------------------------

    void onAudioDataReceived(
        const uint8_t* data,
        uint32_t len
    ) {

        totalAudioBytes.fetch_add(
            len,
            std::memory_order_relaxed
        );

        if (!data || len == 0) {
            return;
        }

#if defined(AH_GRAPHICS_ONLY) && AH_GRAPHICS_ONLY

        constexpr uint8_t bytesPerFrame = 4;

#else

        const AudioFormatManager::Format format =
            AudioFormatManager::getFormat();

        const uint8_t bytesPerFrame =
            format.bytesPerFrame > 0
                ? format.bytesPerFrame
                : 4;

#endif

        totalReceivedPcmFrames.fetch_add(
            len / bytesPerFrame,
            std::memory_order_relaxed
        );

        // The PCM callback remains active in the graphics-only profile. We
        // inspect only a low-cost bass envelope here; the audio samples are
        // still discarded and are never copied into an audio-output buffer.
        updateRgbAudioEnvelope(data, len);

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY

        if (audioBufferReady) {
            AudioBuffer::write(data, len);
        }

#endif
    }

    // --------------------------------------------------------
    // CONNECTION CALLBACKS
    // --------------------------------------------------------

    void onConnectionStateChanged(
        esp_a2d_connection_state_t state,
        void*
    ) {

        Serial.printf(
            "[Bluetooth Audio] A2DP: %s\n",
            a2dpSink.to_str(state)
        );
        if (state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
            PhoneBatteryHfp::onA2dpConnected(*a2dpSink.get_current_peer_address());
        } else if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
            PhoneBatteryHfp::onA2dpDisconnected();
        }
        if (state != ESP_A2D_CONNECTION_STATE_CONNECTED) {
            rgbEnvelopeResetRequested.store(true, std::memory_order_relaxed);
            RgbDriver::setAudioLevel(0);
        }
    }

    void onAvrcConnection(bool connected) {

        avrcConnected = connected;
        if (!connected) activeSeekCommand.store(0, std::memory_order_relaxed); // remote AVRCP session is gone

        Serial.printf(
            "[Bluetooth Audio] AVRCP: %s\n",
            connected ? "CONNECTED" : "DISCONNECTED"
        );

        if (connected) {

            Serial.println(
                "[AVRCP Diagnostics] Metadata callback is registered."
            );

            Serial.println(
                "[AVRCP Diagnostics] Requested metadata mask: 0xFF "
                "(standard fields plus Cover Art handle)."
            );
        }
    }

    // --------------------------------------------------------
    // AVRCP PLAYBACK CALLBACKS
    // --------------------------------------------------------

    void onPlaybackStatus(
        esp_avrc_playback_stat_t state
    ) {

        pendingPlaybackValue =
            static_cast<uint8_t>(state);

        pendingPlayback = true;
    }

    void onVolumeChanged(int volume) {

        if (volume < 0) {
            return;
        }

        pendingVolumeValue = volume;
        pendingVolume = true;
    }

    void onPlayPositionChanged(uint32_t positionMs) {

        pendingPositionValue = positionMs;
        pendingPosition = true;
    }

    // --------------------------------------------------------
    // METADATA HELPERS
    // --------------------------------------------------------

    uint32_t parseMilliseconds(const uint8_t* text) {

        if (!text) {
            return 0;
        }

        const char* value =
            reinterpret_cast<const char*>(text);

        char* end = nullptr;

        const unsigned long long parsed =
            strtoull(value, &end, 10);

        if (
            end == value ||
            *end != '\0' ||
            parsed == 0 ||
            parsed > UINT32_MAX
        ) {
            return 0;
        }

        return static_cast<uint32_t>(parsed);
    }

    void copyText(char* target, size_t capacity, const uint8_t* source) {
        if (target == nullptr || capacity == 0) return;
        MetadataTextNormalizer::normalizeUtf8(source, target, capacity);
    }

    uint32_t parseTrackNumber(const uint8_t* text) {

        if (!text) {
            return 0;
        }

        const char* value =
            reinterpret_cast<const char*>(text);

        char* end = nullptr;

        const unsigned long long parsed =
            strtoull(value, &end, 10);

        if (
            end == value ||
            *end != '\0' ||
            parsed == 0 ||
            parsed > UINT32_MAX
        ) {
            return 0;
        }

        return static_cast<uint32_t>(parsed);
    }

    void invalidateCoverArtForTrackChange() {
        portENTER_CRITICAL(&coverArtMux);
        const uint32_t now = millis();
        const bool handleIsFresh = coverArtHandleValid &&
            (now - coverArtHandleAtMs) < 1000UL;
        if (!handleIsFresh) coverArtHandleValid = false;
        else coverArtHandleAtMs = now; // restart settle time if metadata arrives out of order
        coverArtReady = false;
        coverArtReceiving = false;
        coverArtFinalReceived = false;
        coverArtOverflow = false;
        coverArtFetchRequested = false;
        coverArtBytesReceived = 0;
        ++coverArtTrackEpoch;
        portEXIT_CRITICAL(&coverArtMux);
        coverArtFetchRetryAt = 0;
    }

    void storeCoverArtHandle(const uint8_t* handle, size_t length) {
        if (handle == nullptr || length != ESP_AVRC_CA_IMAGE_HANDLE_LEN) {
            Serial.printf("[Cover Art] Rejected metadata handle length=%u (expected %u).\n",
                          static_cast<unsigned>(length),
                          static_cast<unsigned>(ESP_AVRC_CA_IMAGE_HANDLE_LEN));
            return;
        }
        portENTER_CRITICAL(&coverArtMux);
        memcpy(coverArtHandle, handle, ESP_AVRC_CA_IMAGE_HANDLE_LEN);
        coverArtHandleValid = true;
        coverArtHandleAtMs = millis();
        coverArtFetchRequested = false;
        coverArtFetchRetryAt = 0;
        coverArtReady = false;
        coverArtReceiving = false;
        coverArtFinalReceived = false;
        coverArtOverflow = false;
        coverArtBytesReceived = 0;
        portEXIT_CRITICAL(&coverArtMux);
        Serial.println("[Cover Art] 7-byte image handle captured from raw AVRCP metadata event.");
    }

    // --------------------------------------------------------
    // AVRCP METADATA CALLBACK
    // --------------------------------------------------------

    void onMetadata(
        uint8_t id,
        const uint8_t* text
    ) {

        /*
         * AVRCP metadata attribute identifiers:
         *
         * 0x01 = Title
         * 0x02 = Artist
         * 0x04 = Album
         * 0x08 = Track Number
         * 0x10 = Number of Tracks
         * 0x20 = Genre
         * 0x40 = Playing Time (milliseconds)
         *
         * These identifiers are bit values.
         * They are NOT sequential values from 1 to 7.
         */

        if (text) {

            Serial.printf(
                "[AVRCP Metadata RX] ID=0x%02X | Value=%s\n",
                static_cast<unsigned int>(id),
                reinterpret_cast<const char*>(text)
            );
        }
        else {

            Serial.printf(
                "[AVRCP Metadata RX] ID=0x%02X | Value=(null)\n",
                static_cast<unsigned int>(id)
            );
        }

        switch (id) {

            // ------------------------------------------------
            // TITLE
            // ------------------------------------------------

            case 0x01: {
                char incomingTitle[sizeof(titleBuffer)] = {};
                copyText(incomingTitle, sizeof(incomingTitle), text);
                bool newTrackTitle = false;
                portENTER_CRITICAL(&metadataMux);
                newTrackTitle = strncmp(titleBuffer, incomingTitle, sizeof(titleBuffer)) != 0;
                memcpy(titleBuffer, incomingTitle, sizeof(titleBuffer));
                if (newTrackTitle) {
                    currentTrackNumber = 0;
                    currentTotalTracks = 0;
                    genreBuffer[0] = '\0';
                }
                portEXIT_CRITICAL(&metadataMux);
                if (newTrackTitle) {
                    // Invalidate the previous image before this track's
                    // Cover Art attribute is processed.
                    invalidateCoverArtForTrackChange();
                }
                pendingTitle = true;
                break;
            }

            // ------------------------------------------------
            // ARTIST
            // ------------------------------------------------

            case 0x02: {
                char normalizedArtist[sizeof(artistBuffer)] = {};
                copyText(normalizedArtist, sizeof(normalizedArtist), text);
                portENTER_CRITICAL(&metadataMux);
                memcpy(artistBuffer, normalizedArtist, sizeof(artistBuffer));
                portEXIT_CRITICAL(&metadataMux);
                pendingArtist = true;
                break;
            }

            // ------------------------------------------------
            // ALBUM
            // ------------------------------------------------

            case 0x04: {
                char normalizedAlbum[sizeof(albumBuffer)] = {};
                copyText(normalizedAlbum, sizeof(normalizedAlbum), text);
                portENTER_CRITICAL(&metadataMux);
                memcpy(albumBuffer, normalizedAlbum, sizeof(albumBuffer));
                portEXIT_CRITICAL(&metadataMux);
                pendingAlbum = true;
                break;
            }

            // ------------------------------------------------
            // TRACK NUMBER
            // ------------------------------------------------

            case 0x08: {
                const uint32_t number = parseTrackNumber(text);
                if (number > 0 && number <= 65535) {
                    bool trackNumberChanged = false;
                    portENTER_CRITICAL(&metadataMux);
                    trackNumberChanged = currentTrackNumber != number && currentTrackNumber != 0;
                    portEXIT_CRITICAL(&metadataMux);
                    if (trackNumberChanged) invalidateCoverArtForTrackChange();
                    pendingTrackValue = number;
                    pendingTrack = true;
                }
                break;
            }

            // ------------------------------------------------
            // NUMBER OF TRACKS
            // ------------------------------------------------

            case 0x10: {
                const uint32_t number = parseTrackNumber(text);
                if (number <= 65535) {
                    pendingTotalTracksValue = number;
                    pendingTotalTracks = true;
                }
                break;
            }

            // ------------------------------------------------
            // GENRE
            // ------------------------------------------------

            case 0x20: {
                char normalizedGenre[sizeof(genreBuffer)] = {};
                copyText(normalizedGenre, sizeof(normalizedGenre), text);
                portENTER_CRITICAL(&metadataMux);
                memcpy(genreBuffer, normalizedGenre, sizeof(genreBuffer));
                portEXIT_CRITICAL(&metadataMux);
                pendingGenre = true;
                break;
            }

            // ------------------------------------------------
            // PLAYING TIME / DURATION
            // ------------------------------------------------

            case 0x40: {

                const uint32_t duration =
                    parseMilliseconds(text);

                if (duration > 0) {

                    pendingDurationValue = duration;
                    pendingDuration = true;

                    Serial.printf(
                        "[AVRCP Timing RX] Valid Playing Time: %lu ms\n",
                        static_cast<unsigned long>(duration)
                    );
                }
                else {

                    Serial.println(
                        "[AVRCP Timing RX] Playing Time received, "
                        "but its value is empty or invalid."
                    );
                }

                break;
            }

            // ------------------------------------------------
            // COVER ART IMAGE HANDLE (7-byte BIP handle)
            // ------------------------------------------------

            case ESP_AVRC_MD_ATTR_COVER_ART: {
                if (text) {
                    const size_t length = strnlen(
                        reinterpret_cast<const char*>(text),
                        ESP_AVRC_CA_IMAGE_HANDLE_LEN + 1
                    );
                    storeCoverArtHandle(text, length);
                }
                break;
            }

            // ------------------------------------------------
            // UNKNOWN ATTRIBUTE
            // ------------------------------------------------

            default: {

                Serial.printf(
                    "[AVRCP Metadata RX] Unknown attribute ID: 0x%02X\n",
                    static_cast<unsigned int>(id)
                );

                break;
            }
        }
    }


    void AudioHubA2DPSink::app_rc_ct_callback(
        esp_avrc_ct_cb_event_t event,
        esp_avrc_ct_cb_param_t* param
    ) {
#if defined(CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED) && CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED
        if (event == ESP_AVRC_CT_REMOTE_FEATURES_EVT && param != nullptr) {
            const uint32_t remoteProfileFeatures = param->rmt_feats.feat_mask;
            const uint16_t remoteTargetFeatures = param->rmt_feats.tg_feat_flag;
            // Cover Art is reported in tg_feat_flag, not the AVRCP profile feat_mask.
            const bool supported =
                (remoteTargetFeatures & ESP_AVRC_FEAT_FLAG_TG_COVER_ART) != 0;
            coverArtPeerSupports = supported;
            Serial.printf("[Cover Art] Remote profile mask=0x%08lX | TG feature flags=0x%04X | Cover Art=%s\n",
                          static_cast<unsigned long>(remoteProfileFeatures),
                          static_cast<unsigned int>(remoteTargetFeatures),
                          supported ? "YES" : "NO");
            if (!supported) {
                Serial.println("[Cover Art] Phone does not advertise the AVRCP Target Cover Art feature.");
            }
        } else if (event == ESP_AVRC_CT_METADATA_RSP_EVT && param != nullptr &&
                   param->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_COVER_ART) {
            // ESP32-A2DP does not forward attribute 0x80 through its metadata callback.
            // Capture it directly here using IDF's explicit attr_length; the handle is binary data.
            storeCoverArtHandle(param->meta_rsp.attr_text,
                                param->meta_rsp.attr_length > 0
                                    ? static_cast<size_t>(param->meta_rsp.attr_length) : 0U);
            return;
        } else if (event == ESP_AVRC_CT_COVER_ART_STATE_EVT && param != nullptr) {
            const bool connected =
                param->cover_art_state.state == ESP_AVRC_COVER_ART_CONNECTED;
            coverArtConnected = connected;
            Serial.printf("[Cover Art] OBEX state=%s\n", connected ? "CONNECTED" : "DISCONNECTED");
            if (connected) {
                Serial.println("[Cover Art] OBEX channel connected.");
            } else {
                Serial.printf("[Cover Art] OBEX channel disconnected (reason=%d).\n",
                              static_cast<int>(param->cover_art_state.reason));
            }
            if (!connected) coverArtFetchRequested = false;
            return;
        } else if (event == ESP_AVRC_CT_COVER_ART_DATA_EVT && param != nullptr) {
            const auto& data = param->cover_art_data;
            portENTER_CRITICAL(&coverArtMux);
            if (data.status == ESP_BT_STATUS_SUCCESS && coverArtReceiving && !coverArtOverflow) {
                if (data.data_len > 0) {
                    if (data.p_data != nullptr &&
                        data.data_len <= BluetoothAudio::MAX_COVER_ART_BYTES - coverArtBytesReceived) {
                        memcpy(coverArtBuffer + coverArtBytesReceived, data.p_data, data.data_len);
                        coverArtBytesReceived += data.data_len;
                    } else {
                        coverArtOverflow = true;
                        coverArtReceiving = false;
                    }
                }
                if (data.final && !coverArtOverflow) coverArtFinalReceived = true;
            } else if (data.status != ESP_BT_STATUS_SUCCESS) {
                coverArtReceiving = false;
                coverArtOverflow = true;
            }
            const bool finalChunk = data.final;
            const uint32_t bytesSoFar = coverArtBytesReceived;
            const bool failed = data.status != ESP_BT_STATUS_SUCCESS || coverArtOverflow;
            portEXIT_CRITICAL(&coverArtMux);
            if (finalChunk || failed) {
                Serial.printf("[Cover Art] Data event: bytes=%lu final=%s status=%d\n",
                              static_cast<unsigned long>(bytesSoFar),
                              finalChunk ? "YES" : "NO", static_cast<int>(data.status));
            }
            return;
        }
#endif
        // Keep ESP32-A2DP's normal connection, metadata, volume and playback handling.
        BluetoothA2DPSink::app_rc_ct_callback(event, param);
    }

    uint32_t calculateCoverArtCrc32(const uint8_t* data, size_t length) {
        uint32_t crc = 0xFFFFFFFFUL;
        for (size_t i = 0; i < length; ++i) {
            crc ^= data[i];
            for (uint8_t bit = 0; bit < 8; ++bit) {
                crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
            }
        }
        return ~crc;
    }

    void updateCoverArtPipeline() {
#if defined(CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED) && CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED
        const uint32_t now = millis();
        static uint32_t lastCoverArtDiagnosticAt = 0;
        if (now - lastCoverArtDiagnosticAt >= 5000UL) {
            lastCoverArtDiagnosticAt = now;
            bool handleValid = false;
            bool receiving = false;
            bool ready = false;
            uint32_t receivedBytes = 0;
            portENTER_CRITICAL(&coverArtMux);
            handleValid = coverArtHandleValid;
            receiving = coverArtReceiving;
            ready = coverArtReady;
            receivedBytes = coverArtBytesReceived;
            portEXIT_CRITICAL(&coverArtMux);
            Serial.printf("[Cover Art] diag: AVRCP=%s peer=%s OBEX=%s handle=%s receiving=%s ready=%s bytes=%lu\n",
                          a2dpSink.is_avrc_connected() ? "UP" : "DOWN",
                          coverArtPeerSupports ? "YES" : "NO",
                          coverArtConnected ? "UP" : "DOWN",
                          handleValid ? "YES" : "NO",
                          receiving ? "YES" : "NO",
                          ready ? "YES" : "NO",
                          static_cast<unsigned long>(receivedBytes));
        }
        if (!a2dpSink.is_avrc_connected()) {
            coverArtPeerSupports = false;
            coverArtConnected = false;
            coverArtConnectAttempted = false;
            coverArtConnectRetryAt = 0;
            coverArtFetchRetryAt = 0;
            portENTER_CRITICAL(&coverArtMux);
            coverArtReceiving = false;
            coverArtFinalReceived = false;
            coverArtReady = false;
            coverArtHandleValid = false;
            coverArtHandleAtMs = 0;
            coverArtFetchRequested = false;
            coverArtBytesReceived = 0;
            portEXIT_CRITICAL(&coverArtMux);
            return;
        }

        if (coverArtPeerSupports && !coverArtConnected &&
            (!coverArtConnectAttempted || static_cast<int32_t>(now - coverArtConnectRetryAt) >= 0)) {
            // The OBEX Cover Art channel is separate from the AVRCP control channel.
            const esp_err_t result = esp_avrc_ct_cover_art_connect(512);
            if (result == ESP_OK) {
                coverArtConnectAttempted = true;
                coverArtConnectRetryAt = now + 5000UL;
            } else {
                coverArtConnectAttempted = false;
                coverArtConnectRetryAt = now + 3000UL;
                Serial.printf("[Cover Art] OBEX connect request failed: 0x%X\n",
                              static_cast<unsigned int>(result));
            }
        }

        // A missing final callback must not leave the image state locked forever.
        bool requestTimedOut = false;
        portENTER_CRITICAL(&coverArtMux);
        if (coverArtReceiving && now - coverArtRequestAt > 12000UL) {
            coverArtReceiving = false;
            coverArtFinalReceived = false;
            coverArtFetchRequested = false;
            coverArtOverflow = false;
            requestTimedOut = true;
        }
        portEXIT_CRITICAL(&coverArtMux);
        if (requestTimedOut) {
            coverArtFetchRetryAt = now + 2000UL;
            Serial.println("[Cover Art] Thumbnail request timed out; retry scheduled.");
        }

        bool canFetch = false;
        uint8_t handle[ESP_AVRC_CA_IMAGE_HANDLE_LEN] = {};
        portENTER_CRITICAL(&coverArtMux);
        canFetch = coverArtConnected && coverArtPeerSupports && coverArtHandleValid &&
                   (now - coverArtHandleAtMs >= 650UL) &&
                   !coverArtFetchRequested && !coverArtReceiving && !coverArtReady &&
                   static_cast<int32_t>(now - coverArtFetchRetryAt) >= 0;
        if (canFetch) {
            memcpy(handle, coverArtHandle, sizeof(handle));
            coverArtBytesReceived = 0;
            coverArtOverflow = false;
            coverArtFinalReceived = false;
            coverArtReceiving = true;
            coverArtFetchRequested = true;
            coverArtRequestAt = now;
        }
        portEXIT_CRITICAL(&coverArtMux);

        if (canFetch) {
            const esp_err_t result = esp_avrc_ct_cover_art_get_linked_thumbnail(handle);
            if (result != ESP_OK) {
                portENTER_CRITICAL(&coverArtMux);
                coverArtReceiving = false;
                coverArtFetchRequested = false;
                portEXIT_CRITICAL(&coverArtMux);
                coverArtFetchRetryAt = now + 2000UL;
                Serial.printf("[Cover Art] Thumbnail request failed: 0x%X\n",
                              static_cast<unsigned int>(result));
            } else {
                Serial.println("[Cover Art] Linked thumbnail requested.");
            }
        }

        bool finalize = false;
        uint32_t imageSize = 0;
        uint32_t trackEpoch = 0;
        portENTER_CRITICAL(&coverArtMux);
        if (coverArtFinalReceived && coverArtReceiving && !coverArtOverflow) {
            imageSize = coverArtBytesReceived;
            trackEpoch = coverArtTrackEpoch;
            coverArtReceiving = false;
            coverArtFinalReceived = false;
            finalize = imageSize > 4;
            if (!finalize) coverArtFetchRequested = false;
        }
        portEXIT_CRITICAL(&coverArtMux);

        if (finalize) {
            // CRC is computed outside the critical section. Track epoch is
            // checked again before publishing, so a simultaneous track change
            // cannot accidentally publish the previous track's image.
            const uint32_t crc = calculateCoverArtCrc32(coverArtBuffer, imageSize);
            bool published = false;
            portENTER_CRITICAL(&coverArtMux);
            if (coverArtTrackEpoch == trackEpoch &&
                !coverArtOverflow && coverArtBytesReceived == imageSize) {
                coverArtCrc = crc;
                ++coverArtGeneration;
                if (coverArtGeneration == 0) ++coverArtGeneration;
                coverArtReady = true;
                published = true;
            } else {
                coverArtReady = false;
                coverArtFetchRequested = false;
            }
            portEXIT_CRITICAL(&coverArtMux);
            if (published) {
                Serial.printf("[Cover Art] Image received: %lu bytes.\n",
                              static_cast<unsigned long>(imageSize));
            }
        } else if (coverArtOverflow) {
            Serial.println("[Cover Art] Image rejected: buffer limit or transfer error.");
            portENTER_CRITICAL(&coverArtMux);
            coverArtOverflow = false;
            coverArtFinalReceived = false;
            coverArtReceiving = false;
            coverArtFetchRequested = false;
            coverArtReady = false;
            portEXIT_CRITICAL(&coverArtMux);
            coverArtFetchRetryAt = now + 3000UL;
        }
#endif
    }


}


// ============================================================
// PUBLIC BLUETOOTH AUDIO API
// ============================================================

namespace BluetoothAudio {

    // --------------------------------------------------------
    // INITIALIZATION
    // --------------------------------------------------------

    void begin() {

        if (!AHConfig::ENABLE_A2DP_AUDIO) {

            Serial.println(
                "[Bluetooth Audio] Disabled in configuration"
            );

            return;
        }

        Serial.println();

        Serial.println(
            "[Bluetooth Audio] Initializing A2DP + AVRCP..."
        );
#if defined(CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED) && CONFIG_BT_AVRCP_CT_COVER_ART_ENABLED
        Serial.println("[Cover Art] ESP-IDF AVRCP Cover Art client support: ENABLED");
#else
        Serial.println("[Cover Art] ESP-IDF AVRCP Cover Art client support: DISABLED at build time");
#endif

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY

        AudioFormatManager::begin();
        AudioFormatConverter::begin();
        AudioDspEngine::begin();
        AudioRoutingEngine::begin();

        audioBufferReady = AudioBuffer::begin();

        AudioOutputEngine::begin(audioBufferReady);

        Serial.printf(
            "[Bluetooth Audio] Audio Buffer: %s\n",
            audioBufferReady ? "READY" : "FAILED"
        );

#else

        Serial.println(
            "[Bluetooth Audio] GRAPHICS-ONLY PROFILE: "
            "DSP, PCM buffer and I2S output are excluded."
        );

#endif

        rebaseStreamClock();

        a2dpSink.set_stream_reader(
            onAudioDataReceived,
            false
        );

        a2dpSink.set_sample_rate_callback(
            onSampleRateChanged
        );

        a2dpSink.set_auto_reconnect(true);

        a2dpSink.set_on_connection_state_changed(
            onConnectionStateChanged
        );

        a2dpSink.set_avrc_connection_state_callback(
            onAvrcConnection
        );

        a2dpSink.set_avrc_rn_playstatus_callback(
            onPlaybackStatus
        );

        a2dpSink.set_avrc_metadata_callback(
            onMetadata
        );

        a2dpSink.set_avrc_rn_volumechange(
            onVolumeChanged
        );

        a2dpSink.set_avrc_rn_volumechange_completed(
            onVolumeChanged
        );

        // Request all seven standard AVRCP metadata attributes.
        // 0x7F = 0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x20 | 0x40.

        a2dpSink.set_avrc_metadata_attribute_mask(0xFF);

        a2dpSink.set_avrc_rn_play_pos_callback(
            onPlayPositionChanged,
            1
        );

        a2dpSink.start("Audio Hub");

        bluetoothStarted = true;
        PhoneBatteryHfp::begin();  // HFP client: phone battery indicator only

        Serial.println(
            "[Bluetooth Audio] A2DP Sink started. "
            "Device name: Audio Hub"
        );

        Serial.println(
            "[Bluetooth Audio] AVRCP metadata and "
            "playback callbacks registered."
        );

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY

        Serial.printf(
            "[Bluetooth Audio] Audio output backend: %s\n",
            AudioOutputEngine::modeName()
        );

#else

        Serial.println(
            "[Bluetooth Audio] PCM samples are discarded; "
            "metadata and playback controls remain active."
        );

#endif

        Serial.println();
    }

    // --------------------------------------------------------
    // CONNECTION STATUS
    // --------------------------------------------------------

    bool isStarted() {

        return bluetoothStarted;
    }

    bool isA2dpConnected() {

        return (
            bluetoothStarted &&
            a2dpSink.is_connected()
        );
    }

    bool isAvrcConnected() {

        return (
            bluetoothStarted &&
            a2dpSink.is_avrc_connected()
        );
    }

    // --------------------------------------------------------
    // PLAYBACK COMMANDS
    // --------------------------------------------------------

    bool sendPlaybackCommand(int32_t command) {

        if (
            !isA2dpConnected() ||
            !isAvrcConnected()
        ) {
            return false;
        }

        switch (command) {

            case 1:

                a2dpSink.play();

                break;

            case 2:

                a2dpSink.pause();

                break;

            case 3: {

                const AudioStateManager::PlaybackState state =
                    AudioStateManager::getState().playback;

                if (
                    state ==
                    AudioStateManager::PlaybackState::Playing
                ) {

                    a2dpSink.pause();
                }
                else {

                    a2dpSink.play();
                }

                break;
            }

            case 4:

                a2dpSink.stop();

                break;

            case 5:

                a2dpSink.next();

                break;

            case 6:

                a2dpSink.previous();

                break;

            default:

                return false;
        }

        return true;
    }

    // --------------------------------------------------------
    // VOLUME
    // --------------------------------------------------------

    bool setVolumePercent(uint8_t volume) {

        if (
            volume > 150 ||
            !isA2dpConnected() ||
            !isAvrcConnected()
        ) {
            return false;
        }

        const uint8_t avrcVolume =
            static_cast<uint8_t>(
                (
                    static_cast<uint16_t>(volume) * 127 +
                    75
                ) / 150
            );

        a2dpSink.set_volume(avrcVolume);

        currentVolumePercent = volume;

        return true;
    }

    // --------------------------------------------------------
    // SEEK
    // --------------------------------------------------------

    bool seekStep(int8_t direction) {

        if (
            !isA2dpConnected() ||
            !isAvrcConnected()
        ) {

            Serial.println(
                "[Bluetooth Audio] Seek unavailable: "
                "AVRCP disconnected."
            );

            return false;
        }

        if (direction == 0) {
            return false;
        }

        if (direction > 0) {

            a2dpSink.fast_forward();

            Serial.println(
                "[Bluetooth Audio] Fast Forward command sent."
            );
        }
        else {

            a2dpSink.rewind();

            Serial.println(
                "[Bluetooth Audio] Rewind command sent."
            );
        }

        return true;
    }

    bool beginSeek(int8_t direction) {
        if (!isA2dpConnected() || !isAvrcConnected() || direction == 0) return false;

        const uint8_t command = static_cast<uint8_t>(
            direction > 0 ? ESP_AVRC_PT_CMD_FAST_FORWARD : ESP_AVRC_PT_CMD_REWIND);
        uint8_t currentCommand = activeSeekCommand.load(std::memory_order_relaxed);
        if (currentCommand == command) return true;

        // If direction changes while the encoder is still held, release the
        // previous key before pressing the new one.
        if (currentCommand != 0) {
            const esp_err_t releaseResult = sendSeekPassthrough(
                currentCommand, ESP_AVRC_PT_CMD_STATE_RELEASED);
            if (releaseResult != ESP_OK) {
                Serial.printf("[Bluetooth Audio] Previous seek release failed: %d\n",
                              static_cast<int>(releaseResult));
                return false;
            }
            activeSeekCommand.store(0, std::memory_order_relaxed);
        }

        const esp_err_t pressResult = sendSeekPassthrough(
            command, ESP_AVRC_PT_CMD_STATE_PRESSED);
        if (pressResult != ESP_OK) {
            Serial.printf("[Bluetooth Audio] Seek press failed: %d\n",
                          static_cast<int>(pressResult));
            return false;
        }
        activeSeekCommand.store(command, std::memory_order_relaxed);
        Serial.printf("[Bluetooth Audio] AVRCP seek key pressed: %s\n",
                      direction > 0 ? "FAST_FORWARD" : "REWIND");
        return true;
    }

    bool endSeek() {
        const uint8_t command = activeSeekCommand.load(std::memory_order_relaxed);
        if (command == 0) return true;
        const esp_err_t result = sendSeekPassthrough(
            command, ESP_AVRC_PT_CMD_STATE_RELEASED);
        if (result != ESP_OK) {
            Serial.printf("[Bluetooth Audio] Seek release failed: %d\n",
                          static_cast<int>(result));
            return false;
        }
        activeSeekCommand.store(0, std::memory_order_relaxed);
        Serial.println("[Bluetooth Audio] AVRCP seek key released.");
        return true;
    }

    // --------------------------------------------------------
    // METADATA
    // --------------------------------------------------------

    void getMetadata(Metadata& out) {
        portENTER_CRITICAL(&metadataMux);
        memcpy(out.title, titleBuffer, sizeof(out.title));
        memcpy(out.artist, artistBuffer, sizeof(out.artist));
        memcpy(out.album, albumBuffer, sizeof(out.album));
        memcpy(out.genre, genreBuffer, sizeof(out.genre));
        out.trackNumber = currentTrackNumber;
        out.totalTracks = currentTotalTracks;
        portEXIT_CRITICAL(&metadataMux);
        out.title[sizeof(out.title) - 1] = '\0';
        out.artist[sizeof(out.artist) - 1] = '\0';
        out.album[sizeof(out.album) - 1] = '\0';
        out.genre[sizeof(out.genre) - 1] = '\0';
    }

    // --------------------------------------------------------
    // PLAYBACK INFO
    // --------------------------------------------------------

    void getPlaybackInfo(PlaybackInfo& out) {

        getMetadata(out.metadata);

        out.playbackStatus =
            static_cast<PlaybackStatus>(
                currentPlaybackValue
            );

        out.positionMs = currentPositionMs;
        out.durationMs = currentDurationMs;
        out.positionUpdatedAtMs = positionUpdatedAtMs;

        out.positionSource = currentPositionSource;

        out.volumePercent = currentVolumePercent;

        out.a2dpConnected = isA2dpConnected();
        out.avrcConnected = isAvrcConnected();
    }

    // --------------------------------------------------------
    // MAIN UPDATE
    // --------------------------------------------------------

    void update() {

        static uint32_t previousBytes = 0;
        static uint32_t lastReport = 0;
        static uint32_t lastTimingReport = 0;

        updatePositionFromStreamClock();

        // ----------------------------------------------------
        // PLAYBACK STATUS
        // ----------------------------------------------------

        if (pendingPlayback) {

            const uint8_t value =
                pendingPlaybackValue;

            pendingPlayback = false;

            if (value != currentPlaybackValue) {

                currentPlaybackValue = value;

                rebaseStreamClock();

                if (value == 0) {

                    currentPositionMs = 0;
                    positionBaseMs = 0;

                    positionUpdatedAtMs = millis();

                    currentPositionSource =
                        PositionSource::Unknown;
                }
            }

            if (value == 0) {

                AudioStateManager::setPlaybackFromBackend(
                    AudioStateManager::PlaybackState::Stopped
                );
            }
            else if (value == 1) {

                AudioStateManager::setPlaybackFromBackend(
                    AudioStateManager::PlaybackState::Playing
                );
            }
            else if (value == 2) {

                AudioStateManager::setPlaybackFromBackend(
                    AudioStateManager::PlaybackState::Paused
                );
            }
        }

        // ----------------------------------------------------
        // VOLUME
        // ----------------------------------------------------

        if (pendingVolume) {

            const int value =
                pendingVolumeValue;

            pendingVolume = false;

            if (value >= 0 && value <= 127) {

                currentVolumePercent =
                    static_cast<int16_t>(
                        (value * 150 + 63) / 127
                    );

                AudioStateManager::setVolumeFromBackend(
                    static_cast<uint8_t>(
                        currentVolumePercent
                    )
                );
            }
        }

        // ----------------------------------------------------
        // TRACK NUMBER
        // ----------------------------------------------------

        if (pendingTrack) {

            const uint32_t number =
                pendingTrackValue;

            pendingTrack = false;
            portENTER_CRITICAL(&metadataMux);
            currentTrackNumber = static_cast<uint16_t>(number > 65535 ? 65535 : number);
            portEXIT_CRITICAL(&metadataMux);
            AudioStateManager::setTrackFromBackend(number);
        }

        if (pendingTotalTracks) {
            const uint16_t count = static_cast<uint16_t>(pendingTotalTracksValue > 65535 ? 65535 : pendingTotalTracksValue);
            portENTER_CRITICAL(&metadataMux);
            currentTotalTracks = count;
            portEXIT_CRITICAL(&metadataMux);
            pendingTotalTracks = false;
        }

        if (pendingGenre) {
            pendingGenre = false;
        }

        // ----------------------------------------------------
        // TITLE
        // ----------------------------------------------------

        if (pendingTitle) {

            pendingTitle = false;

            if (
                strcmp(
                    previousTitle,
                    titleBuffer
                ) != 0
            ) {

                strncpy(
                    previousTitle,
                    titleBuffer,
                    sizeof(previousTitle) - 1
                );

                previousTitle[
                    sizeof(previousTitle) - 1
                ] = '\0';

                currentPositionMs = 0;
                currentDurationMs = 0;

                positionUpdatedAtMs = millis();

                currentPositionSource =
                    PositionSource::Unknown;

                rebaseStreamClock();
            }

            Serial.printf(
                "[AVRCP Metadata] Title: %s\n",
                titleBuffer
            );
        }

        // ----------------------------------------------------
        // DURATION
        // ----------------------------------------------------

        if (pendingDuration) {

            currentDurationMs =
                pendingDurationValue;

            pendingDuration = false;

            if (
                currentPositionMs >
                currentDurationMs
            ) {

                currentPositionMs =
                    currentDurationMs;

                rebaseStreamClock();
            }

            Serial.printf(
                "[AVRCP Timing] Duration: %lu ms\n",
                static_cast<unsigned long>(
                    currentDurationMs
                )
            );
        }

        // ----------------------------------------------------
        // AVRCP POSITION NOTIFICATION
        // ----------------------------------------------------

        if (pendingPosition) {

            currentPositionMs =
                pendingPositionValue;

            pendingPosition = false;

            positionUpdatedAtMs = millis();

            currentPositionSource =
                PositionSource::AvrcpNotification;

            rebaseStreamClock();
        }

        // ----------------------------------------------------
        // ARTIST
        // ----------------------------------------------------

        if (pendingArtist) {

            pendingArtist = false;

            Serial.printf(
                "[AVRCP Metadata] Artist: %s\n",
                artistBuffer
            );
        }

        // ----------------------------------------------------
        // ALBUM
        // ----------------------------------------------------

        if (pendingAlbum) {

            pendingAlbum = false;

            Serial.printf(
                "[AVRCP Metadata] Album: %s\n",
                albumBuffer
            );
        }

        updatePositionFromStreamClock();
        updateCoverArtPipeline();

        // ----------------------------------------------------
        // TIMING DIAGNOSTICS
        // ----------------------------------------------------

        if (
            millis() - lastTimingReport >= 5000
        ) {

            lastTimingReport = millis();

            Serial.printf(
                "[Playback Clock] Position=%lu ms | "
                "Duration=%lu ms | Source=%s\n",

                static_cast<unsigned long>(
                    currentPositionMs
                ),

                static_cast<unsigned long>(
                    currentDurationMs
                ),

                currentPositionSource ==
                    PositionSource::AvrcpNotification
                    ? "AVRCP"
                    : (
                        currentPositionSource ==
                            PositionSource::AudioStreamClock
                            ? "A2DP_PCM_FRAME_CLOCK"
                            : "WAITING"
                    )
            );
        }

        // ----------------------------------------------------
        // AUDIO DIAGNOSTICS
        // ----------------------------------------------------

        if (millis() - lastReport >= 2000) {

            lastReport = millis();

            const uint32_t current =
                totalAudioBytes.load(
                    std::memory_order_relaxed
                );

            const uint32_t delta =
                current - previousBytes;

            previousBytes = current;

            if (delta) {

                Serial.printf(
                    "[Bluetooth Audio] Received: %lu "
                    "bytes / 2 sec\n",

                    static_cast<unsigned long>(delta)
                );
            }

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY

            if (audioBufferReady) {

                const AudioBuffer::Stats stats =
                    AudioBuffer::getStats();

                Serial.printf(
                    "[Audio Buffer] Queued: %lu | "
                    "Written: %lu | Read: %lu | "
                    "Dropped: %lu | Peak: %lu bytes\n",

                    static_cast<unsigned long>(
                        stats.bufferedBytes
                    ),

                    static_cast<unsigned long>(
                        stats.totalWrittenBytes
                    ),

                    static_cast<unsigned long>(
                        stats.totalReadBytes
                    ),

                    static_cast<unsigned long>(
                        stats.droppedBytes
                    ),

                    static_cast<unsigned long>(
                        stats.highWaterBytes
                    )
                );
            }

#endif
        }
    }

    bool getCoverArtInfo(uint32_t& generation, uint32_t& size, uint32_t& crc32) {
        bool ready = false;
        portENTER_CRITICAL(&coverArtMux);
        ready = coverArtReady && !coverArtOverflow;
        if (ready) {
            generation = coverArtGeneration;
            size = coverArtBytesReceived;
            crc32 = coverArtCrc;
        }
        portEXIT_CRITICAL(&coverArtMux);
        return ready;
    }

    bool copyCoverArtChunk(uint32_t generation, uint32_t offset,
                           uint8_t* destination, uint16_t capacity, uint16_t& copied) {
        copied = 0;
        if (destination == nullptr || capacity == 0) return false;
        bool ok = false;
        portENTER_CRITICAL(&coverArtMux);
        if (coverArtReady && generation == coverArtGeneration && offset < coverArtBytesReceived) {
            uint32_t remaining = coverArtBytesReceived - offset;
            uint16_t count = static_cast<uint16_t>(remaining < capacity ? remaining : capacity);
            memcpy(destination, coverArtBuffer + offset, count);
            copied = count;
            ok = true;
        }
        portEXIT_CRITICAL(&coverArtMux);
        return ok;
    }

    void releaseCoverArt(uint32_t generation) {
        portENTER_CRITICAL(&coverArtMux);
        if (generation == coverArtGeneration) coverArtReady = false;
        portEXIT_CRITICAL(&coverArtMux);
    }

    // --------------------------------------------------------
    // STATUS
    // --------------------------------------------------------

    void printStatus(Stream& out) {

        out.println();
        out.println("[Bluetooth Audio]");

        out.printf(
            "  A2DP Sink: %s\n",
            bluetoothStarted ? "STARTED" : "STOPPED"
        );

        out.printf(
            "  A2DP Connection: %s\n",
            isA2dpConnected() ? "CONNECTED" : "WAITING"
        );

        out.printf(
            "  AVRCP Connection: %s\n",
            isAvrcConnected() ? "CONNECTED" : "WAITING"
        );

        out.printf(
            "  Total Audio Bytes: %lu\n",
            static_cast<unsigned long>(
                totalAudioBytes.load(
                    std::memory_order_relaxed
                )
            )
        );

        out.printf(
            "  Received PCM Frames: %lu\n",
            static_cast<unsigned long>(
                getReceivedPcmFrames()
            )
        );

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY

        out.printf(
            "  Audio Buffer: %s\n",
            audioBufferReady ? "READY" : "UNAVAILABLE"
        );

        if (audioBufferReady) {

            const AudioBuffer::Stats stats =
                AudioBuffer::getStats();

            out.printf(
                "  Buffer Queued: %lu bytes\n",
                static_cast<unsigned long>(
                    stats.bufferedBytes
                )
            );

            out.printf(
                "  Buffer Dropped: %lu bytes\n",
                static_cast<unsigned long>(
                    stats.droppedBytes
                )
            );
        }

#else

        out.println(
            "  Audio Processing: DISABLED (graphics-only profile)"
        );

        out.printf(
            "  Source Sample Rate: %lu Hz\n",
            static_cast<unsigned long>(
                getActiveSampleRate()
            )
        );

#endif

        Metadata metadata;

        getMetadata(metadata);

        out.printf(
            "  Title: %s\n",
            metadata.title[0]
                ? metadata.title
                : "(not reported)"
        );

        out.printf(
            "  Artist: %s\n",
            metadata.artist[0]
                ? metadata.artist
                : "(not reported)"
        );

        out.printf(
            "  Album: %s\n",
            metadata.album[0]
                ? metadata.album
                : "(not reported)"
        );

        uint32_t artGeneration = 0, artSize = 0, artCrc = 0;
        const bool artReady = getCoverArtInfo(artGeneration, artSize, artCrc);
        out.printf("  Cover Art: %s (%lu bytes)\n", artReady ? "READY" : "UNAVAILABLE",
                   static_cast<unsigned long>(artSize));
        out.printf("  Track: %u / %u | Genre: %s\n",
                   metadata.trackNumber, metadata.totalTracks,
                   metadata.genre[0] ? metadata.genre : "(not reported)");

        out.printf(
            "  Position: %lu ms\n",
            static_cast<unsigned long>(
                currentPositionMs
            )
        );

        out.printf(
            "  Duration: %lu ms\n",
            static_cast<unsigned long>(
                currentDurationMs
            )
        );

        out.printf(
            "  Position source: %s\n",

            currentPositionSource ==
                PositionSource::AvrcpNotification
                ? "AVRCP notification"
                : (
                    currentPositionSource ==
                        PositionSource::AudioStreamClock
                        ? "A2DP received PCM frame clock"
                        : "waiting"
                )
        );

#if !defined(AH_GRAPHICS_ONLY) || !AH_GRAPHICS_ONLY

        AudioFormatManager::printStatus(out);

        out.printf(
            "  Audio Output Engine: %s\n",
            AudioOutputEngine::modeName()
        );

#else

        out.println("  Build Profile: GRAPHICS ONLY");
        out.println("  PCM Output: DISABLED / DISCARDED");

#endif

        out.println(
            "  Bluetooth Mode: Classic A2DP Sink + AVRCP Controller"
        );

        out.println();
    }

}
