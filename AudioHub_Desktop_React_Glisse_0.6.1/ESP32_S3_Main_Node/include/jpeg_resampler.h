#pragma once

#include <stddef.h>
#include <stdint.h>

// Exact nearest-neighbour tile-to-target resampler used by TJpg_Decoder's
// callback. It visits only target pixels mapped to the current decoder tile,
// instead of scanning the complete target image for every 16x16 source tile.
namespace JpegResampler {

inline uint32_t ceilDiv(uint32_t numerator, uint32_t denominator) {
    return denominator == 0 ? 0 : (numerator + denominator - 1U) / denominator;
}

inline size_t copyTile(uint16_t sourceWidth, uint16_t sourceHeight,
                       uint16_t targetWidth, uint16_t targetHeight,
                       int16_t tileX, int16_t tileY,
                       uint16_t tileWidth, uint16_t tileHeight,
                       const uint16_t* tilePixels, uint16_t* targetPixels) {
    if (sourceWidth == 0 || sourceHeight == 0 || targetWidth == 0 || targetHeight == 0 ||
        tileX < 0 || tileY < 0 || tileWidth == 0 || tileHeight == 0 ||
        tilePixels == nullptr || targetPixels == nullptr) return 0;

    const uint32_t sx0 = static_cast<uint32_t>(tileX);
    const uint32_t sy0 = static_cast<uint32_t>(tileY);
    const uint32_t sx1 = sx0 + tileWidth;
    const uint32_t sy1 = sy0 + tileHeight;
    if (sx0 >= sourceWidth || sy0 >= sourceHeight ||
        sx1 > sourceWidth || sy1 > sourceHeight) return 0;

    // For sourceX=floor(targetX*sourceWidth/targetWidth), these are the
    // exact half-open target bounds whose samples belong to this tile.
    uint32_t tx0 = ceilDiv(sx0 * targetWidth, sourceWidth);
    uint32_t tx1 = ceilDiv(sx1 * targetWidth, sourceWidth);
    uint32_t ty0 = ceilDiv(sy0 * targetHeight, sourceHeight);
    uint32_t ty1 = ceilDiv(sy1 * targetHeight, sourceHeight);
    if (tx1 > targetWidth) tx1 = targetWidth;
    if (ty1 > targetHeight) ty1 = targetHeight;

    size_t copied = 0;
    for (uint32_t ty = ty0; ty < ty1; ++ty) {
        const uint32_t sourceY = (ty * sourceHeight) / targetHeight;
        if (sourceY < sy0 || sourceY >= sy1) continue;
        const size_t sourceRow = static_cast<size_t>(sourceY - sy0) * tileWidth;
        const size_t targetRow = static_cast<size_t>(ty) * targetWidth;
        for (uint32_t tx = tx0; tx < tx1; ++tx) {
            const uint32_t sourceX = (tx * sourceWidth) / targetWidth;
            if (sourceX < sx0 || sourceX >= sx1) continue;
            targetPixels[targetRow + tx] = tilePixels[sourceRow + (sourceX - sx0)];
            ++copied;
        }
    }
    return copied;
}

} // namespace JpegResampler
