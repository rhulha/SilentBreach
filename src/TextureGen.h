#pragma once
#include <vector>
#include <cstdint>

struct Texture {
    std::vector<uint32_t> data;
    int width, height;
};

namespace TextureGen {
    // Printable ASCII from space through underscore, in a 16 by 4 grid.
    // Shared with the HUD so its UVs cannot drift from the generated atlas.
    inline constexpr int fontFirstChar = 32;
    inline constexpr int fontGlyphCount = 64;
    inline constexpr int fontColumns = 16;
    inline constexpr int fontRows = fontGlyphCount / fontColumns;
    Texture generateCheckerboard(int size, uint32_t color1, uint32_t color2);
    Texture generateBrick(int size);
    Texture generateSolid(int size, uint32_t color);
    Texture generateGrass(int size);
    Texture generateGrassBlade(int size);
    Texture generateBark(int size);
    Texture generateLeaves(int size);
    Texture generateSky(int size, bool hasSun);
    Texture generateGunmetal(int size);
    Texture generateMuzzleFlash(int size);
    Texture generateFontAtlas();
}
