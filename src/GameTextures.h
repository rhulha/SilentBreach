#pragma once
#include "TextureGen.h"

// Procedural textures specific to this game's jungle, weapon and sky.
namespace GameTextures {
    enum class Surface { Earth, Gravel, Concrete, Timber, Steel, Roof, Stone };
    SurfaceMaps barkMaps(const std::vector<uint32_t>& pixels, int width, int height);
    SurfaceMaps surfaceMaps(Surface kind, Texture& color);
    struct Trail { float road, footpath, rut; };
    Trail trailAt(float x, float z);
    Texture trailMask();
    Texture generateGrass(int size);
    Texture generateGrassBlade(int size);
    Texture generateBark(int size);
    Texture generateLeaves(int size);
    Texture generateCloudNoise(int size);
    Texture generateGunmetal(int size);
    Texture generateMuzzleFlash(int size);
}
