
#pragma once

#include <Arduino.h>

namespace EventSystem {

    enum class Type : uint8_t {
        SystemStarted,
        ConfigChanged,
        RgbEffectChanged,
        PlaybackChanged,
        TrackChanged,
        VolumeChanged,
        ButtonPressed,
        UartFrameReceived,
        Diagnostic
    };

    struct Event {
        Type type;
        int32_t value;
        char text[32];
        uint32_t timestamp;
    };

    using Handler = void (*)(const Event& event);

    bool begin();

    bool post(
        Type type,
        int32_t value = 0,
        const char* text = nullptr
    );

    bool subscribe(Type type, Handler handler);

    void update();

    void printStatus(Stream& out);

    const char* typeName(Type type);

}
