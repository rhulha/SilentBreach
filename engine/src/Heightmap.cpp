#include "Heightmap.h"
#include <cmath>
#include <stdexcept>
#include <algorithm>
#include <cstdint>

static float hash2(int x, int z) {
    uint32_t n = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    n = n ^ (n >> 16);
    return (n & 0x7fffffff) / float(0x7fffffff);
}

static float smootherstep(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

float Heightmap::valueNoise(float x, float z) {
    int x0 = (int)floorf(x);
    int z0 = (int)floorf(z);
    float fx = smootherstep(x - x0);
    float fz = smootherstep(z - z0);

    float v00 = hash2(x0, z0);
    float v10 = hash2(x0 + 1, z0);
    float v01 = hash2(x0, z0 + 1);
    float v11 = hash2(x0 + 1, z0 + 1);

    float a = v00 + (v10 - v00) * fx;
    float b = v01 + (v11 - v01) * fx;
    return a + (b - a) * fz;
}

float Heightmap::fbm(float x, float z) {
    float total = 0.0f, amplitude = 1.0f, frequency = 1.0f, maxValue = 0.0f;
    for (int octave = 0; octave < 5; octave++) {
        total += valueNoise(x * frequency, z * frequency) * amplitude;
        maxValue += amplitude;
        amplitude *= 0.5f;
        frequency *= 2.0f;
    }
    return total / maxValue;
}

Heightmap::Heightmap(int cellCount, float worldSize, float amplitude)
    : gridCells(cellCount), world(worldSize), amp(amplitude) {
    const float noiseScale = 5.0f;
    heights.resize((size_t)(gridCells + 1) * (gridCells + 1));
    for (int iz = 0; iz <= gridCells; iz++) {
        for (int ix = 0; ix <= gridCells; ix++) {
            float u = (float)ix / gridCells;
            float v = (float)iz / gridCells;
            float h = fbm(u * noiseScale, v * noiseScale);
            heights[(size_t)iz * (gridCells + 1) + ix] = (h - 0.5f) * 2.0f * amp;
        }
    }
}

void Heightmap::loadGrayscale(const std::vector<unsigned char>& pixels) {
    if (pixels.size()!=heights.size()) throw std::invalid_argument("Heightmap dimensions");
    int n=gridCells+1;
    for(int z=0;z<n;++z) for(int x=0;x<n;++x)
        heights[z*n+x]=(pixels[(gridCells-z)*n+x]/255.f*2-1)*amp;
}

float Heightmap::at(int ix, int iz) const {
    ix = std::clamp(ix, 0, gridCells);
    iz = std::clamp(iz, 0, gridCells);
    return heights[(size_t)iz * (gridCells + 1) + ix];
}

float Heightmap::heightAt(float worldX, float worldZ) const {
    float half = world * 0.5f;
    float gx = (worldX + half) / world * gridCells;
    float gz = (worldZ + half) / world * gridCells;
    gx = std::clamp(gx, 0.0f, (float)gridCells);
    gz = std::clamp(gz, 0.0f, (float)gridCells);

    int x0 = std::min((int)gx, gridCells - 1);
    int z0 = std::min((int)gz, gridCells - 1);
    float fx = gx - x0;
    float fz = gz - z0;

    float h00 = at(x0, z0);
    float h10 = at(x0 + 1, z0);
    float h01 = at(x0, z0 + 1);
    float h11 = at(x0 + 1, z0 + 1);

    // Match createTerrain's a,c,b / b,c,d triangles exactly. Bilinear
    // interpolation can place feet or bullet hits above/below that surface.
    if (fx + fz <= 1.0f)
        return h00 + (h10 - h00) * fx + (h01 - h00) * fz;
    return h11 + (h01 - h11) * (1.0f - fx) + (h10 - h11) * (1.0f - fz);
}

void Heightmap::flattenArea(float centerX, float centerZ, float halfWidth,
                           float halfDepth, float blendWidth) {
    const float level = heightAt(centerX, centerZ);
    const float half = world * 0.5f;
    for (int iz = 0; iz <= gridCells; ++iz) {
        for (int ix = 0; ix <= gridCells; ++ix) {
            const float x = -half + float(ix) / gridCells * world;
            const float z = -half + float(iz) / gridCells * world;
            const float dx = std::max(0.0f, fabsf(x - centerX) - halfWidth);
            const float dz = std::max(0.0f, fabsf(z - centerZ) - halfDepth);
            const float outside = std::max(dx, dz);
            if (outside > blendWidth) continue;
            const float weight = blendWidth > 0.0f
                ? 1.0f - smootherstep(std::clamp(outside / blendWidth, 0.0f, 1.0f))
                : (outside == 0.0f ? 1.0f : 0.0f);
            float& h = heights[(size_t)iz * (gridCells + 1) + ix];
            h += (level - h) * weight;
        }
    }
}
