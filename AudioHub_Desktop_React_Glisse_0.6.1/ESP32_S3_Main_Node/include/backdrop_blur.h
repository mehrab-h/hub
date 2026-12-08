#pragma once

// Stage 6.9.5 - less-cropped, clearer cover-art wallpaper.
//
// Pure integer code with no Arduino/TFT dependency, so the exact same functions
// run in the firmware and in tools/host_sim/backdrop_blur_test.cpp.
//
// Pipeline:
//   1. buildGrid()   : preserve the complete cover aspect ratio inside a 4:3 grid
//                      by edge-extending the sides/top where needed; no centre crop.
//                      Average into a denser grid and apply one light smoothing pass.
//   2. render()      : blend the grid toward the neutral page colour, then upscale
//                      with smooth interpolation. The denser grid retains more cover
//                      detail while keeping the backdrop soft enough for UI text.
//
// Pixel byte order: TJpgDec.setSwapBytes(true) + tft.pushImage() means the decoded
// cover buffer is byte-swapped RGB565. buildGrid() reads that order and render()
// writes that same order so tft.pushImage() can show the buffer directly.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace Backdrop {

constexpr int SCREEN_W = 320;
constexpr int SCREEN_H = 240;
constexpr int GRID_W = 80;
constexpr int GRID_H = 60;
constexpr int GRID_BYTES = GRID_W * GRID_H * 3;

// Set to false if a hardware test shows the cover buffer is NOT byte swapped.
constexpr bool COVER_BUFFER_IS_BYTE_SWAPPED = true;

struct Params {
    uint16_t baseNative565;  // neutral page/header colour (native RGB565)
    uint8_t strength;        // 0..255, how much of the cover colour is kept
    int16_t headerHeight;    // rows above this are exactly the base colour
    int16_t fadeHeight;      // rows over which the blur fades in under the header
    bool darkTheme;          // dark theme gets a soft vignette toward the bottom
};

inline uint16_t swap16(uint16_t v) {
    return static_cast<uint16_t>((v << 8) | (v >> 8));
}

inline void unpack565(uint16_t native, int& r, int& g, int& b) {
    r = (native >> 11) & 0x1F;
    g = (native >> 5) & 0x3F;
    b = native & 0x1F;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
}

inline int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

inline int smooth256(int f) {  // f 0..256 -> smoothstep 0..256
    return (f * f * (768 - 2 * f)) >> 16;
}

// Preserve the complete source artwork inside the 4:3 display grid. The image is
// scaled to fit without cropping or stretching; unused side/top cells extend the
// nearest edge colour so the blurred wallpaper still fills the screen.
// Returns false when the input is unusable.
inline bool buildGrid(const uint16_t* pixels, uint16_t w, uint16_t h, uint8_t* grid) {
    if (pixels == nullptr || grid == nullptr || w < GRID_W || h < GRID_H) return false;

    int contentW = GRID_W;
    int contentH = GRID_H;
    if (static_cast<uint32_t>(w) * GRID_H >= static_cast<uint32_t>(h) * GRID_W) {
        // Source is at least as wide as the display: fit full width, pad top/bottom.
        contentH = static_cast<int>((static_cast<uint32_t>(h) * GRID_W + w / 2U) / w);
        if (contentH < 1) contentH = 1;
        if (contentH > GRID_H) contentH = GRID_H;
    } else {
        // Source is taller/narrower: fit full height, pad left/right.
        contentW = static_cast<int>((static_cast<uint32_t>(w) * GRID_H + h / 2U) / h);
        if (contentW < 1) contentW = 1;
        if (contentW > GRID_W) contentW = GRID_W;
    }
    const int padX = (GRID_W - contentW) / 2;
    const int padY = (GRID_H - contentH) / 2;

    for (int gy = 0; gy < GRID_H; ++gy) {
        int localY = gy - padY;
        if (localY < 0) localY = 0;
        if (localY >= contentH) localY = contentH - 1;
        int y0 = (localY * static_cast<int>(h)) / contentH;
        int y1 = ((localY + 1) * static_cast<int>(h)) / contentH;
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > h) y1 = h;

        for (int gx = 0; gx < GRID_W; ++gx) {
            int localX = gx - padX;
            if (localX < 0) localX = 0;
            if (localX >= contentW) localX = contentW - 1;
            int x0 = (localX * static_cast<int>(w)) / contentW;
            int x1 = ((localX + 1) * static_cast<int>(w)) / contentW;
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > w) x1 = w;

            uint32_t sr = 0, sg = 0, sb = 0, n = 0;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    uint16_t pixel = pixels[static_cast<size_t>(y) * w + x];
                    if (COVER_BUFFER_IS_BYTE_SWAPPED) pixel = swap16(pixel);
                    int r, g, b;
                    unpack565(pixel, r, g, b);
                    sr += static_cast<uint32_t>(r);
                    sg += static_cast<uint32_t>(g);
                    sb += static_cast<uint32_t>(b);
                    ++n;
                }
            }
            if (n == 0) n = 1;
            uint8_t* cell = grid + (gy * GRID_W + gx) * 3;
            cell[0] = static_cast<uint8_t>(sr / n);
            cell[1] = static_cast<uint8_t>(sg / n);
            cell[2] = static_cast<uint8_t>(sb / n);
        }
    }

    // One light separable [1 4 1] pass keeps the denser grid detailed without
    // producing hard pixel boundaries after upscaling.
    uint8_t rowScratch[GRID_W * 3];
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            const int xl = x > 0 ? x - 1 : 0;
            const int xr = x < GRID_W - 1 ? x + 1 : GRID_W - 1;
            for (int c = 0; c < 3; ++c) {
                const int left = grid[(y * GRID_W + xl) * 3 + c];
                const int center = grid[(y * GRID_W + x) * 3 + c];
                const int right = grid[(y * GRID_W + xr) * 3 + c];
                rowScratch[x * 3 + c] = static_cast<uint8_t>((left + 4 * center + right + 3) / 6);
            }
        }
        memcpy(grid + y * GRID_W * 3, rowScratch, sizeof(rowScratch));
    }

    uint8_t columnScratch[GRID_H * 3];
    for (int x = 0; x < GRID_W; ++x) {
        for (int y = 0; y < GRID_H; ++y) {
            const int yu = y > 0 ? y - 1 : 0;
            const int yd = y < GRID_H - 1 ? y + 1 : GRID_H - 1;
            for (int c = 0; c < 3; ++c) {
                const int up = grid[(yu * GRID_W + x) * 3 + c];
                const int center = grid[(y * GRID_W + x) * 3 + c];
                const int down = grid[(yd * GRID_W + x) * 3 + c];
                columnScratch[y * 3 + c] = static_cast<uint8_t>((up + 4 * center + down + 3) / 6);
            }
        }
        for (int y = 0; y < GRID_H; ++y) {
            memcpy(grid + (y * GRID_W + x) * 3, columnScratch + y * 3, 3);
        }
    }
    return true;
}

// Scratch workspace for render(). Keep this outside the caller's task stack.
// The original implementation put roughly 6.7 KiB of temporary arrays in
// render()'s stack frame, which is unsafe on the ESP32-S3 Arduino loop task.
// All values fit in 8 bits except the 0..256 interpolation fraction.
struct RenderWorkspace {
    uint8_t tinted[GRID_W * GRID_H][3];
    uint8_t xi[SCREEN_W];
    uint16_t xf[SCREEN_W];
    uint8_t rowC[GRID_W][3];
};

static_assert(sizeof(RenderWorkspace) <= 16 * 1024,
              "Backdrop render workspace unexpectedly exceeds the 16 KiB budget");

// Render the full-screen backdrop (SCREEN_W x SCREEN_H, byte-swapped RGB565).
// The caller owns a persistent workspace (preferably static/global or in PSRAM),
// so no large temporary arrays are allocated on the calling task's stack.
inline void render(const uint8_t* grid, uint16_t* out, const Params& p,
                   RenderWorkspace& workspace) {
    if (grid == nullptr || out == nullptr) return;
    int baseR, baseG, baseB;
    unpack565(p.baseNative565, baseR, baseG, baseB);

    // Tint stage runs on the tiny grid: slightly richer colour, then pulled toward
    // the neutral base so the page stays calm and the panels keep their contrast.
    for (int i = 0; i < GRID_W * GRID_H; ++i) {
        int r = grid[i * 3], g = grid[i * 3 + 1], b = grid[i * 3 + 2];
        const int gray = (r * 77 + g * 150 + b * 29) >> 8;
        r = clamp255(gray + (((r - gray) * 300) >> 8));
        g = clamp255(gray + (((g - gray) * 300) >> 8));
        b = clamp255(gray + (((b - gray) * 300) >> 8));
        workspace.tinted[i][0] = static_cast<uint8_t>(baseR + (((r - baseR) * p.strength) >> 8));
        workspace.tinted[i][1] = static_cast<uint8_t>(baseG + (((g - baseG) * p.strength) >> 8));
        workspace.tinted[i][2] = static_cast<uint8_t>(baseB + (((b - baseB) * p.strength) >> 8));
    }

    // Horizontal sampling positions are the same for every row.
    for (int x = 0; x < SCREEN_W; ++x) {
        int pos = (((2 * x + 1) * GRID_W * 256) / (2 * SCREEN_W)) - 128;
        if (pos < 0) pos = 0;
        if (pos > (GRID_W - 1) * 256) pos = (GRID_W - 1) * 256;
        workspace.xi[x] = static_cast<uint8_t>(pos >> 8);
        workspace.xf[x] = static_cast<uint16_t>(smooth256(pos & 255));
    }

    static const uint8_t bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    for (int y = 0; y < SCREEN_H; ++y) {
        // Rows under the header fade from the exact neutral colour into the blur.
        int rowMix = 256;
        if (y < p.headerHeight) {
            rowMix = 0;
        } else if (p.fadeHeight > 0 && y < p.headerHeight + p.fadeHeight) {
            rowMix = smooth256(((y - p.headerHeight) * 256) / p.fadeHeight);
        }
        if (p.darkTheme) rowMix = (rowMix * (256 - (y * 60) / SCREEN_H)) >> 8;

        int pos = (((2 * y + 1) * GRID_H * 256) / (2 * SCREEN_H)) - 128;
        if (pos < 0) pos = 0;
        if (pos > (GRID_H - 1) * 256) pos = (GRID_H - 1) * 256;
        const int y0 = pos >> 8;
        const int y1 = y0 < GRID_H - 1 ? y0 + 1 : y0;
        const int fy = smooth256(pos & 255);
        for (int gx = 0; gx < GRID_W; ++gx) {
            for (int c = 0; c < 3; ++c) {
                const int a = workspace.tinted[y0 * GRID_W + gx][c];
                const int b = workspace.tinted[y1 * GRID_W + gx][c];
                const int base = c == 0 ? baseR : (c == 1 ? baseG : baseB);
                const int v = a + (((b - a) * fy) >> 8);
                workspace.rowC[gx][c] = static_cast<uint8_t>(base + (((v - base) * rowMix) >> 8));
            }
        }

        uint16_t* dst = out + static_cast<size_t>(y) * SCREEN_W;
        for (int x = 0; x < SCREEN_W; ++x) {
            const int x0 = workspace.xi[x];
            const int x1 = x0 < GRID_W - 1 ? x0 + 1 : x0;
            const int fx = workspace.xf[x];
            int r = workspace.rowC[x0][0] + (((static_cast<int>(workspace.rowC[x1][0]) - workspace.rowC[x0][0]) * fx) >> 8);
            int g = workspace.rowC[x0][1] + (((static_cast<int>(workspace.rowC[x1][1]) - workspace.rowC[x0][1]) * fx) >> 8);
            int b = workspace.rowC[x0][2] + (((static_cast<int>(workspace.rowC[x1][2]) - workspace.rowC[x0][2]) * fx) >> 8);
            if (rowMix > 0) {
                // 4x4 ordered dither hides RGB565 banding on the smooth gradient.
                const int d = bayer[((y & 3) << 2) | (x & 3)];
                r = clamp255(r + (d >> 1));
                g = clamp255(g + (d >> 2));
                b = clamp255(b + (d >> 1));
            }
            uint16_t native = static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
            if (rowMix == 0) native = p.baseNative565;  // header rows: exact base
            dst[x] = swap16(native);
        }
    }
}

}  // namespace Backdrop
