#include "TextureGen.h"
#include <cmath>
#include <algorithm>

namespace TextureGen {

float hash2(int x, int y) {
    int n = x * 374761393 + y * 668265263;
    n = (n ^ (n >> 13)) * 1274126177;
    n = n ^ (n >> 16);
    return (n & 0x7fffffff) / float(0x7fffffff);
}

float valueNoise(float x, float y) {
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - x0, fy = y - y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = lerp(hash2(x0, y0), hash2(x0 + 1, y0), fx);
    float b = lerp(hash2(x0, y0 + 1), hash2(x0 + 1, y0 + 1), fx);
    return lerp(a, b, fy);
}

float fbm(float x, float y) {
    float total = 0, amp = 1, freq = 1, maxV = 0;
    for (int o = 0; o < 4; o++) {
        total += valueNoise(x * freq, y * freq) * amp;
        maxV += amp;
        amp *= 0.5f;
        freq *= 2.0f;
    }
    return total / maxV;
}

Texture generateCheckerboard(int size, uint32_t color1, uint32_t color2) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    int checkSize = size / 8;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int checkX = x / checkSize;
            int checkY = y / checkSize;
            tex.data[y * size + x] = ((checkX + checkY) & 1) ? color1 : color2;
        }
    }
    return tex;
}

Texture generateBrick(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    uint32_t redBrick = 0xFFCC4433;
    uint32_t greyMortar = 0xFFAAAAAA;

    int brickWidth = size / 4;
    int brickHeight = size / 6;
    int mortarSize = 2;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int by = (y % (brickHeight + mortarSize));
            int bx = ((x + ((y / (brickHeight + mortarSize)) & 1) * (brickWidth / 2)) % (brickWidth + mortarSize));

            if (by >= brickHeight || bx >= brickWidth) {
                tex.data[y * size + x] = greyMortar;
            } else {
                tex.data[y * size + x] = redBrick;
            }
        }
    }
    return tex;
}

Texture generateSolid(int size, uint32_t color) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size, color);
    return tex;
}

void downsampleToMax(std::vector<uint32_t>& px, int& w, int& h, int maxDim) {
    while ((w > maxDim || h > maxDim) && w >= 2 && h >= 2) {
        int nw = w / 2, nh = h / 2;
        std::vector<uint32_t> out((size_t)nw * nh);
        for (int y = 0; y < nh; y++) {
            for (int x = 0; x < nw; x++) {
                uint32_t sum[4] = {0, 0, 0, 0};
                for (int sy = 0; sy < 2; sy++) {
                    for (int sx = 0; sx < 2; sx++) {
                        uint32_t p = px[(size_t)(y * 2 + sy) * w + (x * 2 + sx)];
                        for (int c = 0; c < 4; c++) sum[c] += (p >> (c * 8)) & 0xFF;
                    }
                }
                out[(size_t)y * nw + x] = (sum[0] / 4) | (sum[1] / 4 << 8) | (sum[2] / 4 << 16) | (sum[3] / 4 << 24);
            }
        }
        px = std::move(out);
        w = nw;
        h = nh;
    }
}

// Compact 5x7 bitmap alphabet. Each atlas cell has a full logical pixel of
// padding, so bilinear sampling cannot pick up the next character. A dark
// one-texel outline keeps the alpha-tested letters legible over busy scenes.
Texture generateFontAtlas() {
    struct Glyph { char character; uint8_t rows[7]; };
    static const Glyph glyphs[] = {
        {'!', {4, 4, 4, 4, 4, 0, 4}},
        {'"', {10, 10, 10, 0, 0, 0, 0}},
        {'#', {10, 31, 10, 10, 31, 10, 0}},
        {'$', {4, 15, 20, 14, 5, 30, 4}},
        {'%', {25, 26, 2, 4, 8, 11, 19}},
        {'&', {12, 18, 20, 8, 21, 18, 13}},
        {'\'', {4, 4, 8, 0, 0, 0, 0}},
        {'(', {2, 4, 8, 8, 8, 4, 2}},
        {')', {8, 4, 2, 2, 2, 4, 8}},
        {'*', {0, 21, 14, 31, 14, 21, 0}},
        {'+', {0, 4, 4, 31, 4, 4, 0}},
        {',', {0, 0, 0, 0, 0, 4, 8}},
        {'-', {0, 0, 0, 31, 0, 0, 0}},
        {'.', {0, 0, 0, 0, 0, 0, 4}},
        {'/', {1, 2, 2, 4, 8, 8, 16}},
        {'0', {14, 17, 19, 21, 25, 17, 14}},
        {'1', {4, 12, 4, 4, 4, 4, 14}},
        {'2', {14, 17, 1, 2, 4, 8, 31}},
        {'3', {30, 1, 1, 14, 1, 1, 30}},
        {'4', {2, 6, 10, 18, 31, 2, 2}},
        {'5', {31, 16, 16, 30, 1, 1, 30}},
        {'6', {14, 16, 16, 30, 17, 17, 14}},
        {'7', {31, 1, 2, 4, 8, 8, 8}},
        {'8', {14, 17, 17, 14, 17, 17, 14}},
        {'9', {14, 17, 17, 15, 1, 1, 14}},
        {':', {0, 4, 0, 0, 4, 0, 0}},
        {';', {0, 4, 0, 0, 4, 4, 8}},
        {'<', {1, 2, 4, 8, 4, 2, 1}},
        {'=', {0, 0, 31, 0, 31, 0, 0}},
        {'>', {16, 8, 4, 2, 4, 8, 16}},
        {'?', {14, 17, 1, 2, 4, 0, 4}},
        {'@', {14, 17, 23, 21, 23, 16, 14}},
        {'A', {14, 17, 17, 31, 17, 17, 17}},
        {'B', {30, 17, 17, 30, 17, 17, 30}},
        {'C', {14, 17, 16, 16, 16, 17, 14}},
        {'D', {30, 17, 17, 17, 17, 17, 30}},
        {'E', {31, 16, 16, 30, 16, 16, 31}},
        {'F', {31, 16, 16, 30, 16, 16, 16}},
        {'G', {14, 17, 16, 23, 17, 17, 15}},
        {'H', {17, 17, 17, 31, 17, 17, 17}},
        {'I', {14, 4, 4, 4, 4, 4, 14}},
        {'J', {7, 2, 2, 2, 2, 18, 12}},
        {'K', {17, 18, 20, 24, 20, 18, 17}},
        {'L', {16, 16, 16, 16, 16, 16, 31}},
        {'M', {17, 27, 21, 21, 17, 17, 17}},
        {'N', {17, 25, 21, 19, 17, 17, 17}},
        {'O', {14, 17, 17, 17, 17, 17, 14}},
        {'P', {30, 17, 17, 30, 16, 16, 16}},
        {'Q', {14, 17, 17, 17, 21, 18, 13}},
        {'R', {30, 17, 17, 30, 20, 18, 17}},
        {'S', {15, 16, 16, 14, 1, 1, 30}},
        {'T', {31, 4, 4, 4, 4, 4, 4}},
        {'U', {17, 17, 17, 17, 17, 17, 14}},
        {'V', {17, 17, 17, 17, 17, 10, 4}},
        {'W', {17, 17, 17, 21, 21, 21, 10}},
        {'X', {17, 17, 10, 4, 10, 17, 17}},
        {'Y', {17, 17, 10, 4, 4, 4, 4}},
        {'Z', {31, 1, 2, 4, 8, 16, 31}},
        {'[', {14, 8, 8, 8, 8, 8, 14}},
        {'\\', {16, 8, 8, 4, 2, 2, 1}},
        {']', {14, 2, 2, 2, 2, 2, 14}},
        {'^', {4, 10, 17, 0, 0, 0, 0}},
        {'_', {0, 0, 0, 0, 0, 0, 31}},
    };
    constexpr int scale = 3, cellW = 7 * scale, cellH = 9 * scale;
    Texture tex;
    tex.width = fontColumns * cellW;
    tex.height = fontRows * cellH;
    tex.data.assign((size_t)tex.width * tex.height, 0u);
    for (const Glyph& glyph : glyphs) {
        int g = glyph.character - fontFirstChar;
        int ox = (g % fontColumns) * cellW + scale;
        int oy = (g / fontColumns) * cellH + scale;
        for (int row = 0; row < 7; ++row) {
            for (int col = 0; col < 5; ++col) {
                if (!(glyph.rows[row] & (1 << (4 - col)))) continue;
                for (int y = 0; y < scale; ++y)
                    for (int x = 0; x < scale; ++x)
                        tex.data[(size_t)(oy + row * scale + y) * tex.width +
                                 ox + col * scale + x] = rgba(239, 244, 229);
            }
        }
    }
    std::vector<uint32_t> letters = tex.data;
    for (int y = 1; y < tex.height - 1; ++y) {
        for (int x = 1; x < tex.width - 1; ++x) {
            size_t i = (size_t)y * tex.width + x;
            if (letters[i]) continue;
            bool touchesLetter = false;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    touchesLetter |= letters[(size_t)(y + dy) * tex.width + x + dx] != 0;
            if (touchesLetter) tex.data[i] = rgba(8, 13, 13);
        }
    }
    return tex;
}

}
