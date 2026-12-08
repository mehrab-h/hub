#include "audio_link.h"
#include "board_config.h"
#include "cover_art_receiver.h"

namespace {

using InterboardProtocol::Frame;
using InterboardProtocol::MessageId;
using InterboardProtocol::MessageType;

constexpr uint8_t RX_QUEUE_SIZE = 24;

// Keep each update short so the main loop can drain the queue frequently.
// A complete protocol frame may span multiple update() calls.
constexpr uint16_t MAX_BYTES_PER_UPDATE = 1024;
constexpr uint16_t FRAME_OVERHEAD_SIZE = 9;

constexpr size_t UART_RX_BUFFER_SIZE = 4096;

constexpr uint8_t PENDING_PING_COUNT = 4;
constexpr uint32_t PING_RESPONSE_TIMEOUT_MS = 3500;

HardwareSerial* uartPort = nullptr;

Frame rxQueue[RX_QUEUE_SIZE] = {};

uint8_t queueHead = 0;
uint8_t queueTail = 0;
uint8_t queueCount = 0;

uint8_t nextSequence = 1;

AudioLink::Stats stats{};

bool validPongReceived = false;

struct PendingPing {
    uint8_t sequence = 0;
    uint32_t sentAtMs = 0;
    bool valid = false;
};

PendingPing pendingPings[PENDING_PING_COUNT] = {};
uint8_t pendingPingIndex = 0;

// --------------------------------------------------
// QUEUE HELPERS
// --------------------------------------------------

bool isPongFrame(const Frame& frame) {
    return
        frame.type == MessageType::Response &&
        frame.messageId ==
            static_cast<uint8_t>(MessageId::Pong) &&
        frame.payloadLength == 0;
}

// These events describe current state. If a newer copy is already
// waiting in the queue, the newer state replaces the stale copy.
bool isCoalescibleTelemetry(const Frame& frame) {
    if (frame.type != MessageType::Event) {
        return false;
    }

    switch (static_cast<MessageId>(frame.messageId)) {
        case MessageId::Heartbeat:
        case MessageId::PlaybackStatus:
        case MessageId::TrackMetadata:
        case MessageId::TrackMetadataExtended:
        case MessageId::PlaybackPosition:
        case MessageId::PhoneBattery:
            return true;

        default:
            return false;
    }
}

bool isPriorityFrame(const Frame& frame) {
    return
        frame.type == MessageType::Response ||
        frame.type == MessageType::Ack ||
        frame.type == MessageType::Nack;
}

// Remove the item at an offset from queueHead while preserving order.
void queueRemoveAt(uint8_t offset) {
    if (offset >= queueCount) {
        return;
    }

    for (uint8_t i = offset; i + 1U < queueCount; ++i) {
        const uint8_t destination = static_cast<uint8_t>(
            (queueHead + i) % RX_QUEUE_SIZE
        );

        const uint8_t source = static_cast<uint8_t>(
            (queueHead + i + 1U) % RX_QUEUE_SIZE
        );

        rxQueue[destination] = rxQueue[source];
    }

    queueTail = static_cast<uint8_t>(
        (queueTail + RX_QUEUE_SIZE - 1U) % RX_QUEUE_SIZE
    );

    --queueCount;
}

// Find a queued event with the same ID. Returns -1 if not found.
int8_t findCoalescibleEvent(const Frame& incoming) {
    for (uint8_t offset = 0; offset < queueCount; ++offset) {
        const uint8_t index = static_cast<uint8_t>(
            (queueHead + offset) % RX_QUEUE_SIZE
        );

        const Frame& queued = rxQueue[index];

        if (
            queued.type == incoming.type &&
            queued.messageId == incoming.messageId &&
            isCoalescibleTelemetry(queued)
        ) {
            return static_cast<int8_t>(offset);
        }
    }

    return -1;
}

// When the queue is full, a command response must not be displaced by
// routine telemetry. Evict the oldest coalescible telemetry event first.
bool evictOldestTelemetry() {
    for (uint8_t offset = 0; offset < queueCount; ++offset) {
        const uint8_t index = static_cast<uint8_t>(
            (queueHead + offset) % RX_QUEUE_SIZE
        );

        if (isCoalescibleTelemetry(rxQueue[index])) {
            queueRemoveAt(offset);
            ++stats.queueEvictions;
            return true;
        }
    }

    return false;
}

bool queuePush(const Frame& frame) {
    // Pong has already been sequence-validated by AudioLink. It is
    // transport-health information, not an application event.
    if (isPongFrame(frame)) {
        ++stats.ignoredPongFrames;
        return true;
    }

    if (isCoalescibleTelemetry(frame)) {
        const int8_t existingOffset = findCoalescibleEvent(frame);

        if (existingOffset >= 0) {
            queueRemoveAt(static_cast<uint8_t>(existingOffset));
            ++stats.queueCoalesced;
        }
    }

    if (
        queueCount >= RX_QUEUE_SIZE &&
        (isPriorityFrame(frame) || isCoalescibleTelemetry(frame))
    ) {
        evictOldestTelemetry();
    }

    if (queueCount >= RX_QUEUE_SIZE) {
        ++stats.queueDrops;
        return false;
    }

    rxQueue[queueTail] = frame;

    queueTail = static_cast<uint8_t>(
        (queueTail + 1U) % RX_QUEUE_SIZE
    );

    ++queueCount;

    if (queueCount > stats.queueHighWater) {
        stats.queueHighWater = queueCount;
    }

    return true;
}

// --------------------------------------------------
// PENDING PING MANAGEMENT
// --------------------------------------------------

void expirePendingPings(uint32_t now) {
    for (uint8_t i = 0; i < PENDING_PING_COUNT; ++i) {
        if (!pendingPings[i].valid) {
            continue;
        }

        if (
            now - pendingPings[i].sentAtMs >=
            PING_RESPONSE_TIMEOUT_MS
        ) {
            pendingPings[i].valid = false;
        }
    }
}

bool matchPendingPing(const Frame& frame, uint32_t now) {
    if (!isPongFrame(frame)) {
        return false;
    }

    expirePendingPings(now);

    for (uint8_t i = 0; i < PENDING_PING_COUNT; ++i) {
        if (
            pendingPings[i].valid &&
            pendingPings[i].sequence == frame.sequence
        ) {
            pendingPings[i].valid = false;

            validPongReceived = true;
            stats.lastPongAtMs = now;
            ++stats.pongResponses;

            return true;
        }
    }

    return false;
}

// --------------------------------------------------
// REQUEST TRANSMISSION
// --------------------------------------------------

bool sendRequestInternal(
    MessageId id,
    const uint8_t* payload,
    uint16_t payloadLength,
    uint8_t* transmittedSequence = nullptr
) {
    using namespace InterboardProtocol;

    if (uartPort == nullptr) {
        ++stats.txErrors;
        return false;
    }

    constexpr uint16_t MAX_ALLOWED_PAYLOAD =
        MAX_FRAME_SIZE - FRAME_OVERHEAD_SIZE;

    if (payloadLength > MAX_ALLOWED_PAYLOAD) {
        ++stats.txErrors;
        return false;
    }

    if (payloadLength > 0 && payload == nullptr) {
        ++stats.txErrors;
        return false;
    }

    const uint8_t sequence = nextSequence++;

    uint8_t encoded[MAX_FRAME_SIZE] = {};
    size_t encodedLength = 0;

    if (!encodeFrame(
        MessageType::Request,
        static_cast<uint8_t>(id),
        sequence,
        payload,
        payloadLength,
        encoded,
        sizeof(encoded),
        encodedLength
    )) {
        ++stats.txErrors;
        return false;
    }

    const size_t written =
        uartPort->write(encoded, encodedLength);

    if (written != encodedLength) {
        ++stats.txErrors;
        return false;
    }

    ++stats.txFrames;

    if (transmittedSequence != nullptr) {
        *transmittedSequence = sequence;
    }

    return true;
}

} // namespace

// ==================================================
// AUDIO LINK
// ==================================================

namespace AudioLink {

// --------------------------------------------------
// BEGIN
// --------------------------------------------------

bool begin(HardwareSerial& uart) {
    uartPort = nullptr;

    stats = {};

    queueHead = 0;
    queueTail = 0;
    queueCount = 0;

    nextSequence = 1;

    validPongReceived = false;
    pendingPingIndex = 0;

    for (uint8_t i = 0; i < PENDING_PING_COUNT; ++i) {
        pendingPings[i] = {};
    }

    InterboardProtocol::resetParser();

    // Configure the RX buffer before starting the UART peripheral.
    const size_t configuredRxBuffer =
        uart.setRxBufferSize(UART_RX_BUFFER_SIZE);

    uart.begin(
        AHConfig::INTERBOARD_BAUD,
        SERIAL_8N1,
        AHConfig::PIN_LINK_RX,
        AHConfig::PIN_LINK_TX
    );

    uartPort = &uart;
    stats.ready = true;

    Serial.printf(
        "[AudioLink] UART1 ready | RX=GPIO%d TX=GPIO%d baud=%lu RXBuffer=%u\n",
        AHConfig::PIN_LINK_RX,
        AHConfig::PIN_LINK_TX,
        static_cast<unsigned long>(AHConfig::INTERBOARD_BAUD),
        static_cast<unsigned int>(configuredRxBuffer)
    );

    Serial.printf(
        "[AudioLink] RX queue capacity=%u frames | Pong responses bypass application queue.\n",
        static_cast<unsigned int>(RX_QUEUE_SIZE)
    );

    Serial.println(
        "[AudioLink] Connection detection requires sequence-matched Pong."
    );

    return true;
}

// --------------------------------------------------
// UPDATE
// --------------------------------------------------

void update() {
    if (uartPort == nullptr) {
        return;
    }

    const uint32_t now = millis();
    expirePendingPings(now);

    uint16_t processed = 0;

    // Reused for every byte: Frame is ~266 bytes and feedByte() only fills it
    // when it returns FrameReady, so zero-initialising it per byte was wasted work.
    static Frame frame;

    while (
        uartPort->available() > 0 &&
        processed < MAX_BYTES_PER_UPDATE
    ) {
        const int value = uartPort->read();

        if (value < 0) {
            break;
        }

        ++processed;

        const InterboardProtocol::ParseResult result =
            InterboardProtocol::feedByte(
                static_cast<uint8_t>(value),
                frame
            );

        if (result == InterboardProtocol::ParseResult::FrameReady) {
            ++stats.rxFrames;

            const uint32_t receivedAt = millis();
            stats.lastRxAtMs = receivedAt;

            // Validate Pong before deciding whether it belongs in
            // the application queue. All Pong frames bypass that queue.
            if (isPongFrame(frame)) {
                matchPendingPing(frame, receivedAt);
                ++stats.ignoredPongFrames;
                continue;
            }

            const uint8_t id = frame.messageId;
            if (frame.type == MessageType::Event &&
                (id == static_cast<uint8_t>(MessageId::AlbumArtStart) ||
                 id == static_cast<uint8_t>(MessageId::AlbumArtChunk) ||
                 id == static_cast<uint8_t>(MessageId::AlbumArtEnd))) {
                ++stats.coverArtFrames;
                if (!CoverArtReceiver::handleFrame(frame)) ++stats.coverArtErrors;
                continue; // bulk image data must never occupy the control/telemetry RX queue
            }

            queuePush(frame);
        }
        else if (result != InterboardProtocol::ParseResult::None) {
            ++stats.parseErrors;
        }
    }
}

// --------------------------------------------------
// RECEIVE
// --------------------------------------------------

bool receive(Frame& frame) {
    if (queueCount == 0) {
        return false;
    }

    frame = rxQueue[queueHead];

    queueHead = static_cast<uint8_t>(
        (queueHead + 1U) % RX_QUEUE_SIZE
    );

    --queueCount;

    return true;
}

// --------------------------------------------------
// SEND REQUEST
// --------------------------------------------------

bool sendRequest(
    MessageId id,
    const uint8_t* payload,
    uint16_t payloadLength
) {
    return sendRequestInternal(id, payload, payloadLength);
}

// --------------------------------------------------
// PLAYBACK CONTROL
// --------------------------------------------------

bool sendPlaybackCommand(uint8_t command) {
    if (command < 1 || command > 6) {
        return false;
    }

    return sendRequest(
        MessageId::PlaybackControl,
        &command,
        sizeof(command)
    );
}

// --------------------------------------------------
// VOLUME CONTROL
// --------------------------------------------------

bool setVolumePercent(uint8_t volume) {
    if (volume > 150) {
        return false;
    }

    return sendRequest(
        MessageId::VolumeControl,
        &volume,
        sizeof(volume)
    );
}

// --------------------------------------------------
// SEEK CONTROL
// --------------------------------------------------

bool sendSeek(int8_t direction) {
    if (direction == 0) {
        return false;
    }

    const uint8_t command =
        static_cast<uint8_t>(direction > 0 ? 1 : -1);

    return sendRequest(
        MessageId::SeekControl,
        &command,
        sizeof(command)
    );
}

bool sendSeekState(int8_t direction, bool pressed) {
    if (direction == 0) return false;
    const uint8_t payload[2] = {
        static_cast<uint8_t>(direction > 0 ? 1 : 0xFF),
        static_cast<uint8_t>(pressed ? 1 : 0)
    };
    return sendRequest(MessageId::SeekControl, payload, sizeof(payload));
}

// --------------------------------------------------
// DEVICE STATUS
// --------------------------------------------------

bool sendRgbConfig(bool enabled, uint8_t effect, uint8_t brightness, uint8_t speed,
                   uint8_t red, uint8_t green, uint8_t blue, uint8_t sensitivity) {
    if (effect > 5 || brightness > 100 || speed < 1 || speed > 10 ||
        sensitivity < 1 || sensitivity > 10) {
        return false;
    }
    const uint8_t payload[8] = {
        static_cast<uint8_t>(enabled ? 1 : 0), effect, brightness, speed,
        red, green, blue, sensitivity
    };
    return sendRequest(MessageId::RgbControl, payload, sizeof(payload));
}

bool requestRgbStatus() {
    return sendRequest(MessageId::RgbStatus);
}

bool requestDeviceStatus() {
    return sendRequest(MessageId::DeviceStatus);
}

// --------------------------------------------------
// PING
// --------------------------------------------------

bool sendPing() {
    uint8_t sequence = 0;

    if (!sendRequestInternal(
        MessageId::Ping,
        nullptr,
        0,
        &sequence
    )) {
        return false;
    }

    PendingPing& pending = pendingPings[pendingPingIndex];

    pending.sequence = sequence;
    pending.sentAtMs = millis();
    pending.valid = true;

    pendingPingIndex = static_cast<uint8_t>(
        (pendingPingIndex + 1U) % PENDING_PING_COUNT
    );

    return true;
}

// --------------------------------------------------
// CONNECTION STATE
// --------------------------------------------------

bool isConnected(uint32_t timeoutMs) {
    if (!stats.ready || !validPongReceived) {
        return false;
    }

    return (millis() - stats.lastPongAtMs) <= timeoutMs;
}

// --------------------------------------------------
// STATISTICS
// --------------------------------------------------

Stats getStats() {
    Stats snapshot = stats;
    snapshot.queuedFrames = queueCount;
    return snapshot;
}

} // namespace AudioLink
