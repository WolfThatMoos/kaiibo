// The screenshot's PNG, from a frame in libultrahand's order (tests/shot_check.py reads it).
//   shot_test <out dir>: writes 448x720.png and 672x1080.png with the pixels expected.
#include "../source/shot.hpp"

#include <cstdio>
#include <string>
#include <vector>

static uint16_t pixel(uint32_t x, uint32_t y) { // every nibble varies, alpha too
    return uint16_t(((x * 7 + y) & 0xF) | ((x + y * 3) & 0xF) << 4 | ((x ^ y) & 0xF) << 8 | ((x / 3 + y) & 0xF) << 12);
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const uint32_t sizes[2][2] = {{448, 720}, {672, 1080}};
    for (auto& s : sizes) {
        const uint32_t w = s[0], h = s[1], rows = (h + 127) & ~127u;
        std::vector<uint16_t> frame(size_t(w) * rows, 0);
        std::vector<char> used(frame.size(), 0);
        for (uint32_t y = 0; y < h; y++)
            for (uint32_t x = 0; x < w; x++) {
                const uint32_t o = shot::offset(x, y, w);
                if (o >= frame.size() || used[o]) { std::printf("FAIL: offset %ux%u (%u,%u)\n", w, h, x, y); return 1; }
                used[o] = 1;
                frame[o] = pixel(x, y);
            }
        const std::string path = std::string(argv[1]) + "/" + std::to_string(w) + "x" + std::to_string(h) + ".png";
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (!shot::writePng(f, frame.data(), w, h) || std::fclose(f)) { std::printf("FAIL: write\n"); return 1; }
    }
    return 0;
}
