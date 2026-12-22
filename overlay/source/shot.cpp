// SPDX-License-Identifier: GPL-2.0-only
#include "shot.hpp"

#include <vector>

namespace shot {
namespace {

uint32_t crcTable(uint32_t n) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++)
        c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    return c;
}

/// A PNG written as it goes: no copy of the picture is kept (a 1080-row frame
/// would be 2 MB more), only one row. The pixels are stored, not compressed.
class Writer {
public:
    explicit Writer(std::FILE* file) : m_file(file) {
        for (uint32_t n = 0; n < 256; n++)
            m_table[n] = crcTable(n);
    }

    void raw(const void* data, size_t size) {
        if (m_ok && std::fwrite(data, 1, size, m_file) != size)
            m_ok = false;
    }
    void be32(uint32_t v) {
        const uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
        raw(b, 4);
    }

    void begin(const char* type, uint32_t size) {
        be32(size);
        m_crc = 0xFFFFFFFFu;
        data(type, 4);
    }
    /// Chunk data (and its CRC).
    void data(const void* p, size_t size) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < size; i++)
            m_crc = m_table[(m_crc ^ b[i]) & 0xFF] ^ (m_crc >> 8);
        raw(p, size);
    }
    void end() { be32(m_crc ^ 0xFFFFFFFFu); }

    bool ok() const { return m_ok; }

private:
    std::FILE* m_file;
    uint32_t m_table[256];
    uint32_t m_crc = 0;
    bool m_ok = true;
};

} // namespace

bool writePng(std::FILE* file, const uint16_t* frame, uint32_t width, uint32_t height) {
    if (!file || !frame || !width || !height || width * 3 + 1 > 0xFFFF)
        return false;
    Writer w(file);
    static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    w.raw(signature, 8);

    const uint8_t header[13] = {uint8_t(width >> 24),  uint8_t(width >> 16),  uint8_t(width >> 8),  uint8_t(width),
                                uint8_t(height >> 24), uint8_t(height >> 16), uint8_t(height >> 8), uint8_t(height),
                                8, 2, 0, 0, 0}; // 8-bit RGB
    w.begin("IHDR", 13);
    w.data(header, 13);
    w.end();

    // zlib: one stored deflate block a row (a filter byte, then RGB).
    const uint32_t row = width * 3 + 1;
    w.begin("IDAT", 2 + height * (5 + row) + 4);
    const uint8_t zlib[2] = {0x78, 0x01};
    w.data(zlib, 2);
    std::vector<uint8_t> line(row);
    uint32_t a1 = 1, a2 = 0; // Adler-32 of the rows
    for (uint32_t y = 0; y < height; y++) {
        line[0] = 0;
        for (uint32_t x = 0; x < width; x++) {
            const uint16_t p = frame[offset(x, y, width)];
            const uint32_t alpha = p >> 12;
            for (int c = 0; c < 3; c++) // (each 4-bit value times 17 is its 8-bit one; over black)
                line[1 + x * 3 + c] = uint8_t(((p >> (4 * c)) & 0xF) * 17 * alpha / 15);
        }
        const uint8_t block[5] = {uint8_t(y + 1 == height), uint8_t(row), uint8_t(row >> 8), uint8_t(~row),
                                  uint8_t(~row >> 8)};
        w.data(block, 5);
        w.data(line.data(), row);
        for (uint8_t b : line) {
            a1 = (a1 + b) % 65521;
            a2 = (a2 + a1) % 65521;
        }
    }
    const uint8_t adler[4] = {uint8_t(a2 >> 8), uint8_t(a2), uint8_t(a1 >> 8), uint8_t(a1)};
    w.data(adler, 4);
    w.end();

    w.begin("IEND", 0);
    w.end();
    return w.ok();
}

} // namespace shot
