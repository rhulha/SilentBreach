#pragma once
#include <vector>

// A procedurally generated heightmap covering a square patch of world centered
// on the origin. Heights are baked into a (cells+1)^2 grid and can be sampled
// per-vertex or on the rendered triangles at arbitrary world coordinates.
class Heightmap {
public:
    Heightmap(int cells, float worldSize, float amplitude);

    int cells() const { return gridCells; }
    float worldSize() const { return world; }

    void loadGrayscale(const std::vector<unsigned char>& pixels);
    float at(int ix, int iz) const;
    float heightAt(float worldX, float worldZ) const;
    void flattenArea(float centerX, float centerZ, float halfWidth, float halfDepth,
                     float blendWidth = 6.0f);

private:
    static float valueNoise(float x, float z);
    static float fbm(float x, float z);

    int gridCells;
    float world;
    float amp;
    std::vector<float> heights;
};
