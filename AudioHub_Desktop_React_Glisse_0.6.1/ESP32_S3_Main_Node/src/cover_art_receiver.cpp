#include "cover_art_receiver.h"

#include <esp_heap_caps.h>
#include <string.h>

namespace {
uint8_t* imageBuffers[2] = {nullptr, nullptr};
uint8_t* activeBuffer = nullptr;
uint8_t* stagingBuffer = nullptr;
uint32_t activeSize = 0;
uint32_t activeGeneration = 0;
uint32_t expectedSize = 0;
uint32_t expectedCrc = 0;
uint32_t receivedSize = 0;
uint32_t crcState = 0xFFFFFFFFUL;
uint32_t imageGeneration = 0;
uint16_t currentTransferId = 0;
bool transferActive = false;
uint32_t lastTransferActivityAt = 0;
bool imageReady = false;
bool stateChanged = false;
CoverArtReceiver::Stats stats{};

uint16_t readU16BE(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
uint32_t readU32BE(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}
// Incremental standard CRC-32 (poly 0xEDB88320), nibble table.
// Keep the un-finalized state between chunks so AlbumArtEnd never has to
// rescan a complete 48 KiB image in one S3 loop iteration.
uint32_t crc32Update(uint32_t crc, const uint8_t* data, uint32_t length) {
    static const uint32_t nibbleTable[16] = {
        0x00000000UL, 0x1DB71064UL, 0x3B6E20C8UL, 0x26D930ACUL,
        0x76DC4190UL, 0x6B6B51F4UL, 0x4DB26158UL, 0x5005713CUL,
        0xEDB88320UL, 0xF00F9344UL, 0xD6D6A3E8UL, 0xCB61B38CUL,
        0x9B64C2B0UL, 0x86D3D2D4UL, 0xA00AE278UL, 0xBDBDF21CUL
    };
    if (data == nullptr && length != 0) return crc;
    for (uint32_t i = 0; i < length; ++i) {
        crc ^= data[i];
        crc = (crc >> 4) ^ nibbleTable[crc & 0x0F];
        crc = (crc >> 4) ^ nibbleTable[crc & 0x0F];
    }
    return crc;
}
void rejectTransfer() {
    // A failed new transfer must not blank the last complete cover.
    transferActive = false;
    stagingBuffer = nullptr;
    ++stats.rejected;
    stats.transferActive = false;
    stats.imageReady = imageReady;
}
}

namespace CoverArtReceiver {

bool begin() {
    stats = {};
    for (uint8_t i = 0; i < 2; ++i) {
        imageBuffers[i] = static_cast<uint8_t*>(heap_caps_malloc(
            MAX_IMAGE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (imageBuffers[i] == nullptr) {
            imageBuffers[i] = static_cast<uint8_t*>(heap_caps_malloc(MAX_IMAGE_BYTES, MALLOC_CAP_8BIT));
        }
    }
    activeBuffer = nullptr;
    stagingBuffer = nullptr;
    activeSize = 0;
    activeGeneration = 0;
    lastTransferActivityAt = 0;
    transferActive = false;
    imageReady = false;
    stateChanged = false;
    stats.bufferReady = imageBuffers[0] != nullptr && imageBuffers[1] != nullptr;
    Serial.printf("[CoverArt RX] Double buffers %s (%lu bytes each).\n",
                  stats.bufferReady ? "READY" : "UNAVAILABLE",
                  static_cast<unsigned long>(MAX_IMAGE_BYTES));
    return stats.bufferReady;
}

void update() {
    if (transferActive && millis() - lastTransferActivityAt > 15000UL) {
        Serial.println("[CoverArt RX] Transfer stalled; previous artwork retained.");
        rejectTransfer();
    }
}

void clear() {
    transferActive = false;
    lastTransferActivityAt = 0;
    stagingBuffer = nullptr;
    imageReady = false;
    activeBuffer = nullptr;
    activeSize = 0;
    activeGeneration = 0;
    stateChanged = true;
    stats.transferActive = false;
    stats.imageReady = false;
}

bool handleFrame(const InterboardProtocol::Frame& frame) {
    using InterboardProtocol::MessageId;
    if (frame.type != InterboardProtocol::MessageType::Event || !stats.bufferReady) return false;

    const auto id = static_cast<MessageId>(frame.messageId);
    if (id == MessageId::AlbumArtStart) {
        if (frame.payloadLength != 10) { rejectTransfer(); return false; }
        const uint16_t transferId = readU16BE(&frame.payload[0]);
        const uint32_t total = readU32BE(&frame.payload[2]);
        const uint32_t crc = readU32BE(&frame.payload[6]);
        if (transferId == 0 || total == 0 || total > MAX_IMAGE_BYTES) {
            rejectTransfer();
            return false;
        }
        currentTransferId = transferId;
        expectedSize = total;
        expectedCrc = crc;
        receivedSize = 0;
        crcState = 0xFFFFFFFFUL;
        stagingBuffer = (activeBuffer == imageBuffers[0]) ? imageBuffers[1] : imageBuffers[0];
        if (stagingBuffer == nullptr) { rejectTransfer(); return false; }
        transferActive = true;
        lastTransferActivityAt = millis();
        ++stats.starts;
        stats.transferActive = true;
        stats.imageReady = imageReady;
        stats.bytesReceived = 0;
        return true;
    }

    if (id == MessageId::AlbumArtChunk) {
        // A late/duplicate chunk with no transfer in progress must not erase the artwork on screen.
        if (!transferActive) return false;
        if (frame.payloadLength <= 6) { rejectTransfer(); return false; }
        const uint16_t transferId = readU16BE(&frame.payload[0]);
        const uint32_t offset = readU32BE(&frame.payload[2]);
        const uint16_t count = static_cast<uint16_t>(frame.payloadLength - 6);
        if (transferId != currentTransferId || offset != receivedSize ||
            count > expectedSize - receivedSize) {
            rejectTransfer();
            return false;
        }
        memcpy(stagingBuffer + receivedSize, &frame.payload[6], count);
        crcState = crc32Update(crcState, &frame.payload[6], count);
        receivedSize += count;
        lastTransferActivityAt = millis();
        ++stats.chunks;
        stats.bytesReceived = receivedSize;
        return true;
    }

    if (id == MessageId::AlbumArtEnd) {
        if (!transferActive) return false;
        if (frame.payloadLength != 10) { rejectTransfer(); return false; }
        const uint16_t transferId = readU16BE(&frame.payload[0]);
        const uint32_t total = readU32BE(&frame.payload[2]);
        const uint32_t crc = readU32BE(&frame.payload[6]);
        const bool valid = transferId == currentTransferId && total == expectedSize &&
                           total == receivedSize && crc == expectedCrc &&
                           crc == static_cast<uint32_t>(~crcState);
        transferActive = false;
        stats.transferActive = false;
        if (!valid) {
            rejectTransfer();
            return false;
        }
        activeBuffer = stagingBuffer;
        stagingBuffer = nullptr;
        activeSize = receivedSize;
        ++imageGeneration;
        if (imageGeneration == 0) ++imageGeneration;
        activeGeneration = imageGeneration;
        imageReady = true;
        stateChanged = true;
        ++stats.completed;
        stats.imageReady = true;
        return true;
    }
    return false;
}

bool consumeStateUpdate(bool& ready) {
    if (!stateChanged) return false;
    stateChanged = false;
    ready = imageReady;
    return true;
}

const uint8_t* data() { return imageReady ? activeBuffer : nullptr; }
uint32_t size() { return imageReady ? activeSize : 0; }
uint32_t generation() { return imageReady ? activeGeneration : 0; }
Stats getStats() {
    Stats snapshot = stats;
    snapshot.transferActive = transferActive;
    snapshot.imageReady = imageReady;
    return snapshot;
}

} // namespace CoverArtReceiver
