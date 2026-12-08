#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

// Wire-compatible subset of Audio Hub Communication Protocol v1.0.
// Frame layout and CRC are shared with the Stage 6.0 Classic Node implementation.
namespace InterboardProtocol {

constexpr uint8_t FRAME_START = 0xA5;
constexpr uint8_t PROTOCOL_VERSION = 0x01;
constexpr uint8_t VERSION = PROTOCOL_VERSION;
constexpr uint16_t MAX_PAYLOAD_SIZE = 256;
constexpr uint16_t MAX_PAYLOAD = MAX_PAYLOAD_SIZE;
constexpr size_t MAX_FRAME_SIZE = 265;

enum class MessageType : uint8_t {
    Request = 0x01,
    Response = 0x02,
    Event = 0x03,
    Ack = 0x04,
    Nack = 0x05
};

enum class MessageId : uint8_t {
    SystemInfoRequest = 0x01,
    SystemInfoResponse = 0x02,
    DeviceStatus = 0x03,
    Heartbeat = 0x04,
    PlaybackStatus = 0x10,
    TrackMetadata = 0x11,
    PlaybackControl = 0x12,
    PlaybackPosition = 0x13,
    VolumeControl = 0x14,
    AudioSource = 0x15,
    TrackChanged = 0x16,
    AudioCapabilities = 0x17,
    SeekControl = 0x18,
    TrackMetadataExtended = 0x19,
    RgbControl = 0x1A,
    RgbStatus = 0x1B,
    PhoneBattery = 0x1C, // Event: [version=1, level 0..5, 0xFF=unknown]
    AlbumArtStart = 0x20,
    AlbumArtChunk = 0x21,
    AlbumArtEnd = 0x22,
    Ping = 0xF0,
    Pong = 0xF1
};

struct Frame {
    uint8_t version = PROTOCOL_VERSION;
    MessageType type = MessageType::Request;
    uint8_t messageId = 0;
    uint8_t sequence = 0;
    uint16_t payloadLength = 0;
    uint8_t payload[MAX_PAYLOAD_SIZE] = {};
};

enum class ParseResult : uint8_t {
    None,
    FrameReady,
    InvalidVersion,
    InvalidType,
    InvalidLength,
    InvalidChecksum
};

bool encodeFrame(
    MessageType type,
    uint8_t messageId,
    uint8_t sequence,
    const uint8_t* payload,
    uint16_t payloadLength,
    uint8_t* output,
    size_t outputCapacity,
    size_t& outputLength
);

ParseResult feedByte(uint8_t data, Frame& outputFrame);
void resetParser();

} // namespace InterboardProtocol
