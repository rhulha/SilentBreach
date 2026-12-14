#pragma once
#include <vector>
#include <cstdint>
#include <algorithm>

struct Texture {
    std::vector<uint32_t> data;
    int width, height;
};

struct SurfaceMaps {
    Texture normal;
    Texture orm; // occlusion, roughness, metallic
};

namespace TextureGen {
    // Printable ASCII from space through underscore, in a 16 by 4 grid.
    // Shared with any text renderer so its UVs cannot drift from the atlas.
    inline constexpr int fontFirstChar = 32;
    inline constexpr int fontGlyphCount = 64;
    inline constexpr int fontColumns = 16;
    inline constexpr int fontRows = fontGlyphCount / fontColumns;

    // R8G8B8A8_UNORM: byte0=R, byte1=G, byte2=B, byte3=A.
    inline uint32_t rgba(int r, int g, int b, int a = 255) {
        auto c = [](int v) { return (uint32_t)std::clamp(v, 0, 255); };
        return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);
    }
    inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

    // Deterministic noise building blocks for procedural textures.
    float hash2(int x, int y);
    float valueNoise(float x, float y);
    float fbm(float x, float y);

    Texture generateCheckerboard(int size, uint32_t color1, uint32_t color2);
    Texture generateBrick(int size);
    Texture generateSolid(int size, uint32_t color);
    Texture generateFontAtlas();

    // Returns the levels below the source, largest to smallest. Alpha-tested
    // textures keep approximately the same coverage at the shader cutoff.
    std::vector<Texture> buildMipmaps(const uint32_t* pixels, int width, int height, bool cutout);

    // Box-average an RGBA image down until neither side exceeds maxDim.
    void downsampleToMax(std::vector<uint32_t>& px, int& w, int& h, int maxDim);
}
