#pragma once
#include <vector>
#include <cstdint>

struct Texture {
    std::vector<uint32_t> data;
    int width, height;
};

namespace TextureGen {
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
