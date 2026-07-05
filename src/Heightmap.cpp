#include "Heightmap.h"
#include <cmath>
#include <algorithm>

static float hash2(int x, int z) {
    int n = x * 374761393 + z * 668265263;
    n = (n ^ (n >> 13)) * 1274126177;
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

    float a = h00 + (h10 - h00) * fx;
    float b = h01 + (h11 - h01) * fx;
    return a + (b - a) * fz;
}
