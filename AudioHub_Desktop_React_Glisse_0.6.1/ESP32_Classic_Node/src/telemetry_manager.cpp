#include "telemetry_manager.h"

#include "bluetooth_audio.h"
#include "communication.h"
#include "interboard_protocol.h"
#include "phone_battery_hfp.h"
#include "cover_art_transport_config.h"

#include <Arduino.h>
#include <string.h>

namespace {

constexpr uint32_t STATUS_INTERVAL_MS = 5000;
constexpr uint32_t METADATA_INTERVAL_MS = 10000;
constexpr uint32_t POSITION_INTERVAL_MS = 1000;
constexpr uint32_t HEARTBEAT_INTERVAL_MS = 2000;
// 250 image bytes + 6 transfer/offset bytes fill the 256-byte payload.
// A full frame occupies about 23 ms at 115200 baud; the transport config
// leaves a small scheduling margin between adjacent chunks.
static_assert(CoverArtTransport::CHUNK_HEADER_BYTES + CoverArtTransport::CHUNK_DATA_BYTES <=
                  InterboardProtocol::MAX_PAYLOAD,
              "Cover Art chunk exceeds the interboard payload limit");

uint32_t lastStatusAt = 0;
uint32_t lastMetadataAt = 0;
uint32_t lastPositionAt = 0;
uint32_t lastHeartbeatAt = 0;
uint32_t lastPhoneBatteryAt = 0;
int16_t lastPhoneBatterySent = -2;  // -2 = never sent
constexpr uint32_t PHONE_BATTERY_INTERVAL_MS = 10000;

uint8_t sequenceNumber = 0;

struct CoverArtTxState {
    bool active = false;
    uint8_t stage = 0; // 0=start, 1=chunks, 2=end
    uint16_t transferId = 0;
    uint32_t generation = 0;
    uint32_t totalSize = 0;
    uint32_t crc32 = 0;
    uint32_t offset = 0;
    uint32_t startedAt = 0;
    uint32_t lastSentAt = 0;
};
CoverArtTxState coverArtTx{};
uint16_t nextTransferId = 1;

bool initialized = false;
bool snapshotValid = false;

TelemetryManager::Stats stats;

BluetoothAudio::PlaybackInfo lastInfo{};

size_t boundedLength(const char* text, size_t maximum) {
    if (text == nullptr) {
        return 0;
    }

    size_t length = 0;

    while (length < maximum && text[length] != '\0') {
        ++length;
    }

    return length;
}

void copyMetadata(
    BluetoothAudio::Metadata& destination,
    const BluetoothAudio::Metadata& source
) {
    memcpy(destination.title, source.title, sizeof(destination.title));
    memcpy(destination.artist, source.artist, sizeof(destination.artist));
    memcpy(destination.album, source.album, sizeof(destination.album));
    memcpy(destination.genre, source.genre, sizeof(destination.genre));
    destination.trackNumber = source.trackNumber;
    destination.totalTracks = source.totalTracks;
}

void copyPlaybackInfo(
    BluetoothAudio::PlaybackInfo& destination,
    const BluetoothAudio::PlaybackInfo& source
) {
    copyMetadata(destination.metadata, source.metadata);

    destination.playbackStatus = source.playbackStatus;
    destination.positionMs = source.positionMs;
    destination.durationMs = source.durationMs;
    destination.positionUpdatedAtMs = source.positionUpdatedAtMs;
    destination.positionSource = source.positionSource;
    destination.volumePercent = source.volumePercent;
    destination.a2dpConnected = source.a2dpConnected;
    destination.avrcConnected = source.avrcConnected;
}

bool metadataChanged(
    const BluetoothAudio::Metadata& a,
    const BluetoothAudio::Metadata& b
) {
    return
        strncmp(a.title, b.title, sizeof(a.title)) != 0 ||
        strncmp(a.artist, b.artist, sizeof(a.artist)) != 0 ||
        strncmp(a.album, b.album, sizeof(a.album)) != 0 ||
        strncmp(a.genre, b.genre, sizeof(a.genre)) != 0 ||
        a.trackNumber != b.trackNumber ||
        a.totalTracks != b.totalTracks;
}

bool statusChanged(
    const BluetoothAudio::PlaybackInfo& current,
    const BluetoothAudio::PlaybackInfo& previous
) {
    return
        current.playbackStatus != previous.playbackStatus ||
        current.a2dpConnected != previous.a2dpConnected ||
        current.avrcConnected != previous.avrcConnected ||
        current.volumePercent != previous.volumePercent;
}

bool sendPayload(
    InterboardProtocol::MessageId messageId,
    const uint8_t* payload,
    uint16_t payloadLength
) {
    if (payloadLength > InterboardProtocol::MAX_PAYLOAD) {
        ++stats.txErrors;
        return false;
    }

    if (payloadLength > 0 && payload == nullptr) {
        ++stats.txErrors;
        return false;
    }

    InterboardProtocol::Frame frame{};

    frame.version = InterboardProtocol::VERSION;
    frame.type = InterboardProtocol::MessageType::Event;
    frame.messageId = static_cast<uint8_t>(messageId);
    frame.sequence = sequenceNumber++;
    frame.payloadLength = payloadLength;

    if (payloadLength > 0) {
        memcpy(frame.payload, payload, payloadLength);
    }

    if (!Communication::sendFrame(frame)) {
        ++stats.txErrors;
        return false;
    }

    return true;
}

bool sendPlaybackStatus(
    const BluetoothAudio::PlaybackInfo& info
) {
    uint8_t payload[4];

    payload[0] = static_cast<uint8_t>(info.playbackStatus);
    payload[1] = info.a2dpConnected ? 1 : 0;
    payload[2] = info.avrcConnected ? 1 : 0;

    if (info.volumePercent < 0 || info.volumePercent > 150) {
        payload[3] = 0xFF;
    } else {
        payload[3] = static_cast<uint8_t>(info.volumePercent);
    }

    if (!sendPayload(
        InterboardProtocol::MessageId::PlaybackStatus,
        payload,
        sizeof(payload)
    )) {
        return false;
    }

    ++stats.statusFramesSent;
    return true;
}

bool sendTrackMetadata(const BluetoothAudio::Metadata& metadata) {
    const size_t titleLength = boundedLength(metadata.title, sizeof(metadata.title));
    const size_t artistLength = boundedLength(metadata.artist, sizeof(metadata.artist));
    const size_t albumLength = boundedLength(metadata.album, sizeof(metadata.album));
    const size_t genreLength = boundedLength(metadata.genre, sizeof(metadata.genre));
    const size_t payloadLength = 8 + titleLength + artistLength + albumLength + genreLength;
    if (payloadLength > InterboardProtocol::MAX_PAYLOAD) {
        ++stats.txErrors;
        return false;
    }

    uint8_t payload[InterboardProtocol::MAX_PAYLOAD] = {};
    size_t offset = 0;
    const char* fields[] = {metadata.title, metadata.artist, metadata.album, metadata.genre};
    const size_t lengths[] = {titleLength, artistLength, albumLength, genreLength};
    for (uint8_t field = 0; field < 4; ++field) {
        payload[offset++] = static_cast<uint8_t>(lengths[field]);
        if (lengths[field]) {
            memcpy(payload + offset, fields[field], lengths[field]);
            offset += lengths[field];
        }
    }
    payload[offset++] = static_cast<uint8_t>(metadata.trackNumber >> 8);
    payload[offset++] = static_cast<uint8_t>(metadata.trackNumber);
    payload[offset++] = static_cast<uint8_t>(metadata.totalTracks >> 8);
    payload[offset++] = static_cast<uint8_t>(metadata.totalTracks);

    if (!sendPayload(InterboardProtocol::MessageId::TrackMetadataExtended,
                     payload, static_cast<uint16_t>(offset))) return false;
    ++stats.metadataFramesSent;
    ++stats.extendedMetadataFramesSent;
    return true;
}

bool sendPlaybackPosition(
    const BluetoothAudio::PlaybackInfo& info
) {
    uint8_t payload[8];

    const uint32_t position = info.positionMs;
    const uint32_t duration = info.durationMs;

    payload[0] = static_cast<uint8_t>(position >> 24);
    payload[1] = static_cast<uint8_t>(position >> 16);
    payload[2] = static_cast<uint8_t>(position >> 8);
    payload[3] = static_cast<uint8_t>(position);

    payload[4] = static_cast<uint8_t>(duration >> 24);
    payload[5] = static_cast<uint8_t>(duration >> 16);
    payload[6] = static_cast<uint8_t>(duration >> 8);
    payload[7] = static_cast<uint8_t>(duration);

    if (!sendPayload(
        InterboardProtocol::MessageId::PlaybackPosition,
        payload,
        sizeof(payload)
    )) {
        return false;
    }

    ++stats.positionFramesSent;
    return true;
}

bool sendPhoneBattery(int8_t level) {
    uint8_t payload[2];
    payload[0] = 1;  // payload version
    payload[1] = level < 0 ? 0xFF : static_cast<uint8_t>(level > 5 ? 5 : level);
    return sendPayload(InterboardProtocol::MessageId::PhoneBattery, payload, sizeof(payload));
}

bool sendHeartbeat() {
    const uint32_t uptime = millis();

    uint8_t payload[4];

    payload[0] = static_cast<uint8_t>(uptime >> 24);
    payload[1] = static_cast<uint8_t>(uptime >> 16);
    payload[2] = static_cast<uint8_t>(uptime >> 8);
    payload[3] = static_cast<uint8_t>(uptime);

    if (!sendPayload(
        InterboardProtocol::MessageId::Heartbeat,
        payload,
        sizeof(payload)
    )) {
        return false;
    }

    ++stats.heartbeatFramesSent;
    return true;
}


bool sendCoverArtFrame(InterboardProtocol::MessageId id,
                       const uint8_t* payload, uint16_t length) {
    const bool ok = sendPayload(id, payload, length);
    if (ok) ++stats.coverArtFramesSent;
    else ++stats.coverArtErrors;
    return ok;
}

void beginCoverArtTransfer(uint32_t now, uint32_t generation,
                           uint32_t size, uint32_t crc) {
    coverArtTx = {};
    coverArtTx.active = true;
    coverArtTx.stage = 0;
    coverArtTx.transferId = nextTransferId++;
    if (nextTransferId == 0) nextTransferId = 1;
    coverArtTx.generation = generation;
    coverArtTx.totalSize = size;
    coverArtTx.crc32 = crc;
    coverArtTx.startedAt = now;
    coverArtTx.lastSentAt = now - CoverArtTransport::CHUNK_INTERVAL_MS;
}

void updateCoverArtTransfer(uint32_t now) {
    uint32_t generation = 0, size = 0, crc = 0;
    const bool ready = BluetoothAudio::getCoverArtInfo(generation, size, crc);

    if (ready && (!coverArtTx.active || generation != coverArtTx.generation)) {
        if (coverArtTx.active) BluetoothAudio::releaseCoverArt(coverArtTx.generation);
        beginCoverArtTransfer(now, generation, size, crc);
    }

    if (!coverArtTx.active) return;
    if (now - coverArtTx.startedAt > CoverArtTransport::TRANSFER_TIMEOUT_MS) {
        BluetoothAudio::releaseCoverArt(coverArtTx.generation);
        coverArtTx = {};
        ++stats.coverArtErrors;
        return;
    }
    if (now - coverArtTx.lastSentAt < CoverArtTransport::CHUNK_INTERVAL_MS) return;

    uint8_t payload[InterboardProtocol::MAX_PAYLOAD] = {};
    if (coverArtTx.stage == 0) {
        payload[0] = static_cast<uint8_t>(coverArtTx.transferId >> 8);
        payload[1] = static_cast<uint8_t>(coverArtTx.transferId);
        payload[2] = static_cast<uint8_t>(coverArtTx.totalSize >> 24);
        payload[3] = static_cast<uint8_t>(coverArtTx.totalSize >> 16);
        payload[4] = static_cast<uint8_t>(coverArtTx.totalSize >> 8);
        payload[5] = static_cast<uint8_t>(coverArtTx.totalSize);
        payload[6] = static_cast<uint8_t>(coverArtTx.crc32 >> 24);
        payload[7] = static_cast<uint8_t>(coverArtTx.crc32 >> 16);
        payload[8] = static_cast<uint8_t>(coverArtTx.crc32 >> 8);
        payload[9] = static_cast<uint8_t>(coverArtTx.crc32);
        if (sendCoverArtFrame(InterboardProtocol::MessageId::AlbumArtStart, payload, 10)) {
            coverArtTx.stage = 1;
            coverArtTx.lastSentAt = now;
        }
        return;
    }

    if (coverArtTx.stage == 1) {
        if (coverArtTx.offset >= coverArtTx.totalSize) {
            coverArtTx.stage = 2;
        } else {
            uint16_t copied = 0;
            if (!BluetoothAudio::copyCoverArtChunk(
                    coverArtTx.generation, coverArtTx.offset,
                    payload + 6, CoverArtTransport::CHUNK_DATA_BYTES, copied) || copied == 0) {
                // The source image may have been replaced by a newer track.
                coverArtTx = {};
                ++stats.coverArtErrors;
                return;
            }
            payload[0] = static_cast<uint8_t>(coverArtTx.transferId >> 8);
            payload[1] = static_cast<uint8_t>(coverArtTx.transferId);
            payload[2] = static_cast<uint8_t>(coverArtTx.offset >> 24);
            payload[3] = static_cast<uint8_t>(coverArtTx.offset >> 16);
            payload[4] = static_cast<uint8_t>(coverArtTx.offset >> 8);
            payload[5] = static_cast<uint8_t>(coverArtTx.offset);
            if (sendCoverArtFrame(InterboardProtocol::MessageId::AlbumArtChunk,
                                  payload, static_cast<uint16_t>(6 + copied))) {
                coverArtTx.offset += copied;
                stats.coverArtBytesSent += copied;
                coverArtTx.lastSentAt = now;
                if (coverArtTx.offset >= coverArtTx.totalSize) coverArtTx.stage = 2;
            }
            return;
        }
    }

    if (coverArtTx.stage == 2) {
        payload[0] = static_cast<uint8_t>(coverArtTx.transferId >> 8);
        payload[1] = static_cast<uint8_t>(coverArtTx.transferId);
        payload[2] = static_cast<uint8_t>(coverArtTx.totalSize >> 24);
        payload[3] = static_cast<uint8_t>(coverArtTx.totalSize >> 16);
        payload[4] = static_cast<uint8_t>(coverArtTx.totalSize >> 8);
        payload[5] = static_cast<uint8_t>(coverArtTx.totalSize);
        payload[6] = static_cast<uint8_t>(coverArtTx.crc32 >> 24);
        payload[7] = static_cast<uint8_t>(coverArtTx.crc32 >> 16);
        payload[8] = static_cast<uint8_t>(coverArtTx.crc32 >> 8);
        payload[9] = static_cast<uint8_t>(coverArtTx.crc32);
        if (sendCoverArtFrame(InterboardProtocol::MessageId::AlbumArtEnd, payload, 10)) {
            BluetoothAudio::releaseCoverArt(coverArtTx.generation);
            coverArtTx = {};
        }
    }
}

}

namespace TelemetryManager {

bool begin() {
    stats = {};

    sequenceNumber = 0;
    coverArtTx = {};
    nextTransferId = 1;

    const uint32_t now = millis();

    lastStatusAt = now;
    lastMetadataAt = now;
    lastPositionAt = now;
    lastHeartbeatAt = now;

    snapshotValid = false;
    initialized = true;

    Serial.println("[Telemetry] Telemetry Manager initialized.");
    Serial.println("[Telemetry] Hybrid reporting mode enabled.");

    return true;
}

void update() {
    if (!initialized) {
        return;
    }

    const uint32_t now = millis();

    BluetoothAudio::PlaybackInfo current{};

    BluetoothAudio::getPlaybackInfo(current);

    if (!snapshotValid) {
        const bool statusSent = sendPlaybackStatus(current);
        const bool metadataSent = sendTrackMetadata(current.metadata);

        if (statusSent) {
            lastStatusAt = now;
        }

        if (metadataSent) {
            lastMetadataAt = now;
        }

        if (statusSent && metadataSent) {
            copyPlaybackInfo(lastInfo, current);
            snapshotValid = true;
        }
    } else {
        const bool statusHasChanged =
            statusChanged(current, lastInfo);

        const bool metadataHasChanged =
            metadataChanged(current.metadata, lastInfo.metadata);

        if (
            statusHasChanged ||
            now - lastStatusAt >= STATUS_INTERVAL_MS
        ) {
            if (sendPlaybackStatus(current)) {
                lastInfo.playbackStatus = current.playbackStatus;
                lastInfo.a2dpConnected = current.a2dpConnected;
                lastInfo.avrcConnected = current.avrcConnected;
                lastInfo.volumePercent = current.volumePercent;

                lastStatusAt = now;
            }
        }

        if (
            metadataHasChanged ||
            now - lastMetadataAt >= METADATA_INTERVAL_MS
        ) {
            if (sendTrackMetadata(current.metadata)) {
                copyMetadata(lastInfo.metadata, current.metadata);
                lastMetadataAt = now;
            }
        }
    }

    if (now - lastPositionAt >= POSITION_INTERVAL_MS) {
        if (sendPlaybackPosition(current)) {
            lastPositionAt = now;
        }
    }

    if (now - lastHeartbeatAt >= HEARTBEAT_INTERVAL_MS) {
        if (sendHeartbeat()) {
            lastHeartbeatAt = now;
        }
    }

    const int8_t phoneBattery = PhoneBatteryHfp::getLevel();
    if (phoneBattery != lastPhoneBatterySent ||
        now - lastPhoneBatteryAt >= PHONE_BATTERY_INTERVAL_MS) {
        if (sendPhoneBattery(phoneBattery)) {
            lastPhoneBatterySent = phoneBattery;
            lastPhoneBatteryAt = now;
        }
    }

    updateCoverArtTransfer(now);
}

bool sendFullSnapshot() {
    if (!initialized) {
        return false;
    }

    BluetoothAudio::PlaybackInfo current{};

    BluetoothAudio::getPlaybackInfo(current);

    const bool statusResult =
        sendPlaybackStatus(current);

    const bool metadataResult =
        sendTrackMetadata(current.metadata);

    const bool positionResult =
        sendPlaybackPosition(current);

    if (statusResult && metadataResult && positionResult) {
        copyPlaybackInfo(lastInfo, current);
        snapshotValid = true;

        const uint32_t now = millis();

        lastStatusAt = now;
        lastMetadataAt = now;
        lastPositionAt = now;

        return true;
    }

    return false;
}

Stats getStats() {
    return stats;
}

void printStatus(Stream& out) {
    out.println();
    out.println("========== TELEMETRY STATUS ==========");

    out.printf(
        "Playback Status Frames: %lu\n",
        static_cast<unsigned long>(stats.statusFramesSent)
    );

    out.printf(
        "Metadata Frames: %lu\n",
        static_cast<unsigned long>(stats.metadataFramesSent)
    );

    out.printf(
        "Position Frames: %lu\n",
        static_cast<unsigned long>(stats.positionFramesSent)
    );

    out.printf(
        "Heartbeat Frames: %lu\n",
        static_cast<unsigned long>(stats.heartbeatFramesSent)
    );
    out.printf("Extended Metadata Frames: %lu\n", static_cast<unsigned long>(stats.extendedMetadataFramesSent));
    out.printf("Cover Art Frames/Bytes/Errors: %lu / %lu / %lu\n",
        static_cast<unsigned long>(stats.coverArtFramesSent),
        static_cast<unsigned long>(stats.coverArtBytesSent),
        static_cast<unsigned long>(stats.coverArtErrors));

    out.printf(
        "TX Errors: %lu\n",
        static_cast<unsigned long>(stats.txErrors)
    );

    out.println("======================================");
    out.println();
}

}