#include "rgb_driver.h"

#include <Adafruit_NeoPixel.h>
#include <atomic>
#include <new>

namespace {

Adafruit_NeoPixel* strip = nullptr;
uint16_t ledCount = 0;
bool driverReady = false;

RgbDriver::Config activeConfig{};
std::atomic<uint8_t> incomingAudioLevel{0};
uint8_t smoothedAudioLevel = 0;

uint32_t lastFrameAt = 0;
uint16_t animationPhase = 0;
bool frameDirty = true;

uint8_t clamp8(uint16_t value) {
    return static_cast<uint8_t>(value > 255U ? 255U : value);
}

uint8_t brightnessToRaw(uint8_t percent) {
    return static_cast<uint8_t>((static_cast<uint16_t>(percent) * 255U + 50U) / 100U);
}

uint32_t wheel(uint8_t position) {
    if (strip == nullptr) return 0;
    position = static_cast<uint8_t>(255U - position);
    if (position < 85U) {
        return strip->Color(static_cast<uint8_t>(255U - position * 3U), 0,
                            static_cast<uint8_t>(position * 3U));
    }
    if (position < 170U) {
        position = static_cast<uint8_t>(position - 85U);
        return strip->Color(0, static_cast<uint8_t>(position * 3U),
                            static_cast<uint8_t>(255U - position * 3U));
    }
    position = static_cast<uint8_t>(position - 170U);
    return strip->Color(static_cast<uint8_t>(position * 3U),
                        static_cast<uint8_t>(255U - position * 3U), 0);
}

bool sameConfig(const RgbDriver::Config& a, const RgbDriver::Config& b) {
    return a.enabled == b.enabled && a.effect == b.effect &&
           a.brightness == b.brightness && a.speed == b.speed &&
           a.red == b.red && a.green == b.green && a.blue == b.blue &&
           a.sensitivity == b.sensitivity;
}

void fillSolid(uint8_t level) {
    const uint8_t r = static_cast<uint8_t>(static_cast<uint16_t>(activeConfig.red) * level / 255U);
    const uint8_t g = static_cast<uint8_t>(static_cast<uint16_t>(activeConfig.green) * level / 255U);
    const uint8_t b = static_cast<uint8_t>(static_cast<uint16_t>(activeConfig.blue) * level / 255U);
    const uint32_t color = strip->Color(r, g, b);
    for (uint16_t i = 0; i < ledCount; ++i) strip->setPixelColor(i, color);
}

void updateAudioEnvelope() {
    const uint16_t source = incomingAudioLevel.load(std::memory_order_relaxed);
    const uint16_t boosted = source * activeConfig.sensitivity / 5U;
    const uint8_t target = clamp8(boosted);

    // Speed controls the envelope response for both audio-reactive effects.
    // Low values react smoothly; high values follow transients more quickly.
    const uint16_t attackDivisor = static_cast<uint16_t>(12U - activeConfig.speed);
    const uint16_t releaseDivisor = static_cast<uint16_t>(18U - activeConfig.speed);
    if (target > smoothedAudioLevel) {
        const uint16_t difference = static_cast<uint16_t>(target - smoothedAudioLevel);
        const uint8_t rise = static_cast<uint8_t>(
            (difference + attackDivisor - 1U) / attackDivisor);
        smoothedAudioLevel = static_cast<uint8_t>(smoothedAudioLevel + rise);
    } else {
        const uint16_t difference = static_cast<uint16_t>(smoothedAudioLevel - target);
        const uint8_t fall = static_cast<uint8_t>(
            (difference + releaseDivisor - 1U) / releaseDivisor);
        smoothedAudioLevel = static_cast<uint8_t>(smoothedAudioLevel > fall
            ? smoothedAudioLevel - fall : 0U);
    }
}

} // namespace

namespace RgbDriver {

bool begin(int8_t pin, uint16_t count, uint8_t brightness) {
    driverReady = false;
    if (pin < 0 || count == 0 || brightness > 100) {
        Serial.println("[RGB] Not initialised: configure ENABLE_RGB, PIN_RGB_DATA and RGB_LED_COUNT first.");
        return false;
    }

    delete strip;
    strip = new (std::nothrow) Adafruit_NeoPixel(count, pin, NEO_GRB + NEO_KHZ800);
    if (strip == nullptr) {
        ledCount = 0;
        Serial.println("[RGB] NeoPixel allocation failed.");
        return false;
    }

    ledCount = count;
    activeConfig.brightness = brightness;
    strip->begin();
    strip->setBrightness(brightnessToRaw(activeConfig.brightness));
    strip->clear();
    strip->show();

    animationPhase = 0;
    smoothedAudioLevel = 0;
    incomingAudioLevel.store(0, std::memory_order_relaxed);
    frameDirty = true;
    driverReady = true;

    Serial.printf("[RGB] WS2812 ready | GPIO%d | %u LEDs | brightness=%u%%\n",
                  pin, static_cast<unsigned int>(count),
                  static_cast<unsigned int>(activeConfig.brightness));
    return true;
}

bool isReady() {
    return driverReady && strip != nullptr;
}

bool applyConfig(const Config& next) {
    const uint8_t effectValue = static_cast<uint8_t>(next.effect);
    if (effectValue > static_cast<uint8_t>(Effect::AudioMeter) ||
        next.brightness > 100 || next.speed < 1 || next.speed > 10 ||
        next.sensitivity < 1 || next.sensitivity > 10) {
        return false;
    }

    if (sameConfig(activeConfig, next)) return true;
    const bool brightnessChanged = activeConfig.brightness != next.brightness;
    const bool effectChanged = activeConfig.effect != next.effect ||
                               activeConfig.enabled != next.enabled;
    activeConfig = next;
    if (effectChanged) animationPhase = 0;

    if (isReady() && brightnessChanged) {
        strip->setBrightness(brightnessToRaw(activeConfig.brightness));
    }

    if (!activeConfig.enabled) smoothedAudioLevel = 0;
    frameDirty = true;
    return true;
}

Config getConfig() {
    return activeConfig;
}

Status getStatus() {
    Status status{};
    status.ready = isReady();
    status.ledCount = status.ready ? ledCount : 0;
    status.config = activeConfig;
    return status;
}

void setAudioLevel(uint8_t level) {
    incomingAudioLevel.store(level, std::memory_order_relaxed);
}

void setEffect(Effect effect) {
    Config next = activeConfig;
    if (effect == Effect::Off) {
        next.enabled = false;
    } else {
        next.enabled = true;
        next.effect = effect;
    }
    applyConfig(next);
}

void setStaticColor(uint8_t r, uint8_t g, uint8_t b) {
    Config next = activeConfig;
    next.red = r;
    next.green = g;
    next.blue = b;
    applyConfig(next);
}

void setBassLevel(uint8_t level) {
    setAudioLevel(level);
}

void update() {
    if (!isReady()) return;

    const uint32_t now = millis();
    const bool animated = activeConfig.enabled &&
        activeConfig.effect != Effect::Static;
    const uint32_t frameInterval = animated ? 20U : 0U;
    if (frameInterval > 0U && now - lastFrameAt < frameInterval) return;
    if (!frameDirty && !animated) return;
    lastFrameAt = now;

    if (!activeConfig.enabled) {
        strip->clear();
        strip->show();
        frameDirty = false;
        smoothedAudioLevel = 0;
        return;
    }

    const uint8_t phaseStep = activeConfig.speed;
    switch (activeConfig.effect) {
        case Effect::Static:
            fillSolid(255);
            break;

        case Effect::Breathing: {
            // A uint8_t intensity tops out at 255. A 510-step triangle
            // avoids wrapping 256 back to zero at the brightness peak.
            animationPhase = static_cast<uint16_t>((animationPhase + phaseStep) % 510U);
            const uint8_t level = static_cast<uint8_t>(animationPhase <= 255U
                ? animationPhase : 510U - animationPhase);
            fillSolid(level);
            break;
        }

        case Effect::Rainbow:
            animationPhase = static_cast<uint16_t>((animationPhase + phaseStep) & 0xFFU);
            for (uint16_t i = 0; i < ledCount; ++i) {
                const uint8_t hue = static_cast<uint8_t>(
                    (static_cast<uint32_t>(i) * 256U / ledCount + animationPhase) & 0xFFU);
                strip->setPixelColor(i, wheel(hue));
            }
            break;

        case Effect::ColorCycle:
            animationPhase = static_cast<uint16_t>((animationPhase + phaseStep) & 0xFFU);
            {
                const uint32_t color = wheel(static_cast<uint8_t>(animationPhase));
                for (uint16_t i = 0; i < ledCount; ++i) strip->setPixelColor(i, color);
            }
            break;

        case Effect::AudioPulse:
            updateAudioEnvelope();
            fillSolid(smoothedAudioLevel);
            break;

        case Effect::AudioMeter: {
            updateAudioEnvelope();
            const uint16_t lit = static_cast<uint16_t>(
                static_cast<uint32_t>(smoothedAudioLevel) * ledCount / 255U);
            for (uint16_t i = 0; i < ledCount; ++i) {
                strip->setPixelColor(i, i < lit
                    ? wheel(static_cast<uint8_t>(static_cast<uint32_t>(i) * 192U /
                                                   (ledCount == 0 ? 1U : ledCount)))
                    : 0U);
            }
            break;
        }

        default:
            strip->clear();
            break;
    }

    strip->show();
    frameDirty = false;
}

} // namespace RgbDriver
