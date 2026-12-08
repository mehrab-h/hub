#include "interboard_protocol.h"
#include <string.h>

namespace {
constexpr uint16_t CRC_INITIAL = 0xFFFF;
constexpr uint16_t CRC_POLYNOMIAL = 0x1021;

enum class ParserState : uint8_t {
    WaitingStart, Version, Type, MessageId, Sequence,
    LengthHigh, LengthLow, Payload, CrcHigh, CrcLow
};

ParserState parserState = ParserState::WaitingStart;
InterboardProtocol::Frame incomingFrame{};
uint16_t receivedLength = 0;
uint16_t receivedCrc = 0;
uint16_t calculatedCrc = CRC_INITIAL;
uint16_t payloadPosition = 0;

uint16_t updateCrc(uint16_t crc, uint8_t data) {
    crc ^= static_cast<uint16_t>(data) << 8;
    for (uint8_t bit = 0; bit < 8; ++bit) {
        crc = (crc & 0x8000U)
            ? static_cast<uint16_t>((crc << 1) ^ CRC_POLYNOMIAL)
            : static_cast<uint16_t>(crc << 1);
    }
    return crc;
}

bool validType(uint8_t value) {
    return value >= 0x01 && value <= 0x05;
}

void restartOnStart(uint8_t value) {
    InterboardProtocol::resetParser();
    if (value == InterboardProtocol::FRAME_START) {
        parserState = ParserState::Version;
    }
}
} // namespace

namespace InterboardProtocol {

void resetParser() {
    parserState = ParserState::WaitingStart;
    incomingFrame = Frame{};
    receivedLength = 0;
    receivedCrc = 0;
    calculatedCrc = CRC_INITIAL;
    payloadPosition = 0;
}

bool encodeFrame(const Frame& frame, uint8_t* output,
                 size_t outputCapacity, size_t& outputLength) {
    outputLength = 0;
    const uint8_t type = static_cast<uint8_t>(frame.type);
    if (output == nullptr || frame.payloadLength > MAX_PAYLOAD_SIZE ||
        !validType(type)) {
        return false;
    }
    const size_t required = 9U + frame.payloadLength;
    if (outputCapacity < required) return false;

    output[0] = FRAME_START;
    output[1] = frame.version;
    output[2] = type;
    output[3] = frame.messageId;
    output[4] = frame.sequence;
    output[5] = static_cast<uint8_t>(frame.payloadLength >> 8);
    output[6] = static_cast<uint8_t>(frame.payloadLength);
    if (frame.payloadLength) {
        memcpy(output + 7, frame.payload, frame.payloadLength);
    }

    uint16_t crc = CRC_INITIAL;
    for (size_t i = 1; i < 7U + frame.payloadLength; ++i) {
        crc = updateCrc(crc, output[i]);
    }
    output[7U + frame.payloadLength] = static_cast<uint8_t>(crc >> 8);
    output[8U + frame.payloadLength] = static_cast<uint8_t>(crc);
    outputLength = required;
    return true;
}

ParseResult feedByte(uint8_t data, Frame& outputFrame) {
    switch (parserState) {
        case ParserState::WaitingStart:
            if (data == FRAME_START) parserState = ParserState::Version;
            return ParseResult::None;

        case ParserState::Version:
            if (data != PROTOCOL_VERSION) {
                restartOnStart(data);
                return ParseResult::InvalidVersion;
            }
            incomingFrame.version = data;
            calculatedCrc = updateCrc(calculatedCrc, data);
            parserState = ParserState::Type;
            return ParseResult::None;

        case ParserState::Type:
            if (!validType(data)) {
                restartOnStart(data);
                return ParseResult::InvalidType;
            }
            incomingFrame.type = static_cast<MessageType>(data);
            calculatedCrc = updateCrc(calculatedCrc, data);
            parserState = ParserState::MessageId;
            return ParseResult::None;

        case ParserState::MessageId:
            incomingFrame.messageId = data;
            calculatedCrc = updateCrc(calculatedCrc, data);
            parserState = ParserState::Sequence;
            return ParseResult::None;

        case ParserState::Sequence:
            incomingFrame.sequence = data;
            calculatedCrc = updateCrc(calculatedCrc, data);
            parserState = ParserState::LengthHigh;
            return ParseResult::None;

        case ParserState::LengthHigh:
            receivedLength = static_cast<uint16_t>(data) << 8;
            calculatedCrc = updateCrc(calculatedCrc, data);
            parserState = ParserState::LengthLow;
            return ParseResult::None;

        case ParserState::LengthLow:
            receivedLength |= data;
            calculatedCrc = updateCrc(calculatedCrc, data);
            if (receivedLength > MAX_PAYLOAD_SIZE) {
                restartOnStart(data);
                return ParseResult::InvalidLength;
            }
            incomingFrame.payloadLength = receivedLength;
            payloadPosition = 0;
            parserState = receivedLength ? ParserState::Payload : ParserState::CrcHigh;
            return ParseResult::None;

        case ParserState::Payload:
            incomingFrame.payload[payloadPosition++] = data;
            calculatedCrc = updateCrc(calculatedCrc, data);
            if (payloadPosition >= receivedLength) parserState = ParserState::CrcHigh;
            return ParseResult::None;

        case ParserState::CrcHigh:
            receivedCrc = static_cast<uint16_t>(data) << 8;
            parserState = ParserState::CrcLow;
            return ParseResult::None;

        case ParserState::CrcLow:
            receivedCrc |= data;
            if (receivedCrc != calculatedCrc) {
                restartOnStart(data);
                return ParseResult::InvalidChecksum;
            }
            outputFrame = incomingFrame;
            resetParser();
            return ParseResult::FrameReady;
    }
    resetParser();
    return ParseResult::InvalidLength;
}

} // namespace InterboardProtocol
