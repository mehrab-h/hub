#include "cover_backdrop_renderer.h"

#include <string.h>

namespace CoverBackdrop {
namespace {

struct Rgb8 { uint8_t r, g, b; };

Rgb8 decode565(uint16_t c) {
    Rgb8 out;
    const uint8_t r5 = static_cast<uint8_t>((c >> 11U) & 0x1FU);
    const uint8_t g6 = static_cast<uint8_t>((c >> 5U) & 0x3FU);
    const uint8_t b5 = static_cast<uint8_t>(c & 0x1FU);
    out.r = static_cast<uint8_t>((r5 * 255U + 15U) / 31U);
    out.g = static_cast<uint8_t>((g6 * 255U + 31U) / 63U);
    out.b = static_cast<uint8_t>((b5 * 255U + 15U) / 31U);
    return out;
}

uint16_t encode565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((static_cast<uint16_t>(r >> 3U) & 0x1FU) << 11U) |
                                 ((static_cast<uint16_t>(g >> 2U) & 0x3FU) << 5U) |
                                 (static_cast<uint16_t>(b >> 3U) & 0x1FU));
}

uint8_t lerp8(uint8_t a, uint8_t b, uint16_t t) {
    return static_cast<uint8_t>((static_cast<uint32_t>(a) * (256U - t) +
                                 static_cast<uint32_t>(b) * t + 128U) >> 8U);
}

uint16_t lerp565(uint16_t a, uint16_t b, uint16_t t) {
    const Rgb8 aa = decode565(a);
    const Rgb8 bb = decode565(b);
    return encode565(lerp8(aa.r, bb.r, t), lerp8(aa.g, bb.g, t), lerp8(aa.b, bb.b, t));
}

uint16_t applyReadableOverlay(uint16_t colour, bool darkMode) {
    // Preserve visible album colour while keeping the wallpaper subdued below foreground text.
    return lerp565(colour, darkMode ? 0x0000 : 0xFFFF, darkMode ? 145U : 168U);
}

} // namespace

Builder::Builder()
    : source_(nullptr), sourceWidth_(0), sourceHeight_(0), output_(nullptr),
      lowA_(nullptr), lowB_(nullptr), generation_(0), darkMode_(true),
      phase_(Phase::Idle), cursor_(0), cropX_(0), cropY_(0),
      cropWidth_(0), cropHeight_(0) {}

bool Builder::begin(const uint16_t* source, uint16_t sourceWidth, uint16_t sourceHeight,
                    uint16_t* output, uint16_t* lowA, uint16_t* lowB,
                    uint32_t generation, bool darkMode) {
    cancel();
    if (source == nullptr || sourceWidth == 0 || sourceHeight == 0 ||
        output == nullptr || lowA == nullptr || lowB == nullptr) return false;

    source_ = source;
    sourceWidth_ = sourceWidth;
    sourceHeight_ = sourceHeight;
    output_ = output;
    lowA_ = lowA;
    lowB_ = lowB;
    generation_ = generation;
    darkMode_ = darkMode;
    cursor_ = 0;

    // Center-crop to the full display aspect ratio before scaling to the wallpaper.
    const float sourceAspect = static_cast<float>(sourceWidth_) / sourceHeight_;
    const float outputAspect = static_cast<float>(OUTPUT_WIDTH) / OUTPUT_HEIGHT;
    cropX_ = 0.0f;
    cropY_ = 0.0f;
    cropWidth_ = static_cast<float>(sourceWidth_);
    cropHeight_ = static_cast<float>(sourceHeight_);
    if (sourceAspect > outputAspect) {
        cropWidth_ = static_cast<float>(sourceHeight_) * outputAspect;
        cropX_ = (static_cast<float>(sourceWidth_) - cropWidth_) * 0.5f;
    } else if (sourceAspect < outputAspect) {
        cropHeight_ = static_cast<float>(sourceWidth_) / outputAspect;
        cropY_ = (static_cast<float>(sourceHeight_) - cropHeight_) * 0.5f;
    }

    memset(lowA_, 0, LOW_PIXELS * sizeof(uint16_t));
    memset(lowB_, 0, LOW_PIXELS * sizeof(uint16_t));
    phase_ = Phase::Sample;
    return true;
}

uint16_t Builder::sampleSource(uint16_t x, uint16_t y) const {
    const float fx = cropX_ + ((static_cast<float>(x) + 0.5f) * cropWidth_ / LOW_WIDTH);
    const float fy = cropY_ + ((static_cast<float>(y) + 0.5f) * cropHeight_ / LOW_HEIGHT);
    uint16_t sx = static_cast<uint16_t>(fx);
    uint16_t sy = static_cast<uint16_t>(fy);
    if (sx >= sourceWidth_) sx = sourceWidth_ - 1U;
    if (sy >= sourceHeight_) sy = sourceHeight_ - 1U;
    return source_[static_cast<size_t>(sy) * sourceWidth_ + sx];
}

uint16_t Builder::blurHorizontal(uint16_t x, uint16_t y) const {
    // An 11-tap separable Gaussian-like kernel creates a genuinely soft wallpaper,
    // rather than merely enlarging a low-resolution cover thumbnail.
    static constexpr uint8_t weights[11] = {1, 3, 6, 10, 15, 18, 15, 10, 6, 3, 1};
    static constexpr uint16_t weightSum = 88;
    uint32_t r = 0, g = 0, b = 0;
    for (int16_t k = -5; k <= 5; ++k) {
        int16_t sx = static_cast<int16_t>(x) + k;
        if (sx < 0) sx = 0;
        if (sx >= LOW_WIDTH) sx = LOW_WIDTH - 1;
        const uint8_t weight = weights[k + 5];
        const Rgb8 c = decode565(lowA_[static_cast<size_t>(y) * LOW_WIDTH + static_cast<uint16_t>(sx)]);
        r += static_cast<uint32_t>(c.r) * weight;
        g += static_cast<uint32_t>(c.g) * weight;
        b += static_cast<uint32_t>(c.b) * weight;
    }
    return encode565(static_cast<uint8_t>(r / weightSum),
                     static_cast<uint8_t>(g / weightSum),
                     static_cast<uint8_t>(b / weightSum));
}

uint16_t Builder::blurVertical(uint16_t x, uint16_t y) const {
    static constexpr uint8_t weights[11] = {1, 3, 6, 10, 15, 18, 15, 10, 6, 3, 1};
    static constexpr uint16_t weightSum = 88;
    uint32_t r = 0, g = 0, b = 0;
    for (int16_t k = -5; k <= 5; ++k) {
        int16_t sy = static_cast<int16_t>(y) + k;
        if (sy < 0) sy = 0;
        if (sy >= LOW_HEIGHT) sy = LOW_HEIGHT - 1;
        const uint8_t weight = weights[k + 5];
        const Rgb8 c = decode565(lowB_[static_cast<size_t>(static_cast<uint16_t>(sy)) * LOW_WIDTH + x]);
        r += static_cast<uint32_t>(c.r) * weight;
        g += static_cast<uint32_t>(c.g) * weight;
        b += static_cast<uint32_t>(c.b) * weight;
    }
    return encode565(static_cast<uint8_t>(r / weightSum),
                     static_cast<uint8_t>(g / weightSum),
                     static_cast<uint8_t>(b / weightSum));
}

uint16_t Builder::upscalePixel(uint16_t x, uint16_t y) const {
    const uint32_t fx = (static_cast<uint32_t>(x) * (LOW_WIDTH - 1U) * 256U) / (OUTPUT_WIDTH - 1U);
    const uint32_t fy = (static_cast<uint32_t>(y) * (LOW_HEIGHT - 1U) * 256U) / (OUTPUT_HEIGHT - 1U);
    const uint16_t x0 = static_cast<uint16_t>(fx >> 8U);
    const uint16_t y0 = static_cast<uint16_t>(fy >> 8U);
    const uint16_t x1 = x0 + 1U < LOW_WIDTH ? x0 + 1U : x0;
    const uint16_t y1 = y0 + 1U < LOW_HEIGHT ? y0 + 1U : y0;
    const uint16_t tx = static_cast<uint16_t>(fx & 0xFFU);
    const uint16_t ty = static_cast<uint16_t>(fy & 0xFFU);

    const Rgb8 c00 = decode565(lowA_[static_cast<size_t>(y0) * LOW_WIDTH + x0]);
    const Rgb8 c10 = decode565(lowA_[static_cast<size_t>(y0) * LOW_WIDTH + x1]);
    const Rgb8 c01 = decode565(lowA_[static_cast<size_t>(y1) * LOW_WIDTH + x0]);
    const Rgb8 c11 = decode565(lowA_[static_cast<size_t>(y1) * LOW_WIDTH + x1]);

    const uint8_t topR = lerp8(c00.r, c10.r, tx);
    const uint8_t topG = lerp8(c00.g, c10.g, tx);
    const uint8_t topB = lerp8(c00.b, c10.b, tx);
    const uint8_t botR = lerp8(c01.r, c11.r, tx);
    const uint8_t botG = lerp8(c01.g, c11.g, tx);
    const uint8_t botB = lerp8(c01.b, c11.b, tx);
    const uint16_t smooth = encode565(lerp8(topR, botR, ty),
                                      lerp8(topG, botG, ty),
                                      lerp8(topB, botB, ty));
    return applyReadableOverlay(smooth, darkMode_);
}

bool Builder::process(size_t pixelBudget) {
    if (!active() || pixelBudget == 0) return complete();

    if (phase_ == Phase::Sample) {
        const size_t end = cursor_ + pixelBudget < LOW_PIXELS ? cursor_ + pixelBudget : LOW_PIXELS;
        for (; cursor_ < end; ++cursor_) {
            const uint16_t x = static_cast<uint16_t>(cursor_ % LOW_WIDTH);
            const uint16_t y = static_cast<uint16_t>(cursor_ / LOW_WIDTH);
            lowA_[cursor_] = sampleSource(x, y);
        }
        if (cursor_ >= LOW_PIXELS) { phase_ = Phase::BlurHorizontal; cursor_ = 0; }
        return false;
    }

    if (phase_ == Phase::BlurHorizontal) {
        const size_t end = cursor_ + pixelBudget < LOW_PIXELS ? cursor_ + pixelBudget : LOW_PIXELS;
        for (; cursor_ < end; ++cursor_) {
            const uint16_t x = static_cast<uint16_t>(cursor_ % LOW_WIDTH);
            const uint16_t y = static_cast<uint16_t>(cursor_ / LOW_WIDTH);
            lowB_[cursor_] = blurHorizontal(x, y);
        }
        if (cursor_ >= LOW_PIXELS) { phase_ = Phase::BlurVertical; cursor_ = 0; }
        return false;
    }

    if (phase_ == Phase::BlurVertical) {
        const size_t end = cursor_ + pixelBudget < LOW_PIXELS ? cursor_ + pixelBudget : LOW_PIXELS;
        for (; cursor_ < end; ++cursor_) {
            const uint16_t x = static_cast<uint16_t>(cursor_ % LOW_WIDTH);
            const uint16_t y = static_cast<uint16_t>(cursor_ / LOW_WIDTH);
            lowA_[cursor_] = blurVertical(x, y);
        }
        if (cursor_ >= LOW_PIXELS) { phase_ = Phase::Upscale; cursor_ = 0; }
        return false;
    }

    if (phase_ == Phase::Upscale) {
        const size_t end = cursor_ + pixelBudget < OUTPUT_PIXELS ? cursor_ + pixelBudget : OUTPUT_PIXELS;
        for (; cursor_ < end; ++cursor_) {
            const uint16_t x = static_cast<uint16_t>(cursor_ % OUTPUT_WIDTH);
            const uint16_t y = static_cast<uint16_t>(cursor_ / OUTPUT_WIDTH);
            output_[cursor_] = upscalePixel(x, y);
        }
        if (cursor_ >= OUTPUT_PIXELS) phase_ = Phase::Complete;
        return complete();
    }

    return complete();
}

void Builder::cancel() {
    source_ = nullptr;
    sourceWidth_ = sourceHeight_ = 0;
    output_ = lowA_ = lowB_ = nullptr;
    cursor_ = 0;
    phase_ = Phase::Idle;
}

bool Builder::active() const { return phase_ != Phase::Idle && phase_ != Phase::Complete; }
bool Builder::complete() const { return phase_ == Phase::Complete; }
uint32_t Builder::generation() const { return generation_; }

uint8_t Builder::progressPercent() const {
    switch (phase_) {
        case Phase::Sample: return static_cast<uint8_t>((cursor_ * 20U) / LOW_PIXELS);
        case Phase::BlurHorizontal: return static_cast<uint8_t>(20U + (cursor_ * 15U) / LOW_PIXELS);
        case Phase::BlurVertical: return static_cast<uint8_t>(35U + (cursor_ * 15U) / LOW_PIXELS);
        case Phase::Upscale: return static_cast<uint8_t>(50U + (cursor_ * 50U) / OUTPUT_PIXELS);
        case Phase::Complete: return 100;
        default: return 0;
    }
}

} // namespace CoverBackdrop
