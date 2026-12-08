
#include "event_system.h"

#include <cstring>

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

namespace {

    constexpr uint8_t QUEUE_CAPACITY = 16;
    constexpr uint8_t MAX_SUBSCRIPTIONS = 16;

    struct Subscription {
        EventSystem::Type type;
        EventSystem::Handler handler;
    };

    EventSystem::Event eventQueue[QUEUE_CAPACITY];

    Subscription subscriptions[MAX_SUBSCRIPTIONS];

    uint8_t queueHead = 0;
    uint8_t queueTail = 0;
    uint8_t queueCount = 0;

    uint8_t subscriptionCount = 0;

    uint32_t totalPosted = 0;
    uint32_t totalDispatched = 0;
    uint32_t totalDropped = 0;

    portMUX_TYPE eventMux = portMUX_INITIALIZER_UNLOCKED;

}

namespace EventSystem {

    bool begin() {

        portENTER_CRITICAL(&eventMux);

        queueHead = 0;
        queueTail = 0;
        queueCount = 0;

        subscriptionCount = 0;

        totalPosted = 0;
        totalDispatched = 0;
        totalDropped = 0;

        portEXIT_CRITICAL(&eventMux);

        Serial.println("[Event] Event System Initialized");

        return true;
    }

    const char* typeName(Type type) {

        switch (type) {

            case Type::SystemStarted:
                return "SystemStarted";

            case Type::ConfigChanged:
                return "ConfigChanged";

            case Type::RgbEffectChanged:
                return "RgbEffectChanged";

            case Type::PlaybackChanged:
                return "PlaybackChanged";

            case Type::TrackChanged:
                return "TrackChanged";

            case Type::VolumeChanged:
                return "VolumeChanged";

            case Type::ButtonPressed:
                return "ButtonPressed";

            case Type::UartFrameReceived:
                return "UartFrameReceived";

            case Type::Diagnostic:
                return "Diagnostic";

            default:
                return "Unknown";
        }
    }

    bool post(
        Type type,
        int32_t value,
        const char* text
    ) {

        Event event{};

        event.type = type;
        event.value = value;
        event.timestamp = millis();

        if (text != nullptr) {
            strncpy(
                event.text,
                text,
                sizeof(event.text) - 1
            );
        }

        event.text[sizeof(event.text) - 1] = '\0';

        portENTER_CRITICAL(&eventMux);

        if (queueCount >= QUEUE_CAPACITY) {
            totalDropped++;

            portEXIT_CRITICAL(&eventMux);

            return false;
        }

        eventQueue[queueHead] = event;

        queueHead = (queueHead + 1) % QUEUE_CAPACITY;

        queueCount++;
        totalPosted++;

        portEXIT_CRITICAL(&eventMux);

        return true;
    }

    bool subscribe(Type type, Handler handler) {

        if (handler == nullptr) {
            return false;
        }

        portENTER_CRITICAL(&eventMux);

        if (subscriptionCount >= MAX_SUBSCRIPTIONS) {
            portEXIT_CRITICAL(&eventMux);

            return false;
        }

        subscriptions[subscriptionCount].type = type;
        subscriptions[subscriptionCount].handler = handler;

        subscriptionCount++;

        portEXIT_CRITICAL(&eventMux);

        return true;
    }

    void update() {

        while (true) {

            Event event;
            Subscription localSubscriptions[MAX_SUBSCRIPTIONS];

            uint8_t localCount = 0;

            portENTER_CRITICAL(&eventMux);

            if (queueCount == 0) {
                portEXIT_CRITICAL(&eventMux);
                break;
            }

            event = eventQueue[queueTail];

            queueTail = (queueTail + 1) % QUEUE_CAPACITY;

            queueCount--;
            totalDispatched++;

            localCount = subscriptionCount;

            memcpy(
                localSubscriptions,
                subscriptions,
                sizeof(Subscription) * localCount
            );

            portEXIT_CRITICAL(&eventMux);

            Serial.printf(
                "[Event] %s | Value: %ld | Data: %s\n",
                typeName(event.type),
                static_cast<long>(event.value),
                event.text
            );

            for (uint8_t i = 0; i < localCount; i++) {

                if (localSubscriptions[i].type == event.type) {

                    localSubscriptions[i].handler(event);
                }
            }
        }
    }

    void printStatus(Stream& out) {

        uint32_t posted;
        uint32_t dispatched;
        uint32_t dropped;

        uint8_t pending;
        uint8_t listeners;

        portENTER_CRITICAL(&eventMux);

        posted = totalPosted;
        dispatched = totalDispatched;
        dropped = totalDropped;

        pending = queueCount;
        listeners = subscriptionCount;

        portEXIT_CRITICAL(&eventMux);

        out.println();
        out.println("========== EVENT SYSTEM ==========");

        out.printf(
            "Events Posted: %lu\n",
            static_cast<unsigned long>(posted)
        );

        out.printf(
            "Events Dispatched: %lu\n",
            static_cast<unsigned long>(dispatched)
        );

        out.printf(
            "Events Dropped: %lu\n",
            static_cast<unsigned long>(dropped)
        );

        out.printf(
            "Pending Events: %u/%u\n",
            static_cast<unsigned int>(pending),
            static_cast<unsigned int>(QUEUE_CAPACITY)
        );

        out.printf(
            "Registered Listeners: %u/%u\n",
            static_cast<unsigned int>(listeners),
            static_cast<unsigned int>(MAX_SUBSCRIPTIONS)
        );

        out.println("==================================");
        out.println();
    }

}
