// ============================================================
// Audio Hub Stage 6.9.10 - ESP32-S3 MAIN NODE - main.cpp
// Full Persian/English UI, Music Player, cover art and stability fixes.
//  - Integrated player UI, UART metadata and Album Art receiver
//  - TFT backlight PWM is verified on GPIO1 -> module LED pin
//  - Display start gated by AHConfig::ENABLE_TFT_DISPLAY
// ============================================================

#include <Arduino.h>
#include <string.h>
#include <stdlib.h>
#include <esp_heap_caps.h>
#include <esp32-hal-psram.h>

#include "audio_link.h"
#include "audio_state.h"
#include "board_config.h"
#include "controls.h"
#include "display_engine.h"
#include "cover_art_receiver.h"
#include "S3_Backlight.h"

namespace {

AudioHubState::PlaybackInfo playbackInfo{};

uint32_t lastPingAt = 0;
uint32_t lastDeviceStatusAt = 0;
uint32_t lastDisplayUpdateAt = 0;
uint32_t lastRuntimeReportAt = 0;
uint32_t lastRgbStatusRequestAt = 0;
bool lastRgbLinkConnected = false;
bool rgbLinkStateInitialized = false;

uint32_t remoteUptimeSeconds = 0;
uint32_t remoteFreeHeap = 0;
uint32_t remoteCpuMHz = 0;

bool displayReady = false;
bool backlightReady = false;
bool hostHelloSent = false;

// --------------------------------------------------
// PROTOCOL HELPERS
// --------------------------------------------------

uint32_t readU32BE(const uint8_t* data) {
    return
        (static_cast<uint32_t>(data[0]) << 24) |
        (static_cast<uint32_t>(data[1]) << 16) |
        (static_cast<uint32_t>(data[2]) << 8) |
        static_cast<uint32_t>(data[3]);
}

bool readLengthPrefixedText(
    const uint8_t* payload,
    uint16_t payloadLength,
    uint16_t& offset,
    char* destination,
    size_t destinationSize
) {
    if (offset >= payloadLength || destination == nullptr || destinationSize == 0) {
        return false;
    }

    const uint8_t textLength = payload[offset++];

    if (
        textLength >= destinationSize ||
        static_cast<uint32_t>(offset) + textLength > payloadLength
    ) {
        return false;
    }

    if (textLength > 0) {
        memcpy(destination, &payload[offset], textLength);
    }

    destination[textLength] = '\0';
    offset = static_cast<uint16_t>(offset + textLength);

    return true;
}

// --------------------------------------------------
// TRACK METADATA
// --------------------------------------------------

bool parseTrackMetadata(const InterboardProtocol::Frame& frame) {
    uint16_t offset = 0;
    AudioHubState::Metadata next{};

    if (!readLengthPrefixedText(frame.payload, frame.payloadLength, offset,
                                next.title, sizeof(next.title))) {
        return false;
    }
    if (!readLengthPrefixedText(frame.payload, frame.payloadLength, offset,
                                next.artist, sizeof(next.artist))) {
        return false;
    }
    if (!readLengthPrefixedText(frame.payload, frame.payloadLength, offset,
                                next.album, sizeof(next.album))) {
        return false;
    }
    if (offset != frame.payloadLength) {
        return false;
    }

    const bool titleChanged = strncmp(playbackInfo.metadata.title, next.title,
                                       sizeof(playbackInfo.metadata.title)) != 0;
    const bool trackNumberChanged = playbackInfo.metadata.trackNumber != 0 &&
        next.trackNumber != 0 && playbackInfo.metadata.trackNumber != next.trackNumber;
    const bool newTrack = titleChanged || trackNumberChanged;
    playbackInfo.metadata = next;
    if (newTrack && displayReady) DisplayEngine::setAlbumArt(nullptr, 0, 0);
    return true;
}

bool parseExtendedTrackMetadata(const InterboardProtocol::Frame& frame) {
    uint16_t offset = 0;
    AudioHubState::Metadata next{};
    if (!readLengthPrefixedText(frame.payload, frame.payloadLength, offset,
                                next.title, sizeof(next.title))) return false;
    if (!readLengthPrefixedText(frame.payload, frame.payloadLength, offset,
                                next.artist, sizeof(next.artist))) return false;
    if (!readLengthPrefixedText(frame.payload, frame.payloadLength, offset,
                                next.album, sizeof(next.album))) return false;
    if (!readLengthPrefixedText(frame.payload, frame.payloadLength, offset,
                                next.genre, sizeof(next.genre))) return false;
    if (static_cast<uint32_t>(offset) + 4U != frame.payloadLength) return false;
    next.trackNumber = static_cast<uint16_t>((frame.payload[offset] << 8) | frame.payload[offset + 1]);
    next.totalTracks = static_cast<uint16_t>((frame.payload[offset + 2] << 8) | frame.payload[offset + 3]);
    const bool titleChanged = strncmp(playbackInfo.metadata.title, next.title,
                                       sizeof(playbackInfo.metadata.title)) != 0;
    const bool trackNumberChanged = playbackInfo.metadata.trackNumber != 0 &&
        next.trackNumber != 0 && playbackInfo.metadata.trackNumber != next.trackNumber;
    const bool newTrack = titleChanged || trackNumberChanged;
    playbackInfo.metadata = next;
    if (newTrack && displayReady) DisplayEngine::setAlbumArt(nullptr, 0, 0);
    return true;
}

// --------------------------------------------------
// REMOTE FRAME HANDLER
// --------------------------------------------------

bool isControlMessage(uint8_t messageId) {
    using InterboardProtocol::MessageId;
    return
        messageId == static_cast<uint8_t>(MessageId::PlaybackControl) ||
        messageId == static_cast<uint8_t>(MessageId::VolumeControl) ||
        messageId == static_cast<uint8_t>(MessageId::SeekControl) ||
        messageId == static_cast<uint8_t>(MessageId::RgbControl);
}

void applyRemoteFrame(const InterboardProtocol::Frame& frame) {
    using InterboardProtocol::MessageId;
    using InterboardProtocol::MessageType;

    if (frame.type == MessageType::Ack || frame.type == MessageType::Nack) {
        Serial.printf(
            "[S3] Remote command result: ID=0x%02X %s SEQ=%u\n",
            frame.messageId,
            frame.type == MessageType::Ack ? "ACK" : "NACK",
            frame.sequence
        );
        if (frame.messageId == static_cast<uint8_t>(MessageId::RgbControl)) {
            DisplayEngine::setRgbCommandResult(frame.type == MessageType::Ack);
        }
        return;
    }

    if (frame.type == MessageType::Response && isControlMessage(frame.messageId)) {
        Serial.printf(
            "[S3] Remote command accepted: ID=0x%02X SEQ=%u\n",
            frame.messageId,
            frame.sequence
        );
    }

    if (frame.type != MessageType::Event && frame.type != MessageType::Response) {
        return;
    }

    switch (static_cast<MessageId>(frame.messageId)) {

        case MessageId::Pong:
            // Sequence validation is performed inside AudioLink.
            break;

        case MessageId::DeviceStatus:
            if (frame.type == MessageType::Response && frame.payloadLength == 12) {
                remoteUptimeSeconds = readU32BE(&frame.payload[0]);
                remoteFreeHeap = readU32BE(&frame.payload[4]);
                remoteCpuMHz = readU32BE(&frame.payload[8]);
            }
            break;

        case MessageId::Heartbeat:
            if (frame.type == MessageType::Event && frame.payloadLength == 4) {
                remoteUptimeSeconds = readU32BE(frame.payload) / 1000UL;
            }
            break;

        case MessageId::TrackMetadata:
            if (frame.type == MessageType::Event) {
                if (parseTrackMetadata(frame)) {
                    Serial.printf("[S3] Track: %s | %s\n",
                                  playbackInfo.metadata.title,
                                  playbackInfo.metadata.artist);
                } else {
                    Serial.println("[S3] Invalid TrackMetadata payload.");
                }
            }
            break;

        case MessageId::TrackMetadataExtended:
            if (frame.type == MessageType::Event) {
                if (parseExtendedTrackMetadata(frame)) {
                    Serial.printf("[S3] Track: %s | %s | track=%u/%u\n",
                        playbackInfo.metadata.title, playbackInfo.metadata.artist,
                        static_cast<unsigned>(playbackInfo.metadata.trackNumber),
                        static_cast<unsigned>(playbackInfo.metadata.totalTracks));
                } else {
                    Serial.println("[S3] Invalid TrackMetadataExtended payload.");
                }
            }
            break;

        case MessageId::PlaybackStatus:
            if (frame.type == MessageType::Event && frame.payloadLength == 4) {
                const uint8_t status = frame.payload[0];

                playbackInfo.playbackStatus =
                    status <= 2
                        ? static_cast<AudioHubState::PlaybackStatus>(status)
                        : AudioHubState::PlaybackStatus::Unknown;

                playbackInfo.a2dpConnected = frame.payload[1] != 0;
                playbackInfo.avrcConnected = frame.payload[2] != 0;
                playbackInfo.volumePercent =
                    frame.payload[3] <= 150
                        ? static_cast<int16_t>(frame.payload[3])
                        : -1;
            }
            break;

        case MessageId::AudioSource:
            // 0=unknown, 1=Bluetooth, 2=AUX. Do not infer AUX merely because
            // Bluetooth is disconnected: the current hardware has no AUX
            // detector in this firmware.
            if (frame.type == MessageType::Event && frame.payloadLength == 1 &&
                frame.payload[0] <= static_cast<uint8_t>(AudioHubState::AudioSource::Aux)) {
                playbackInfo.audioSource = static_cast<AudioHubState::AudioSource>(frame.payload[0]);
            }
            break;

        case MessageId::PlaybackPosition:
            if (frame.type == MessageType::Event && frame.payloadLength == 8) {
                playbackInfo.positionMs = readU32BE(&frame.payload[0]);
                playbackInfo.durationMs = readU32BE(&frame.payload[4]);
                playbackInfo.positionUpdatedAtMs = millis();
                playbackInfo.positionSource =
                    AudioHubState::PositionSource::AudioStreamClock;
            }
            break;

        case MessageId::RgbStatus:
            if (frame.type == MessageType::Response && frame.payloadLength == 11) {
                DisplayEngine::RgbLightingConfig remote{};
                remote.enabled = frame.payload[1] != 0;
                remote.effect = frame.payload[2] <= 5 ? frame.payload[2] : 0;
                remote.brightness = frame.payload[3] <= 100 ? frame.payload[3] : 35;
                remote.speed = frame.payload[4] >= 1 && frame.payload[4] <= 10 ? frame.payload[4] : 5;
                remote.red = frame.payload[5];
                remote.green = frame.payload[6];
                remote.blue = frame.payload[7];
                remote.sensitivity = frame.payload[8] >= 1 && frame.payload[8] <= 10 ? frame.payload[8] : 5;
                const uint16_t ledCount = static_cast<uint16_t>(
                    (static_cast<uint16_t>(frame.payload[9]) << 8U) | frame.payload[10]);
                DisplayEngine::setRgbHardwareStatus(
                    AudioLink::isConnected(), true, frame.payload[0] != 0,
                    ledCount, remote);
                Serial.printf("[S3 RGB] hardware=%s LEDs=%u\n",
                    frame.payload[0] ? "READY" : "NOT CONFIGURED",
                    static_cast<unsigned>(ledCount));
            } else if (frame.type == MessageType::Response) {
                Serial.println("[S3 RGB] Invalid RGB status response.");
            }
            break;

        case MessageId::RgbControl:
            if (frame.type == MessageType::Response) {
                DisplayEngine::setRgbCommandResult(true);
            }
            break;

        default:
            break;
    }
}

// --------------------------------------------------
// SERIAL COMMANDS
// --------------------------------------------------

void printCommandHelp() {
    Serial.println();
    Serial.println("Audio Hub Commands:");
    Serial.println("  help             - Show commands");
    Serial.println("  status           - Show system and link status");
    Serial.println("  ping             - Ping Bluetooth node");
    Serial.println("  redraw           - Restore/redraw display (also exits color test)");
    Serial.println("  colors           - Show RGB565 panel color test");
    Serial.println("  covercolors      - Show JPEG decoder color-path test");
    Serial.println("  fonttest         - Test Persian گ چ پ ژ ی ک in all embedded fonts");
    Serial.println("  bl <0-255>       - Set TFT backlight brightness");
    Serial.println("  play | pause | toggle | stop | next | previous");
    Serial.println("  volume <0-150>   - Set Bluetooth volume");
    Serial.println("  seek forward | seek backward");
    Serial.println("  PC software: AHPC/1|GET (USB CDC, protocol v1)");
    Serial.println();
}

bool parseIntegerArgument(const char* text, long minimum, long maximum, long& result) {
    if (text == nullptr || *text == '\0') {
        return false;
    }

    char* end = nullptr;
    const long value = strtol(text, &end, 10);

    if (end == text || *end != '\0' || value < minimum || value > maximum) {
        return false;
    }

    result = value;
    return true;
}

void sendPlaybackCommand(const char* name, uint8_t id) {
    Serial.printf(
        AudioLink::sendPlaybackCommand(id)
            ? "[S3] Playback command sent: %s\n"
            : "[S3] Failed to send %s. Check UART and Bluetooth.\n",
        name
    );
}

void printHostHexField(const char* key, const char* value) {
    Serial.print('|');
    Serial.print(key);
    Serial.print('=');
    if (value == nullptr) return;
    static const char HEX_DIGITS[] = "0123456789ABCDEF";
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(value); *p != 0; ++p) {
        Serial.write(HEX_DIGITS[(*p >> 4) & 0x0F]);
        Serial.write(HEX_DIGITS[*p & 0x0F]);
    }
}

void sendHostState() {
    DisplayEngine::HostUiSettings ui{};
    DisplayEngine::getHostUiSettings(ui);
    DisplayEngine::RgbLightingConfig rgb{};
    uint16_t rgbHue = 198;
    DisplayEngine::getHostRgbProfile(rgb, rgbHue);

    const uint8_t reportedSource = playbackInfo.audioSource != AudioHubState::AudioSource::Unknown
        ? static_cast<uint8_t>(playbackInfo.audioSource)
        : (playbackInfo.a2dpConnected ? static_cast<uint8_t>(AudioHubState::AudioSource::Bluetooth) : 0U);
    Serial.print("AHPC/1|STATE");
    Serial.printf("|uptime=%lu|a2dp=%u|avrc=%u|play=%u|vol=%d|pos=%lu|dur=%lu|source=%u",
        static_cast<unsigned long>(millis()),
        playbackInfo.a2dpConnected ? 1U : 0U,
        playbackInfo.avrcConnected ? 1U : 0U,
        static_cast<unsigned>(playbackInfo.playbackStatus),
        static_cast<int>(playbackInfo.volumePercent),
        static_cast<unsigned long>(playbackInfo.positionMs),
        static_cast<unsigned long>(playbackInfo.durationMs),
        static_cast<unsigned>(reportedSource));
    Serial.printf("|backlight=%u|theme=%u|english_font=%u|persian_font=%u|english_size=%u|menu_size=%u",
        static_cast<unsigned>(Backlight::getBrightness()),
        ui.darkTheme ? 1U : 0U,
        static_cast<unsigned>(ui.englishFontFamily),
        static_cast<unsigned>(ui.persianFontStyle),
        static_cast<unsigned>(ui.englishMenuFont),
        static_cast<unsigned>(ui.menuFontSize));
    Serial.printf("|rgb_on=%u|rgb_effect=%u|rgb_brightness=%u|rgb_speed=%u|rgb_hue=%u|rgb_sensitivity=%u|rgb_hw=%u|rgb_leds=%u",
        rgb.enabled ? 1U : 0U,
        static_cast<unsigned>(rgb.effect),
        static_cast<unsigned>(rgb.brightness),
        static_cast<unsigned>(rgb.speed),
        static_cast<unsigned>(rgbHue),
        static_cast<unsigned>(rgb.sensitivity),
        DisplayEngine::isRgbHardwareReady() ? 1U : 0U,
        static_cast<unsigned>(DisplayEngine::getRgbLedCount()));
    Serial.printf("|art=%lu|art_size=%lu",
        static_cast<unsigned long>(CoverArtReceiver::getStats().imageReady ? CoverArtReceiver::generation() : 0U),
        static_cast<unsigned long>(CoverArtReceiver::getStats().imageReady ? CoverArtReceiver::size() : 0U));
    printHostHexField("title_hex", playbackInfo.metadata.title);
    printHostHexField("artist_hex", playbackInfo.metadata.artist);
    printHostHexField("album_hex", playbackInfo.metadata.album);
    Serial.println();
}

void hostReply(bool ok, const char* operation, const char* detail = "") {
    Serial.printf("AHPC/1|%s|%s|%s\n", ok ? "ACK" : "NACK",
                  operation != nullptr ? operation : "UNKNOWN",
                  detail != nullptr ? detail : "");
}

// Cover art for the desktop: the JPEG the phone sent to the Classic node, streamed in small hex lines from the main loop
// (never blocking), so the USB link keeps carrying STATE and replies. ARTBEGIN|gen|size, ARTC|gen|offset|hex..., ARTEND|gen|size|sum.
struct HostArtTx { bool active; uint32_t generation; uint32_t offset; uint32_t size; uint32_t sum; };
HostArtTx hostArtTx = {false, 0, 0, 0, 0};
constexpr uint32_t HOST_ART_CHUNK_BYTES = 192;

void startHostArt() {
    if (!CoverArtReceiver::getStats().imageReady || CoverArtReceiver::size() == 0) { hostReply(false, "ART", "no_art"); return; }
    hostArtTx = {true, CoverArtReceiver::generation(), 0, CoverArtReceiver::size(), 0};
    Serial.printf("AHPC/1|ARTBEGIN|%lu|%lu\n", static_cast<unsigned long>(hostArtTx.generation), static_cast<unsigned long>(hostArtTx.size));
}

void pumpHostArt() {
    static const char HEX_DIGITS[] = "0123456789ABCDEF";
    for (int pass = 0; pass < 3 && hostArtTx.active; ++pass) {
        if (CoverArtReceiver::generation() != hostArtTx.generation || CoverArtReceiver::size() != hostArtTx.size) {
            hostArtTx.active = false;   // a newer cover arrived: the desktop asks again when it sees the new art= value
            hostReply(false, "ART", "changed");
            return;
        }
        const uint8_t* bytes = CoverArtReceiver::data();
        const uint32_t left = hostArtTx.size - hostArtTx.offset;
        const uint32_t count = left < HOST_ART_CHUNK_BYTES ? left : HOST_ART_CHUNK_BYTES;
        char hex[HOST_ART_CHUNK_BYTES * 2 + 1];
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t value = bytes[hostArtTx.offset + i];
            hostArtTx.sum += value;
            hex[i * 2] = HEX_DIGITS[value >> 4];
            hex[i * 2 + 1] = HEX_DIGITS[value & 0x0F];
        }
        hex[count * 2] = 0;
        Serial.printf("AHPC/1|ARTC|%lu|%lu|%s\n", static_cast<unsigned long>(hostArtTx.generation), static_cast<unsigned long>(hostArtTx.offset), hex);
        hostArtTx.offset += count;
        if (hostArtTx.offset >= hostArtTx.size) {
            Serial.printf("AHPC/1|ARTEND|%lu|%lu|%lu\n", static_cast<unsigned long>(hostArtTx.generation),
                          static_cast<unsigned long>(hostArtTx.size), static_cast<unsigned long>(hostArtTx.sum));
            hostArtTx.active = false;
        }
    }
}

bool hostParseNumber(char* text, long minimum, long maximum, long& result) {
    return parseIntegerArgument(text, minimum, maximum, result);
}

void processHostProtocol(char* line) {
    char* save = nullptr;
    char* token = strtok_r(line, "|", &save);
    if (token == nullptr || strcmp(token, "ahpc/1") != 0) return;

    char* operation = strtok_r(nullptr, "|", &save);
    if (operation == nullptr) {
        hostReply(false, "FRAME", "missing_operation");
        return;
    }

    if (strcmp(operation, "get") == 0) {
        if (!hostHelloSent) {
            Serial.println("AHPC/1|HELLO|6.9.11|1");
            hostHelloSent = true;
        }
        sendHostState();
        return;
    }
    if (strcmp(operation, "ping") == 0) {
        Serial.println("AHPC/1|PONG|6.9.11");
        return;
    }
    if (strcmp(operation, "art") == 0) {
        startHostArt();
        return;
    }

    if (strcmp(operation, "cmd") == 0) {
        char* action = strtok_r(nullptr, "|", &save);
        if (action == nullptr) { hostReply(false, "CMD", "missing_action"); return; }
        uint8_t commandId = 0;
        if (strcmp(action, "play") == 0) commandId = 1;
        else if (strcmp(action, "pause") == 0) commandId = 2;
        else if (strcmp(action, "toggle") == 0) commandId = 3;
        else if (strcmp(action, "stop") == 0) commandId = 4;
        else if (strcmp(action, "next") == 0) commandId = 5;
        else if (strcmp(action, "previous") == 0) commandId = 6;
        else if (strcmp(action, "seek_forward") == 0) {
            hostReply(AudioLink::sendSeek(1), "CMD", "seek_forward"); return;
        } else if (strcmp(action, "seek_backward") == 0) {
            hostReply(AudioLink::sendSeek(-1), "CMD", "seek_backward"); return;
        } else {
            hostReply(false, "CMD", "unknown_action"); return;
        }
        hostReply(AudioLink::sendPlaybackCommand(commandId), "CMD", action);
        return;
    }

    if (strcmp(operation, "set") == 0) {
        char* setting = strtok_r(nullptr, "|", &save);
        char* value = strtok_r(nullptr, "|", &save);
        if (setting == nullptr || value == nullptr || strtok_r(nullptr, "|", &save) != nullptr) {
            hostReply(false, "SET", "invalid_arguments"); return;
        }
        long number = 0;
        if (strcmp(setting, "volume") == 0) {
            if (!hostParseNumber(value, 0, 150, number)) { hostReply(false, "SET", "volume_range_0_150"); return; }
            hostReply(AudioLink::setVolumePercent(static_cast<uint8_t>(number)), "SET", "volume");
            return;
        }
        if (strcmp(setting, "backlight") == 0) {
            if (!hostParseNumber(value, 0, 255, number) || !Backlight::isAvailable()) {
                hostReply(false, "SET", "backlight_unavailable_or_invalid"); return;
            }
            DisplayEngine::setHostBacklightBrightness(static_cast<uint8_t>(number));
            hostReply(true, "SET", "backlight");
            return;
        }

        DisplayEngine::HostUiSettings ui{};
        DisplayEngine::getHostUiSettings(ui);
        if (strcmp(setting, "theme") == 0) {
            if (strcmp(value, "dark") == 0) ui.darkTheme = true;
            else if (strcmp(value, "light") == 0) ui.darkTheme = false;
            else { hostReply(false, "SET", "theme_must_be_dark_or_light"); return; }
        } else {
            if (strcmp(setting, "english_font") == 0) {
                if (!hostParseNumber(value, 0, 1, number)) { hostReply(false, "SET", "english_font_range_0_1"); return; }
                ui.englishFontFamily = static_cast<uint8_t>(number);
            } else if (strcmp(setting, "persian_font") == 0) {
                if (!hostParseNumber(value, 0, 2, number)) { hostReply(false, "SET", "persian_font_range_0_2"); return; }
                ui.persianFontStyle = static_cast<uint8_t>(number);
            } else if (strcmp(setting, "english_size") == 0) {
                if (!hostParseNumber(value, 0, 2, number)) { hostReply(false, "SET", "english_size_range_0_2"); return; }
                ui.englishMenuFont = static_cast<uint8_t>(number);
            } else if (strcmp(setting, "menu_size") == 0) {
                if (!hostParseNumber(value, 0, 1, number)) { hostReply(false, "SET", "menu_size_range_0_1"); return; }
                ui.menuFontSize = static_cast<uint8_t>(number);
            } else {
                hostReply(false, "SET", "unknown_setting"); return;
            }
        }
        hostReply(DisplayEngine::setHostUiSettings(ui), "SET", setting);
        return;
    }

    if (strcmp(operation, "rgb") == 0) {
        char* fields[6] = {};
        for (uint8_t i = 0; i < 6; ++i) fields[i] = strtok_r(nullptr, "|", &save);
        if (fields[5] == nullptr || strtok_r(nullptr, "|", &save) != nullptr) {
            hostReply(false, "RGB", "expected_6_values"); return;
        }
        long values[6] = {};
        const long mins[6] = {0, 0, 0, 1, 0, 1};
        const long maxs[6] = {1, 5, 100, 10, 359, 10};
        for (uint8_t i = 0; i < 6; ++i) {
            if (!hostParseNumber(fields[i], mins[i], maxs[i], values[i])) {
                hostReply(false, "RGB", "value_out_of_range"); return;
            }
        }
        DisplayEngine::RgbLightingConfig config{};
        config.enabled = values[0] != 0;
        config.effect = static_cast<uint8_t>(values[1]);
        config.brightness = static_cast<uint8_t>(values[2]);
        config.speed = static_cast<uint8_t>(values[3]);
        config.sensitivity = static_cast<uint8_t>(values[5]);
        hostReply(DisplayEngine::setHostRgbProfile(config, static_cast<uint16_t>(values[4])), "RGB", "profile");
        return;
    }

    hostReply(false, "FRAME", "unknown_operation");
}

void processSerialCommand(char* commandLine) {
    if (strncmp(commandLine, "ahpc/1|", 7) == 0) {
        processHostProtocol(commandLine);
        return;
    }
    char* command = strtok(commandLine, " \t");
    if (command == nullptr) {
        return;
    }

    char* argument = strtok(nullptr, " \t");
    char* extraArgument = strtok(nullptr, " \t");

    if (strcmp(command, "help") == 0) {
        printCommandHelp();

    } else if (strcmp(command, "status") == 0) {
        const AudioLink::Stats stats = AudioLink::getStats();

        Serial.printf(
            "UART=%s RX=%lu TX=%lu parse=%lu drops=%lu pongs=%lu\n",
            AudioLink::isConnected() ? "UP" : "WAITING",
            static_cast<unsigned long>(stats.rxFrames),
            static_cast<unsigned long>(stats.txFrames),
            static_cast<unsigned long>(stats.parseErrors),
            static_cast<unsigned long>(stats.queueDrops),
            static_cast<unsigned long>(stats.pongResponses)
        );
        Serial.printf(
            "BT: A2DP=%s AVRCP=%s Volume=%d/150 | Backlight=%u\n",
            playbackInfo.a2dpConnected ? "CONNECTED" : "DISCONNECTED",
            playbackInfo.avrcConnected ? "CONNECTED" : "DISCONNECTED",
            static_cast<int>(playbackInfo.volumePercent),
            static_cast<unsigned int>(Backlight::getBrightness())
        );

    } else if (strcmp(command, "ping") == 0) {
        Serial.println(AudioLink::sendPing()
            ? "[S3] Ping transmitted."
            : "[S3] Ping failed.");

    } else if (strcmp(command, "redraw") == 0) {
        if (displayReady) {
            DisplayEngine::redraw(playbackInfo);
        } else {
            Serial.println("[S3] Display not enabled.");
        }

    } else if (strcmp(command, "colors") == 0) {
        if (displayReady) DisplayEngine::showColorTest();
        else Serial.println("[S3] Display not enabled.");

    } else if (strcmp(command, "covercolors") == 0) {
        if (displayReady) DisplayEngine::showJpegColorTest();
        else Serial.println("[S3] Display not enabled.");

    } else if (strcmp(command, "fonttest") == 0) {
        if (displayReady) DisplayEngine::showPersianFontTest();
        else Serial.println("[S3] Display not enabled.");

    } else if (strcmp(command, "bl") == 0) {
        long level = 0;
        if (!parseIntegerArgument(argument, 0, 255, level) || extraArgument != nullptr) {
            Serial.println("[S3] Usage: bl <0-255>");
            return;
        }
        if (!backlightReady) {
            Serial.println("[S3] Backlight PWM unavailable; check PIN_TFT_BL and the LED connection.");
            return;
        }
        Backlight::setBrightness(static_cast<uint8_t>(level));
        Serial.printf("[S3] Backlight set to %ld\n", level);

    } else if (strcmp(command, "play") == 0) {
        sendPlaybackCommand("PLAY", 1);
    } else if (strcmp(command, "pause") == 0) {
        sendPlaybackCommand("PAUSE", 2);
    } else if (strcmp(command, "toggle") == 0) {
        sendPlaybackCommand("TOGGLE", 3);
    } else if (strcmp(command, "stop") == 0) {
        sendPlaybackCommand("STOP", 4);
    } else if (strcmp(command, "next") == 0) {
        sendPlaybackCommand("NEXT", 5);
    } else if (strcmp(command, "previous") == 0) {
        sendPlaybackCommand("PREVIOUS", 6);

    } else if (strcmp(command, "volume") == 0) {
        long volume = 0;
        if (!parseIntegerArgument(argument, 0, 150, volume) || extraArgument != nullptr) {
            Serial.println("[S3] Usage: volume <0-150>");
            return;
        }
        Serial.println(AudioLink::setVolumePercent(static_cast<uint8_t>(volume))
            ? "[S3] Volume command sent."
            : "[S3] Volume command failed.");

    } else if (strcmp(command, "seek") == 0) {
        if (argument == nullptr || extraArgument != nullptr) {
            Serial.println("[S3] Usage: seek forward | seek backward");
            return;
        }
        if (strcmp(argument, "forward") == 0) {
            Serial.println(AudioLink::sendSeek(1) ? "[S3] Seek forward sent." : "[S3] Seek failed.");
        } else if (strcmp(argument, "backward") == 0) {
            Serial.println(AudioLink::sendSeek(-1) ? "[S3] Seek backward sent." : "[S3] Seek failed.");
        } else {
            Serial.println("[S3] Usage: seek forward | seek backward");
        }

    } else {
        Serial.println("[S3] Unknown command. Type help.");
    }
}

void processSerialCommands() {
    static char commandBuffer[192];
    static uint8_t position = 0;
    static bool overflow = false;

    while (Serial.available() > 0) {
        const char value = static_cast<char>(Serial.read());

        if (value == '\r') {
            continue;
        }

        if (value == '\n') {
            if (overflow) {
                Serial.println("[S3] Command too long (max 191).");
            } else if (position > 0) {
                commandBuffer[position] = '\0';

                for (uint8_t i = 0; i < position; ++i) {
                    if (commandBuffer[i] >= 'A' && commandBuffer[i] <= 'Z') {
                        commandBuffer[i] = static_cast<char>(commandBuffer[i] - 'A' + 'a');
                    }
                }

                processSerialCommand(commandBuffer);
            }

            position = 0;
            overflow = false;
            continue;
        }

        if (overflow) {
            continue;
        }

        if (value >= 32 && value <= 126) {
            if (position < sizeof(commandBuffer) - 1) {
                commandBuffer[position++] = value;
            } else {
                overflow = true;
            }
        }
    }
}

} // namespace

// --------------------------------------------------
// SETUP
// --------------------------------------------------

void setup() {
    Serial.begin(AHConfig::SERIAL_BAUD);
    delay(500);

    Serial.println();
    Serial.println("========================================");
    Serial.println(" AUDIO HUB STAGE 6.9.11 | ESP32-S3 MAIN NODE");
    Serial.println("========================================");

    // Wi-Fi is not used by this node. Leaving the radio off saves RAM, power and RF noise.

    const bool coverArtReady = CoverArtReceiver::begin();
    Serial.printf("[CoverArt] %s\n", coverArtReady ? "RX BUFFER READY" : "RX BUFFER UNAVAILABLE");

    AudioLink::begin(Serial1);

    backlightReady = Backlight::begin(
        AHConfig::PIN_TFT_BL,
        AHConfig::TFT_BACKLIGHT_ACTIVE_HIGH,
        Backlight::DEFAULT_BRIGHTNESS
    );
    Serial.printf("[Backlight] %s\n", backlightReady ? "READY" : "DISABLED (no pin)");

    if (AHConfig::ENABLE_TFT_DISPLAY) {
        displayReady = DisplayEngine::begin();
    }
    Serial.printf("[Display] %s\n",
                  AHConfig::ENABLE_TFT_DISPLAY
                      ? (displayReady ? "READY" : "FAILED")
                      : "DISABLED (ENABLE_TFT_DISPLAY=false)");

    const bool controlsReady = Controls::begin();
    Serial.printf("[Controls] %s\n", controlsReady ? "READY" : "FAILED");

    Serial.println("[PC Host] AHPC v1 ready on USB CDC at 115200 baud.");
    Serial.println("[S3] Startup complete. Type help.");
}

// --------------------------------------------------
// LOOP
// --------------------------------------------------

void loop() {
    AudioLink::update();
    Backlight::update();

    InterboardProtocol::Frame frame{};
    while (AudioLink::receive(frame)) {
        applyRemoteFrame(frame);
    }

    // Synchronize the interaction mode before sampling encoder/button events.
    // This avoids one-loop latency when entering or leaving the Settings page.
    const DisplayEngine::Page currentPage = DisplayEngine::currentPage();
    Controls::setSettingsMode((currentPage == DisplayEngine::Page::Settings ||
                               currentPage == DisplayEngine::Page::RgbLighting) &&
                              !DisplayEngine::isSidebarOpen());
    Controls::setMusicPlayerMode(currentPage == DisplayEngine::Page::NowPlaying &&
                                 !DisplayEngine::isSidebarOpen());
    Controls::update(playbackInfo);

    // Poll the Classic node for real WS2812 availability. The screen keeps
    // local profiles even while the strip is not physically configured.
    const bool rgbLinkConnected = AudioLink::isConnected();
    if (!rgbLinkStateInitialized || rgbLinkConnected != lastRgbLinkConnected) {
        rgbLinkStateInitialized = true;
        lastRgbLinkConnected = rgbLinkConnected;
        if (!rgbLinkConnected) {
            DisplayEngine::setRgbHardwareStatus(false, false, false, 0,
                                                 DisplayEngine::RgbLightingConfig{});
            lastRgbStatusRequestAt = 0;
        } else {
            DisplayEngine::setRgbHardwareStatus(true, false, false, 0,
                                                 DisplayEngine::RgbLightingConfig{});
            lastRgbStatusRequestAt = 0;
        }
    }
    const uint32_t rgbNow = millis();
    if (rgbLinkConnected &&
        (lastRgbStatusRequestAt == 0 || rgbNow - lastRgbStatusRequestAt >= 5000UL)) {
        if (AudioLink::requestRgbStatus()) lastRgbStatusRequestAt = rgbNow;
    }
    if (DisplayEngine::isRgbHardwareReady()) {
        DisplayEngine::RgbLightingConfig rgbConfig{};
        if (DisplayEngine::consumeRgbConfiguration(rgbConfig)) {
            const bool queued = AudioLink::sendRgbConfig(
                rgbConfig.enabled, rgbConfig.effect, rgbConfig.brightness,
                rgbConfig.speed, rgbConfig.red, rgbConfig.green,
                rgbConfig.blue, rgbConfig.sensitivity);
            if (!queued) {
                DisplayEngine::setRgbCommandResult(false);
                Serial.println("[S3 RGB] Could not queue profile on UART.");
            } else {
                Serial.printf("[S3 RGB] Profile queued | power=%s effect=%u brightness=%u hue-color=#%02X%02X%02X\n",
                    rgbConfig.enabled ? "ON" : "OFF",
                    static_cast<unsigned>(rgbConfig.effect),
                    static_cast<unsigned>(rgbConfig.brightness),
                    static_cast<unsigned>(rgbConfig.red),
                    static_cast<unsigned>(rgbConfig.green),
                    static_cast<unsigned>(rgbConfig.blue));
            }
        }
    }

    if (Controls::consumeMenuRequest()) {
        DisplayEngine::toggleSidebar();
        Controls::setMenuMode(DisplayEngine::isSidebarOpen());
    }

    if (Controls::consumeSettingsClickRequest()) {
        // In Settings, a click enters the selected category or activates its
        // explicit Back row. Opening the main sidebar requires a 1s hold.
        DisplayEngine::handleSettingsClick();
    }

    const int32_t menuSteps = Controls::consumeMenuNavigation();
    if (menuSteps != 0) DisplayEngine::moveMenuSelection(menuSteps);

    if (Controls::consumeMenuSelectRequest()) {
        DisplayEngine::activateMenuSelection();
        Controls::setMenuMode(DisplayEngine::isSidebarOpen());
    }

    {
        const int32_t settingsDelta = Controls::consumeSettingsSteps();
        if (settingsDelta != 0) DisplayEngine::moveSettingsSelection(settingsDelta);
        const int32_t settingsGestureDelta = Controls::consumeSettingsGestureSteps();
        if (settingsGestureDelta != 0) DisplayEngine::handleSettingsGesture(settingsGestureDelta);
        if (Controls::consumeSettingsGestureEnd()) DisplayEngine::finishSettingsGesture();
    }

    // Music Player hold+turn is represented as an AVRCP key state, not a
    // burst of short commands. The key is pressed on the first encoder detent,
    // remains held while the user continues turning, and is released on button
    // release, rotation idle, page exit or Bluetooth disconnect.
    static int8_t requestedSeekDirection = 0;
    static int8_t activeSeekDirection = 0;
    int8_t seekDirectionEvent = 0;
    if (Controls::consumeSeekDirection(seekDirectionEvent)) {
        requestedSeekDirection = seekDirectionEvent;
    }
    if (currentPage != DisplayEngine::Page::NowPlaying || DisplayEngine::isSidebarOpen() ||
        !playbackInfo.a2dpConnected || !playbackInfo.avrcConnected) {
        requestedSeekDirection = 0;
    }

    if (activeSeekDirection != requestedSeekDirection) {
        if (activeSeekDirection != 0) {
            if (AudioLink::sendSeekState(activeSeekDirection, false)) {
                Serial.printf("[Controls] Seek RELEASE dir=%s\n",
                              activeSeekDirection > 0 ? "FORWARD" : "REWIND");
                activeSeekDirection = 0;
            }
        }
        if (activeSeekDirection == 0 && requestedSeekDirection != 0) {
            if (AudioLink::sendSeekState(requestedSeekDirection, true)) {
                activeSeekDirection = requestedSeekDirection;
                Serial.printf("[Controls] Seek PRESS dir=%s\n",
                              activeSeekDirection > 0 ? "FORWARD" : "REWIND");
            }
        }
    }

    int16_t changedVolume = -1;
    if (Controls::consumeVolumeChanged(changedVolume)) {
        DisplayEngine::showVolumeOverlay(changedVolume);
    }

    uint8_t playbackOverlay = 0;
    if (Controls::consumePlaybackOverlay(playbackOverlay)) {
        DisplayEngine::showPlaybackOverlay(playbackOverlay);
    }

    bool artReady = false;
    if (CoverArtReceiver::consumeStateUpdate(artReady)) {
        if (artReady) {
            DisplayEngine::setAlbumArt(CoverArtReceiver::data(),
                                       CoverArtReceiver::size(),
                                       CoverArtReceiver::generation(),
                                       &playbackInfo);
        } else {
            DisplayEngine::setAlbumArt(nullptr, 0, 0);
        }
    }

    pumpHostArt();

    const uint32_t now = millis();
    static uint32_t lastCoverArtDiagnosticAt = 0;
    if (now - lastCoverArtDiagnosticAt >= 5000UL) {
        lastCoverArtDiagnosticAt = now;
        const CoverArtReceiver::Stats artStats = CoverArtReceiver::getStats();
        Serial.printf("[CoverArt RX] starts=%lu chunks=%lu bytes=%lu completed=%lu rejected=%lu active=%s ready=%s\n",
                      static_cast<unsigned long>(artStats.starts),
                      static_cast<unsigned long>(artStats.chunks),
                      static_cast<unsigned long>(artStats.bytesReceived),
                      static_cast<unsigned long>(artStats.completed),
                      static_cast<unsigned long>(artStats.rejected),
                      artStats.transferActive ? "YES" : "NO",
                      artStats.imageReady ? "YES" : "NO");
    }

    if (now - lastPingAt >= AHConfig::LINK_PING_INTERVAL_MS) {
        lastPingAt = now;
        AudioLink::sendPing();
    }

    if (now - lastDeviceStatusAt >= AHConfig::DEVICE_STATUS_INTERVAL_MS) {
        lastDeviceStatusAt = now;
        AudioLink::requestDeviceStatus();
    }

    if (displayReady && now - lastDisplayUpdateAt >= AHConfig::DISPLAY_UPDATE_INTERVAL_MS) {
        lastDisplayUpdateAt = now;
        DisplayEngine::update(playbackInfo);
        if (DisplayEngine::consumeSidebarAutoClose()) {
            Controls::setMenuMode(false);
            Serial.println("[UI] Sidebar auto-closed after 60 seconds.");
        }
    }

    if (now - lastRuntimeReportAt >= 5000) {
        lastRuntimeReportAt = now;

        const AudioLink::Stats stats = AudioLink::getStats();

        Serial.printf(
            "[S3] link=%s rx=%lu tx=%lu parse=%lu drops=%lu q=%u heap=%lu\n",
            AudioLink::isConnected() ? "UP" : "WAITING",
            static_cast<unsigned long>(stats.rxFrames),
            static_cast<unsigned long>(stats.txFrames),
            static_cast<unsigned long>(stats.parseErrors),
            static_cast<unsigned long>(stats.queueDrops),
            static_cast<unsigned int>(stats.queuedFrames),
            static_cast<unsigned long>(ESP.getFreeHeap())
        );
    }

    processSerialCommands();
}
