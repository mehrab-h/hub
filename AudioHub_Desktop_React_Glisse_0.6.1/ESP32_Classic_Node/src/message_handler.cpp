
#include "message_handler.h"

#include "communication.h"
#include "bluetooth_audio.h"
#include "config.h"
#include "rgb_driver.h"

#include <Arduino.h>

namespace {

uint32_t processedFrames = 0;

void writeU32BE(uint8_t* destination, uint32_t value) {
    destination[0] = static_cast<uint8_t>(value >> 24);
    destination[1] = static_cast<uint8_t>(value >> 16);
    destination[2] = static_cast<uint8_t>(value >> 8);
    destination[3] = static_cast<uint8_t>(value);
}

bool sendResponse(
    const InterboardProtocol::Frame& request,
    InterboardProtocol::MessageType type,
    const uint8_t* payload = nullptr,
    uint16_t payloadLength = 0
) {
    InterboardProtocol::Frame response{};

    response.version = InterboardProtocol::VERSION;
    response.type = type;
    response.messageId = request.messageId;
    response.sequence = request.sequence;
    response.payloadLength = payloadLength;

    if (
        payloadLength > InterboardProtocol::MAX_PAYLOAD ||
        (payloadLength > 0 && payload == nullptr)
    ) {
        return false;
    }

    if (payloadLength > 0) {
        memcpy(
            response.payload,
            payload,
            payloadLength
        );
    }

    return Communication::sendFrame(response);
}

}

namespace MessageHandler {

void begin() {
    processedFrames = 0;
}

void update() {
}

bool processFrame(
    const InterboardProtocol::Frame& in
) {
    using namespace InterboardProtocol;

    ++processedFrames;

    if (in.version != VERSION) {
        return false;
    }

    if (in.type != MessageType::Request) {
        return true;
    }

    switch (static_cast<MessageId>(in.messageId)) {

        case MessageId::Ping: {

            if (in.payloadLength != 0) {
                return sendResponse(
                    in,
                    MessageType::Nack
                );
            }

            InterboardProtocol::Frame response{};

            response.version = VERSION;
            response.type = MessageType::Response;
            response.messageId =
                static_cast<uint8_t>(MessageId::Pong);
            response.sequence = in.sequence;
            response.payloadLength = 0;

            return Communication::sendFrame(response);
        }

        case MessageId::DeviceStatus: {

            if (in.payloadLength != 0) {
                return sendResponse(
                    in,
                    MessageType::Nack
                );
            }

            uint8_t payload[12] = {};

            const uint32_t uptimeSeconds =
                millis() / 1000UL;

            const uint32_t freeHeap =
                ESP.getFreeHeap();

            const uint32_t cpuMHz =
                ESP.getCpuFreqMHz();

            writeU32BE(
                &payload[0],
                uptimeSeconds
            );

            writeU32BE(
                &payload[4],
                freeHeap
            );

            writeU32BE(
                &payload[8],
                cpuMHz
            );

            return sendResponse(
                in,
                MessageType::Response,
                payload,
                sizeof(payload)
            );
        }

        case MessageId::PlaybackControl: {

            if (in.payloadLength != 1) {
                return sendResponse(
                    in,
                    MessageType::Nack
                );
            }

            if (
                in.payload[0] < 1 ||
                in.payload[0] > 6
            ) {
                return sendResponse(
                    in,
                    MessageType::Nack
                );
            }

            if (!BluetoothAudio::sendPlaybackCommand(
                in.payload[0]
            )) {
                return sendResponse(
                    in,
                    MessageType::Nack
                );
            }

            return sendResponse(
                in,
                MessageType::Response
            );
        }

        case MessageId::RgbControl: {
            // Wire payload: enabled, effect, brightness, speed, R, G, B, sensitivity.
            if (in.payloadLength != 8 || in.payload[0] > 1 ||
                in.payload[1] > static_cast<uint8_t>(RgbDriver::Effect::AudioMeter) ||
                in.payload[2] > 100 || in.payload[3] < 1 || in.payload[3] > 10 ||
                in.payload[7] < 1 || in.payload[7] > 10) {
                return sendResponse(in, MessageType::Nack);
            }
            if (!AHConfig::ENABLE_RGB || !RgbDriver::isReady()) {
                return sendResponse(in, MessageType::Nack);
            }

            RgbDriver::Config next{};
            next.enabled = in.payload[0] != 0;
            next.effect = static_cast<RgbDriver::Effect>(in.payload[1]);
            next.brightness = in.payload[2];
            next.speed = in.payload[3];
            next.red = in.payload[4];
            next.green = in.payload[5];
            next.blue = in.payload[6];
            next.sensitivity = in.payload[7];
            const bool applied = RgbDriver::applyConfig(next);
            if (applied) {
                Serial.printf("[RGB] Remote profile | power=%s effect=%u brightness=%u%% speed=%u color=%02X%02X%02X sensitivity=%u\n",
                    next.enabled ? "ON" : "OFF", static_cast<unsigned>(next.effect),
                    static_cast<unsigned>(next.brightness), static_cast<unsigned>(next.speed),
                    static_cast<unsigned>(next.red), static_cast<unsigned>(next.green),
                    static_cast<unsigned>(next.blue), static_cast<unsigned>(next.sensitivity));
            }
            return sendResponse(in, applied ? MessageType::Response : MessageType::Nack);
        }

        case MessageId::RgbStatus: {
            if (in.payloadLength != 0) {
                return sendResponse(in, MessageType::Nack);
            }
            const RgbDriver::Status status = RgbDriver::getStatus();
            const RgbDriver::Config& cfg = status.config;
            uint8_t payload[11] = {
                static_cast<uint8_t>(status.ready ? 1 : 0),
                static_cast<uint8_t>(cfg.enabled ? 1 : 0),
                static_cast<uint8_t>(cfg.effect),
                cfg.brightness,
                cfg.speed,
                cfg.red,
                cfg.green,
                cfg.blue,
                cfg.sensitivity,
                static_cast<uint8_t>(status.ledCount >> 8),
                static_cast<uint8_t>(status.ledCount & 0xFFU)
            };
            return sendResponse(in, MessageType::Response, payload, sizeof(payload));
        }

        case MessageId::VolumeControl: {

            if (
                in.payloadLength != 1 ||
                in.payload[0] > 150
            ) {
                return sendResponse(
                    in,
                    MessageType::Nack
                );
            }

            if (!BluetoothAudio::setVolumePercent(
                in.payload[0]
            )) {
                return sendResponse(
                    in,
                    MessageType::Nack
                );
            }

            return sendResponse(
                in,
                MessageType::Response
            );
        }

        case MessageId::SeekControl: {
            // Legacy payload: [direction] performs a short seek tap.
            if (in.payloadLength == 1) {
                const int8_t direction = static_cast<int8_t>(in.payload[0]);
                if (direction == 0 || !BluetoothAudio::seekStep(direction)) {
                    return sendResponse(in, MessageType::Nack);
                }
                return sendResponse(in, MessageType::Response);
            }

            // Current payload: [direction, state], state 1=PRESS, 0=RELEASE.
            if (in.payloadLength == 2) {
                const int8_t direction = static_cast<int8_t>(in.payload[0]);
                const uint8_t state = in.payload[1];
                if (direction == 0 || state > 1) {
                    return sendResponse(in, MessageType::Nack);
                }
                const bool ok = state == 1
                    ? BluetoothAudio::beginSeek(direction)
                    : BluetoothAudio::endSeek();
                return sendResponse(in, ok ? MessageType::Response : MessageType::Nack);
            }

            return sendResponse(in, MessageType::Nack);
        }

        default:

            return sendResponse(
                in,
                MessageType::Nack
            );
    }
}

void printStatus(Stream& out) {
    out.printf(
        "[MessageHandler] Processed=%lu\n",
        static_cast<unsigned long>(processedFrames)
    );
}

}
