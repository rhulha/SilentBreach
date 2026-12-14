#include "TextureGen.h"
#include <cmath>
#include <array>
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

namespace {
// Match clip(alpha - 0.4) in both the depth and color shaders.
constexpr int alphaCutoff = 102;

// Sample the bilinear footprint at quarter-texel offsets. A histogram keeps
// the coverage search independent of texture size and accounts for wrap.
void preserveCoverage(Texture& mip, double coverage) {
    std::array<int, 256> histogram{};
    const int w = mip.width, h = mip.height;
    for (int y = 0; y < h; ++y) {
        const auto* row = mip.data.data() + y*w;
        const auto* next = mip.data.data() + ((y+1)%h)*w;
        for (int x = 0; x < w; ++x) {
            const int right = (x+1)%w;
            const int a = row[x] >> 24, b = row[right] >> 24;
            const int c = next[x] >> 24, d = next[right] >> 24;
            ++histogram[(9*a + 3*b + 3*c + d + 8)/16];
            ++histogram[(3*a + 9*b + c + 3*d + 8)/16];
            ++histogram[(3*a + b + 9*c + 3*d + 8)/16];
            ++histogram[(a + 3*b + 3*c + 9*d + 8)/16];
        }
    }

    // Find the threshold closest to the source coverage. Prefer no change
    // when several thresholds give the same result.
    const double target = 4.0 * w * h * coverage;
    int threshold = 256, count = 0;
    double best = target;
    for (int a = 255; a > 0; --a) {
        count += histogram[a];
        const double error = std::abs(count - target);
        if (error < best || (error == best && std::abs(a-alphaCutoff) < std::abs(threshold-alphaCutoff))) {
            best = error;
            threshold = a;
        }
    }
    if (threshold == alphaCutoff) return;
    for (uint32_t& p : mip.data) {
        const uint32_t alpha = std::min(255u, ((p >> 24) * alphaCutoff) / threshold);
        p = (p & 0x00ffffffu) | (alpha << 24);
    }
}
}

std::vector<Texture> buildMipmaps(const uint32_t* pixels, int width, int height, bool cutout) {
    std::vector<Texture> levels;
    const size_t total = size_t(width) * height;
    const size_t covered = cutout ? std::count_if(pixels, pixels + total,
        [](uint32_t p) { return (p >> 24) >= alphaCutoff; }) : total;
    while (width > 1 || height > 1) {
        const int w = std::max(1, width/2), h = std::max(1, height/2);
        Texture mip{std::vector<uint32_t>(size_t(w)*h), w, h};
        for (int y = 0; y < h; ++y) {
            const int y0 = y*height/h, y1 = (y+1)*height/h;
            for (int x = 0; x < w; ++x) {
                // Include the last row/column for odd and one-dimensional levels.
                const int x0 = x*width/w, x1 = (x+1)*width/w;
                uint32_t r = 0, g = 0, b = 0, alpha = 0;
                for (int iy = y0; iy < y1; ++iy) {
                    for (int ix = x0; ix < x1; ++ix) {
                        const uint32_t p = pixels[iy*width + ix], a = p >> 24;
                        const uint32_t weight = cutout ? a : 1;
                        r += (p & 255) * weight;
                        g += ((p >> 8) & 255) * weight;
                        b += ((p >> 16) & 255) * weight;
                        alpha += a;
                    }
                }
                // Alpha-weighted RGB prevents dark transparent edges from
                // bleeding into leaves. Keep the existing edge bleed in empty blocks.
                const uint32_t samples = (x1-x0)*(y1-y0);
                const uint32_t weight = cutout ? alpha : samples;
                mip.data[y*w+x] = weight ? rgba((r+weight/2)/weight, (g+weight/2)/weight,
                    (b+weight/2)/weight, (alpha+samples/2)/samples) : pixels[y0*width+x];
            }
        }
        levels.push_back(std::move(mip));
        pixels = levels.back().data.data();
        width = w;
        height = h;
    }

    // Correct only after building the chain so adjustment never compounds.
    if (covered > 0 && covered < total)
        for (auto& level : levels) preserveCoverage(level, double(covered) / total);
    return levels;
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
