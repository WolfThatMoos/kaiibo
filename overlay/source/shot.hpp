// SPDX-License-Identifier: GPL-2.0-only
// The overlay's own screenshot (the console's capture leaves Ultrahand out).
// No screen code here, so the Mac tests it.
#pragma once
#include <cstdint>
#include <cstdio>

namespace shot {

/// Where pixel (x, y) is in libultrahand's frame: RGBA4444 (red in the low
/// four bits), in its block-linear order (Renderer::getPixelOffset), for a
/// frame `width` pixels wide.
inline uint32_t offset(uint32_t x, uint32_t y, uint32_t width) {
    const uint32_t stride = ((width / 2) >> 4) << 3;
    return ((((y >> 7) * stride) + ((x >> 5) << 3)) << 9) + ((y & 0x78u) << 5) + ((y & 6u) << 4) +
           ((y & 1u) << 3) + ((x & 16u) << 3) + ((x & 8u) << 1) + (x & 7u);
}

/// Writes the frame as a PNG, put over black (the game behind it is not in the
/// frame). False if writing failed.
bool writePng(std::FILE* file, const uint16_t* frame, uint32_t width, uint32_t height);

} // namespace shot
