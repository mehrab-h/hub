#include "interboard_protocol.h"
#include <string.h>

namespace {

constexpr uint16_t CRC_INITIAL = 0xFFFF;
constexpr uint16_t CRC_POLYNOMIAL = 0x1021;

enum class ParserState : uint8_t {
    WaitingStart,
    Version,
    Type,
    MessageId,
    Sequence,
    LengthHigh,
    LengthLow,
    Payload,
    CrcHigh,
    CrcLow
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
        if (crc & 0x8000U) {
            crc = static_cast<uint16_t>((crc << 1) ^ CRC_POLYNOMIAL);
        } else {
            crc = static_cast<uint16_t>(crc << 1);
        }
    }

    return crc;
}

bool validType(uint8_t value) {
    return value >= 0x01 && value <= 0x05;
}

void restartOnStart(uint8_t data) {
    InterboardProtocol::resetParser();
    if (data == InterboardProtocol::FRAME_START) {
        parserState = ParserState::Version;
    }
}

} // namespace

namespace InterboardProtocol {

void resetParser() {
    parserState = ParserState::WaitingStart;
    receivedLength = 0;
    receivedCrc = 0;
    calculatedCrc = CRC_INITIAL;
    payloadPosition = 0;
}

bool encodeFrame(
    MessageType type,
    uint8_t messageId,
    uint8_t sequence,
    const uint8_t* payload,
    uint16_t payloadLength,
    uint8_t* output,
    size_t outputCapacity,
    size_t& outputLength
) {
    outputLength = 0;

    const uint8_t typeValue = static_cast<uint8_t>(type);
    if (!validType(typeValue) || payloadLength > MAX_PAYLOAD_SIZE) {
        return false;
    }
    if ((payloadLength > 0 && payload == nullptr) || output == nullptr) {
        return false;
    }

    const size_t required = 9U + payloadLength;
    if (outputCapacity < required) {
        return false;
    }

    size_t position = 0;
    uint16_t crc = CRC_INITIAL;

    output[position++] = FRAME_START;

    const uint8_t header[] = {
        PROTOCOL_VERSION,
        typeValue,
        messageId,
        sequence,
        static_cast<uint8_t>(payloadLength >> 8),
        static_cast<uint8_t>(payloadLength & 0xFF)
    };

    for (uint8_t byte : header) {
        output[position++] = byte;
        crc = updateCrc(crc, byte);
    }

    for (uint16_t i = 0; i < payloadLength; ++i) {
        output[position++] = payload[i];
        crc = updateCrc(crc, payload[i]);
    }

    output[position++] = static_cast<uint8_t>(crc >> 8);
    output[position++] = static_cast<uint8_t>(crc & 0xFF);
    outputLength = position;
    return true;
}

ParseResult feedByte(uint8_t data, Frame& outputFrame) {
    switch (parserState) {
        case ParserState::WaitingStart:
            if (data == FRAME_START) {
                resetParser();
                parserState = ParserState::Version;
            }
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
            parserState = receivedLength == 0
                ? ParserState::CrcHigh
                : ParserState::Payload;
            return ParseResult::None;

        case ParserState::Payload:
            incomingFrame.payload[payloadPosition++] = data;
            calculatedCrc = updateCrc(calculatedCrc, data);
            if (payloadPosition >= receivedLength) {
                parserState = ParserState::CrcHigh;
            }
            return ParseResult::None;

        case ParserState::CrcHigh:
            receivedCrc = static_cast<uint16_t>(data) << 8;
            parserState = ParserState::CrcLow;
            return ParseResult::None;

        case ParserState::CrcLow:
            receivedCrc |= data;
            if (receivedCrc != calculatedCrc) {
                resetParser();
                return ParseResult::InvalidChecksum;
            }

            outputFrame.version = incomingFrame.version;
            outputFrame.type = incomingFrame.type;
            outputFrame.messageId = incomingFrame.messageId;
            outputFrame.sequence = incomingFrame.sequence;
            outputFrame.payloadLength = incomingFrame.payloadLength;

            if (incomingFrame.payloadLength > 0) {
                memcpy(
                    outputFrame.payload,
                    incomingFrame.payload,
                    incomingFrame.payloadLength
                );
            }

            resetParser();
            return ParseResult::FrameReady;
    }

    resetParser();
    return ParseResult::InvalidLength;
}

} // namespace InterboardProtocol
