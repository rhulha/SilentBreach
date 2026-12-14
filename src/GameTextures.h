#pragma once
#include "TextureGen.h"

// Procedural textures specific to this game's jungle, weapon and sky.
namespace GameTextures {
    enum class Surface { Earth, Gravel, Concrete, Timber, Steel, Roof, Stone };
    SurfaceMaps barkMaps(const std::vector<uint32_t>& pixels, int width, int height);
    SurfaceMaps surfaceMaps(Surface kind, Texture& color);
    Texture generateGrass(int size);
    Texture generateGrassBlade(int size);
    Texture generateBark(int size);
    Texture generateLeaves(int size);
    Texture generateSky(int size, bool hasSun);
    Texture generateGunmetal(int size);
    Texture generateMuzzleFlash(int size);
}
