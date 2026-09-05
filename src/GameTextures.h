#pragma once
#include "TextureGen.h"

// Procedural textures specific to this game's jungle, weapon and sky.
namespace GameTextures {
    Texture generateGrass(int size);
    Texture generateGrassBlade(int size);
    Texture generateBark(int size);
    Texture generateLeaves(int size);
    Texture generateSky(int size, bool hasSun);
    Texture generateGunmetal(int size);
    Texture generateMuzzleFlash(int size);
}
