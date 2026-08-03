#include "TextureGen.h"
#include <cmath>
#include <algorithm>

namespace {

// R8G8B8A8_UNORM: byte0=R, byte1=G, byte2=B, byte3=A.
inline uint32_t rgba(int r, int g, int b, int a = 255) {
    auto c = [](int v) { return (uint32_t)std::clamp(v, 0, 255); };
    return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);
}

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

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

}

namespace TextureGen {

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

Texture generateGrass(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float fx = (float)x / size, fy = (float)y / size;
            float blotch = fbm(fx * 6.0f, fy * 6.0f);
            float blade = hash2(x * 3 + 7, y * 5 + 11);

            int r = (int)lerp(48, 86, blotch);
            int g = (int)lerp(104, 158, blotch);
            int b = (int)lerp(40, 66, blotch);

            if (blade > 0.82f) { r += 22; g += 30; b += 14; }
            else if (blade < 0.12f) { r -= 16; g -= 22; b -= 10; }

            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

// Alpha-cutout card of a few upright blades: opaque inside a blade, fully
// transparent outside, so the shared alpha-test PSO draws it as a cutout the
// way the tree leaf cards work. Row 0 holds the tips, so the ground quads map
// v=0 to their top edge. Colors stay inside generateGrass's range so the
// blades read as an extension of the terrain rather than a separate layer.
Texture generateGrassBlade(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.assign((size_t)size * size, 0u);

    struct Blade { float root, bend, width, height, tone; };
    const Blade blades[8] = {
        {0.09f,  0.075f, 0.030f, 0.72f, 0.20f},
        {0.20f, -0.055f, 0.026f, 0.94f, 0.65f},
        {0.31f,  0.090f, 0.033f, 0.60f, 0.40f},
        {0.43f, -0.035f, 0.024f, 1.00f, 0.90f},
        {0.55f,  0.065f, 0.030f, 0.80f, 0.30f},
        {0.67f, -0.080f, 0.027f, 0.68f, 0.75f},
        {0.79f,  0.045f, 0.031f, 0.88f, 0.50f},
        {0.90f, -0.050f, 0.025f, 0.56f, 0.15f},
    };

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = ((float)x + 0.5f) / size;
            float v = ((float)y + 0.5f) / size;
            for (const Blade& b : blades) {
                float t = (1.0f - v) / b.height; // 0 at the root, 1 at the tip
                if (t < 0.0f || t > 1.0f) continue;
                float cx = b.root + b.bend * t * t;
                float halfW = b.width * (1.0f - 0.45f * t);
                if (fabsf(u - cx) > halfW) continue;
                float shade = (0.45f + 0.55f * t) * (0.78f + 0.22f * b.tone);
                tex.data[(size_t)y * size + x] = rgba((int)lerp(38, 96, shade),
                                                      (int)lerp(84, 172, shade),
                                                      (int)lerp(32, 68, shade));
                break;
            }
        }
    }

    // Bleed the blade colors outward into the transparent texels. The sampler
    // is bilinear, so it blends the RGB of texels the alpha test will throw
    // away: leaving them black would fringe every blade edge dark. Alpha stays
    // 0 here, only the color channels are filled.
    std::vector<uint8_t> filled((size_t)size * size);
    size_t empty = 0;
    for (size_t i = 0; i < filled.size(); i++) {
        filled[i] = (tex.data[i] >> 24) ? 1 : 0;
        if (!filled[i]) empty++;
    }
    while (empty > 0) {
        std::vector<uint32_t> src = tex.data;
        std::vector<uint8_t> was = filled;
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                size_t i = (size_t)y * size + x;
                if (was[i]) continue;
                int r = 0, g = 0, b = 0, n = 0;
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        int sx = x + dx, sy = y + dy;
                        if (sx < 0 || sy < 0 || sx >= size || sy >= size) continue;
                        size_t j = (size_t)sy * size + sx;
                        if (!was[j]) continue;
                        uint32_t c = src[j];
                        r += c & 0xFF;
                        g += (c >> 8) & 0xFF;
                        b += (c >> 16) & 0xFF;
                        n++;
                    }
                }
                if (n == 0) continue;
                tex.data[i] = rgba(r / n, g / n, b / n, 0);
                filled[i] = 1;
                empty--;
            }
        }
    }
    return tex;
}

Texture generateBark(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float fx = (float)x / size, fy = (float)y / size;
            float streak = fbm(fx * 10.0f, fy * 2.0f);
            int r = (int)lerp(78, 120, streak);
            int g = (int)lerp(52, 82, streak);
            int b = (int)lerp(32, 50, streak);
            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

Texture generateLeaves(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float fx = (float)x / size, fy = (float)y / size;
            float clump = fbm(fx * 7.0f, fy * 7.0f);
            float speck = hash2(x * 9 + 3, y * 7 + 1);

            int r = (int)lerp(28, 72, clump);
            int g = (int)lerp(78, 138, clump);
            int b = (int)lerp(26, 58, clump);
            if (speck > 0.88f) { r += 18; g += 26; b += 12; }

            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

Texture generateSky(int size, bool hasSun) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    const float sunU = 0.5f, sunV = 0.30f;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = (float)x / size;
            float v = (float)y / size;

            // Vertical gradient: deep blue at the top (zenith) to pale near the horizon.
            float t = std::clamp(v, 0.0f, 1.0f);
            float r = lerp(58, 186, t);
            float g = lerp(116, 214, t);
            float b = lerp(206, 240, t);

            // Soft clouds in a mid-sky band, leaving the zenith clear so the
            // skybox faces meet seamlessly at the top.
            float cloud = fbm(u * 4.0f, v * 4.0f + 3.1f);
            float coverage = std::clamp((cloud - 0.55f) * 3.2f, 0.0f, 1.0f);
            coverage *= std::clamp(1.0f - fabsf(v - 0.42f) / 0.32f, 0.0f, 1.0f);
            // Fade clouds away from every face edge so the skybox faces stay
            // clear blue where they meet, hiding the cube seams.
            coverage *= std::clamp(std::min(u, 1.0f - u) / 0.18f, 0.0f, 1.0f);
            r = lerp(r, 248, coverage);
            g = lerp(g, 250, coverage);
            b = lerp(b, 252, coverage);

            // Sun: bright core with a warm glow (only on the sun-bearing face).
            if (hasSun) {
                float du = u - sunU, dv = v - sunV;
                float d = sqrtf(du * du + dv * dv);
                float core = std::clamp(1.0f - d / 0.05f, 0.0f, 1.0f);
                float glow = std::clamp(1.0f - d / 0.28f, 0.0f, 1.0f);
                glow *= glow;
                r = lerp(r, 255, glow * 0.7f + core);
                g = lerp(g, 246, glow * 0.7f + core);
                b = lerp(b, 200, glow * 0.7f + core);
            }

            tex.data[y * size + x] = rgba((int)r, (int)g, (int)b);
        }
    }
    return tex;
}

// Vertical gradient from light (top) to dark (bottom). The weapon maps its
// faces to different rows of this to fake shading without real lighting.
Texture generateGunmetal(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float t = (float)y / size;
            float n = valueNoise((float)x * 0.5f, (float)y * 0.5f) * 0.10f - 0.05f;
            int shade = (int)(lerp(92, 30, t) + n * 160);
            tex.data[y * size + x] = rgba(shade, shade, shade + 5);
        }
    }
    return tex;
}

Texture generateMuzzleFlash(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = (float)x / size - 0.5f;
            float v = (float)y / size - 0.5f;
            float d = sqrtf(u * u + v * v) * 2.0f;
            float glow = std::clamp(1.0f - d, 0.0f, 1.0f);
            int r = (int)lerp(240, 255, glow);
            int g = (int)lerp(140, 245, glow);
            int b = (int)lerp(20, 180, glow);
            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

// Atlas of 11 glyphs (0-9 and '/') laid out in a single row. Each glyph is a
// 3x5 pixel pattern scaled up, white on a dark box, so numbers can be composed
// as textured quads without needing alpha blending.
Texture generateFontAtlas() {
    static const char* F[11] = {
        "111" "101" "101" "101" "111", // 0
        "010" "110" "010" "010" "111", // 1
        "111" "001" "111" "100" "111", // 2
        "111" "001" "111" "001" "111", // 3
        "101" "101" "111" "001" "001", // 4
        "111" "100" "111" "001" "111", // 5
        "111" "100" "111" "101" "111", // 6
        "111" "001" "001" "010" "010", // 7
        "111" "101" "111" "101" "111", // 8
        "111" "101" "111" "001" "111", // 9
        "001" "001" "010" "100" "100", // '/'
    };
    const int glyphs = 11, gw = 3, gh = 5, S = 8, pad = 6;
    const int cellW = gw * S + 2 * pad;
    const int cellH = gh * S + 2 * pad;
    const int W = cellW * glyphs, H = cellH;

    Texture tex;
    tex.width = W;
    tex.height = H;
    tex.data.assign((size_t)W * H, rgba(20, 20, 26));

    for (int g = 0; g < glyphs; g++) {
        const char* p = F[g];
        int ox = g * cellW + pad, oy = pad;
        for (int r = 0; r < gh; r++) {
            for (int c = 0; c < gw; c++) {
                if (p[r * gw + c] != '1') continue;
                for (int yy = 0; yy < S; yy++) {
                    for (int xx = 0; xx < S; xx++) {
                        tex.data[(size_t)(oy + r * S + yy) * W + (ox + c * S + xx)] = rgba(240, 240, 245);
                    }
                }
            }
        }
    }
    return tex;
}

}
