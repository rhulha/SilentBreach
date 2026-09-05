#pragma once
#include <vector>

class Heightmap;

struct WorldPoint { float x = 0.0f, y = 0.0f, z = 0.0f; };
struct WorldBox { WorldPoint min, max; };

// CPU-only collision queries shared by player movement, perception, bullets
// and guard navigation. All dimensions are world meters; y means feet for
// navigation and a point height for trace.
class WorldCollision {
public:
    void setTerrain(const Heightmap* terrain);
    void addBox(WorldBox box);
    float trace(WorldPoint from, WorldPoint to) const;
    bool blocked(float x, float z, float radius, float feet, float height) const;
    void move(float& x, float& z, float targetX, float targetZ,
              float radius, float feet, float height) const;
    std::vector<WorldPoint> findPath(WorldPoint from, WorldPoint to,
                                   float radius = 0.45f) const;

private:
    float ground(float x, float z) const;
    bool walkSegment(WorldPoint from, WorldPoint to, float radius) const;
    void buildNavigation(float radius) const;

    const Heightmap* terrain = nullptr;
    std::vector<WorldBox> boxes;
    mutable bool navDirty = true;
    mutable float navRadius = -1.0f;
    mutable float navOrigin = -120.0f;
    mutable int navSide = 0;
    mutable std::vector<unsigned char> navOpen;
    mutable std::vector<float> navHeight;
};
