#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Incremental dominant-colour extraction for decoded RGB565 album artwork.
// The caller supplies a persistent image buffer (normally the cover cache)
// and advances the scan with a small pixel budget from the UI update loop.
namespace CoverPalette {

class Extractor {
public:
    static constexpr uint16_t BIN_COUNT = 4096; // 4 bits per RGB channel.
    static constexpr uint16_t BIN_CANDIDATES_PER_UPDATE = 96;

    Extractor() { resetState(); }

    bool begin(const uint16_t* pixels, uint16_t width, uint16_t height, uint32_t generation) {
        cancel();
        if (pixels == nullptr || width == 0 || height == 0) return false;

        pixels_ = pixels;
        pixelCount_ = static_cast<size_t>(width) * static_cast<size_t>(height);
        cursor_ = 0;
        generation_ = generation;
        phase_ = Phase::Histogram;
        resultValid_ = false;
        resultColor_ = 0;
        memset(histogram_, 0, sizeof(histogram_));
        return true;
    }

    // Returns true only when the complete scan has finished. Pixel phases
    // process at most pixelBudget image pixels; histogram selection processes
    // at most BIN_CANDIDATES_PER_UPDATE bin candidates per call.
    bool process(size_t pixelBudget) {
        if (!active() || pixelBudget == 0) return false;

        const size_t end = (cursor_ + pixelBudget < pixelCount_)
            ? cursor_ + pixelBudget : pixelCount_;

        if (phase_ == Phase::Histogram) {
            for (; cursor_ < end; ++cursor_) {
                uint8_t r, g, b;
                decode565(pixels_[cursor_], r, g, b);
                if (max3(r, g, b) < 20) continue; // Ignore near-black canvas noise.
                const uint16_t bin = makeBin(r, g, b);
                if (histogram_[bin] != UINT16_MAX) ++histogram_[bin];
            }

            if (cursor_ < pixelCount_) return false;

            // Move to a separately budgeted neighbourhood-selection phase.
            phase_ = Phase::Selection;
            selectionCursor_ = 0;
            bestNeighborhoodCount_ = 0;
            bestCenterCount_ = 0;
            bestBin_ = 0;
            return false;
        }

        if (phase_ == Phase::Selection) {
            // Histogram neighbourhood search is also budgeted. Do not scan all
            // 4096 bins in one UI frame after the pixel histogram has completed.
            const uint16_t end = static_cast<uint16_t>(
                selectionCursor_ + BIN_CANDIDATES_PER_UPDATE < BIN_COUNT
                    ? selectionCursor_ + BIN_CANDIDATES_PER_UPDATE : BIN_COUNT);
            for (; selectionCursor_ < end; ++selectionCursor_) {
                const uint16_t r4 = static_cast<uint16_t>((selectionCursor_ >> 8U) & 0x0FU);
                const uint16_t g4 = static_cast<uint16_t>((selectionCursor_ >> 4U) & 0x0FU);
                const uint16_t b4 = static_cast<uint16_t>(selectionCursor_ & 0x0FU);
                const uint16_t rMin = r4 == 0 ? 0 : static_cast<uint16_t>(r4 - 1U);
                const uint16_t rMax = r4 == 15 ? 15 : static_cast<uint16_t>(r4 + 1U);
                const uint16_t gMin = g4 == 0 ? 0 : static_cast<uint16_t>(g4 - 1U);
                const uint16_t gMax = g4 == 15 ? 15 : static_cast<uint16_t>(g4 + 1U);
                const uint16_t bMin = b4 == 0 ? 0 : static_cast<uint16_t>(b4 - 1U);
                const uint16_t bMax = b4 == 15 ? 15 : static_cast<uint16_t>(b4 + 1U);

                uint32_t neighbourhood = 0;
                for (uint16_t nr = rMin; nr <= rMax; ++nr) {
                    for (uint16_t ng = gMin; ng <= gMax; ++ng) {
                        for (uint16_t nb = bMin; nb <= bMax; ++nb) {
                            const uint16_t bin = static_cast<uint16_t>(
                                (nr << 8U) | (ng << 4U) | nb);
                            neighbourhood += histogram_[bin];
                        }
                    }
                }

                const uint16_t centerCount = histogram_[selectionCursor_];
                if (neighbourhood > bestNeighborhoodCount_ ||
                    (neighbourhood == bestNeighborhoodCount_ && centerCount > bestCenterCount_)) {
                    bestNeighborhoodCount_ = neighbourhood;
                    bestCenterCount_ = centerCount;
                    bestBin_ = selectionCursor_;
                }
            }

            if (selectionCursor_ < BIN_COUNT) return false;

            // Ignore tiny isolated regions, but keep the threshold low enough
            // for album covers with many colours and no single large flat area.
            const size_t minimumCluster = pixelCount_ / 250U > 8U
                ? pixelCount_ / 250U : 8U;
            if (bestNeighborhoodCount_ < minimumCluster) {
                finish(false);
                return true;
            }

            dominantR4_ = static_cast<uint16_t>((bestBin_ >> 8U) & 0x0FU);
            dominantG4_ = static_cast<uint16_t>((bestBin_ >> 4U) & 0x0FU);
            dominantB4_ = static_cast<uint16_t>(bestBin_ & 0x0FU);
            phase_ = Phase::Refine;
            cursor_ = 0;
            sumR_ = sumG_ = sumB_ = 0;
            refineSamples_ = 0;
            return false;
        }

        if (phase_ == Phase::Refine) {
            for (; cursor_ < end; ++cursor_) {
                uint8_t r, g, b;
                decode565(pixels_[cursor_], r, g, b);
                if (max3(r, g, b) < 20) continue;
                if (!nearDominantBin(r, g, b)) continue;
                sumR_ += r;
                sumG_ += g;
                sumB_ += b;
                ++refineSamples_;
            }

            if (cursor_ < pixelCount_) return false;
            if (refineSamples_ < 8) {
                finish(false);
                return true;
            }

            const uint8_t r = static_cast<uint8_t>(sumR_ / refineSamples_);
            const uint8_t g = static_cast<uint8_t>(sumG_ / refineSamples_);
            const uint8_t b = static_cast<uint8_t>(sumB_ / refineSamples_);
            resultColor_ = static_cast<uint16_t>(
                ((static_cast<uint16_t>(r >> 3U) & 0x1FU) << 11U) |
                ((static_cast<uint16_t>(g >> 2U) & 0x3FU) << 5U) |
                (static_cast<uint16_t>(b >> 3U) & 0x1FU));
            finish(true);
            return true;
        }

        return false;
    }

    void cancel() {
        pixels_ = nullptr;
        pixelCount_ = 0;
        cursor_ = 0;
        selectionCursor_ = 0;
        bestNeighborhoodCount_ = 0;
        bestCenterCount_ = 0;
        bestBin_ = 0;
        phase_ = Phase::Idle;
        resultValid_ = false;
        resultColor_ = 0;
    }

    bool active() const { return phase_ != Phase::Idle; }
    bool hasResult() const { return resultValid_; }
    uint16_t resultColor() const { return resultColor_; }
    uint32_t generation() const { return generation_; }
    size_t pixelCount() const { return pixelCount_; }

private:
    enum class Phase : uint8_t { Idle, Histogram, Selection, Refine };

    const uint16_t* pixels_ = nullptr;
    size_t pixelCount_ = 0;
    size_t cursor_ = 0;
    uint16_t selectionCursor_ = 0;
    uint32_t generation_ = 0;
    Phase phase_ = Phase::Idle;
    uint16_t histogram_[BIN_COUNT] = {};
    uint16_t dominantR4_ = 0;
    uint16_t dominantG4_ = 0;
    uint16_t dominantB4_ = 0;
    uint32_t bestNeighborhoodCount_ = 0;
    uint16_t bestCenterCount_ = 0;
    uint16_t bestBin_ = 0;
    uint32_t sumR_ = 0;
    uint32_t sumG_ = 0;
    uint32_t sumB_ = 0;
    uint32_t refineSamples_ = 0;
    uint16_t resultColor_ = 0;
    bool resultValid_ = false;

    static uint8_t max3(uint8_t a, uint8_t b, uint8_t c) {
        uint8_t m = a > b ? a : b;
        return m > c ? m : c;
    }

    static void decode565(uint16_t pixel, uint8_t& r, uint8_t& g, uint8_t& b) {
        const uint8_t r5 = static_cast<uint8_t>((pixel >> 11U) & 0x1FU);
        const uint8_t g6 = static_cast<uint8_t>((pixel >> 5U) & 0x3FU);
        const uint8_t b5 = static_cast<uint8_t>(pixel & 0x1FU);
        r = static_cast<uint8_t>((r5 * 255U + 15U) / 31U);
        g = static_cast<uint8_t>((g6 * 255U + 31U) / 63U);
        b = static_cast<uint8_t>((b5 * 255U + 15U) / 31U);
    }

    static uint16_t makeBin(uint8_t r, uint8_t g, uint8_t b) {
        return static_cast<uint16_t>(((r >> 4U) << 8U) | ((g >> 4U) << 4U) | (b >> 4U));
    }

    static bool withinOne(uint8_t value, uint16_t center) {
        const int16_t delta = static_cast<int16_t>(value) - static_cast<int16_t>(center);
        return delta >= -1 && delta <= 1;
    }

    bool nearDominantBin(uint8_t r, uint8_t g, uint8_t b) const {
        return withinOne(static_cast<uint8_t>(r >> 4U), dominantR4_) &&
               withinOne(static_cast<uint8_t>(g >> 4U), dominantG4_) &&
               withinOne(static_cast<uint8_t>(b >> 4U), dominantB4_);
    }

    void finish(bool valid) {
        resultValid_ = valid;
        pixels_ = nullptr;
        phase_ = Phase::Idle;
        cursor_ = pixelCount_;
    }

    void resetState() {
        pixels_ = nullptr;
        pixelCount_ = 0;
        cursor_ = 0;
        selectionCursor_ = 0;
        generation_ = 0;
        phase_ = Phase::Idle;
        dominantR4_ = dominantG4_ = dominantB4_ = 0;
        bestNeighborhoodCount_ = 0;
        bestCenterCount_ = 0;
        bestBin_ = 0;
        sumR_ = sumG_ = sumB_ = 0;
        refineSamples_ = 0;
        resultColor_ = 0;
        resultValid_ = false;
    }
};

} // namespace CoverPalette
