
#include "communication.h"
#include "config.h"
#include "message_handler.h"

#include <HardwareSerial.h>

namespace {
    HardwareSerial& uartPort = Serial2;
    Communication::Stats stats;
}

namespace Communication {

bool begin() {
    stats = {};

    if (!AHConfig::ENABLE_UART_LINK) {
        Serial.println("[UART] UART link disabled.");
        return false;
    }

    uartPort.begin(
        AHConfig::UART_BAUD,
        SERIAL_8N1,
        AHConfig::PIN_UART_RX,
        AHConfig::PIN_UART_TX
    );

    Serial.printf(
        "[UART] UART2 ready RX=%d TX=%d baud=%lu\n",
        AHConfig::PIN_UART_RX,
        AHConfig::PIN_UART_TX,
        (unsigned long)AHConfig::UART_BAUD
    );

    return true;
}

void update() {
    static InterboardProtocol::Frame frame;
    static uint32_t lastDebugReport = 0;

    uint16_t budget = 512;

    while (uartPort.available() && budget > 0) {
        budget--;

        int incoming = uartPort.read();

        if (incoming < 0) {
            break;
        }

        // Count every received byte, regardless of frame validity.
        stats.rxBytes++;

        auto result = InterboardProtocol::feedByte(
            static_cast<uint8_t>(incoming),
            frame
        );

        if (result == InterboardProtocol::ParseResult::FrameReady) {
            stats.rxFrames++;
            MessageHandler::processFrame(frame);
        }
        else if (result != InterboardProtocol::ParseResult::None) {
            stats.parseErrors++;
        }
    }

    // Periodic raw UART diagnostics.
    uint32_t now = millis();

    if (now - lastDebugReport >= 2000) {
        lastDebugReport = now;

        Serial.printf(
            "[UART DEBUG] RX Bytes=%lu | RX Frames=%lu | Parse Errors=%lu\n",
            (unsigned long)stats.rxBytes,
            (unsigned long)stats.rxFrames,
            (unsigned long)stats.parseErrors
        );
    }
}

bool sendFrame(const InterboardProtocol::Frame& frame) {
    uint8_t buffer[InterboardProtocol::MAX_FRAME_SIZE];
    size_t length = 0;

    if (!InterboardProtocol::encodeFrame(
            frame,
            buffer,
            sizeof(buffer),
            length
        )) {
        stats.txErrors++;
        return false;
    }

    size_t written = uartPort.write(buffer, length);

    if (written != length) {
        stats.txErrors++;
        return false;
    }

    stats.txFrames++;
    return true;
}

Stats getStats() {
    return stats;
}

}
