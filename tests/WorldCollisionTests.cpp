// Standalone CPU tests: compile with engine/src/WorldCollision.cpp and engine/src/Heightmap.cpp.
// Explicit checks stay active in Release builds too.
#include "../engine/src/WorldCollision.h"
#include "../engine/src/Heightmap.h"
#include <cmath>
#include <cstdlib>
#include <iostream>

static void check(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
static bool near(float a, float b, float tolerance = 0.001f) { return fabsf(a-b) < tolerance; }
static void clearPath(const WorldCollision& world, WorldPoint from,
                      const std::vector<WorldPoint>& path, float radius) {
    check(!path.empty(), "a navigable route exists");
    for (const WorldPoint& next : path) {
        const int steps = 1 + int(hypotf(next.x-from.x,next.z-from.z) / 0.025f);
        for (int i = 0; i <= steps; ++i) {
            const float t = float(i)/steps;
            check(!world.blocked(from.x+(next.x-from.x)*t,from.z+(next.z-from.z)*t,
                                 radius,0,1.8f), "navigation never crosses solid cover");
        }
        from = next;
    }
}

int main() {
    WorldCollision cover;
    cover.addBox({{2,0,-1},{3,2,1}});
    check(near(cover.trace({0,1,0},{10,1,0}),0.2f), "bullets stop at the nearest wall face");
    check(near(cover.trace({0,3,0},{10,3,0}),1), "shots above low cover are unobstructed");
    check(near(cover.trace({2.5f,1,0},{10,1,0}),0), "a ray starting inside cover is blocked");
    check(near(cover.trace({0,1,0},{0,1,0}),1), "zero length clear ray is well defined");
    cover.addBox({{5,0,-1},{6,2,1}});
    check(near(cover.trace({10,1,0},{0,1,0}),0.4f), "ray ordering also works in reverse");
    check(cover.blocked(1.8f,0,0.32f,0,1.7f), "actor radius prevents shoulders entering walls");
    check(!cover.blocked(1.5f,0,0.32f,0,1.7f), "actor can stand beside cover");
    check(!cover.blocked(2.5f,0,0.32f,2.1f,1.7f), "vertical clearance permits movement above cover");

    float x = 0, z = 0;
    cover.move(x,z,20,0,0.32f,0,1.7f);
    check(x < 1.69f && x > 1.4f, "long movement cannot tunnel through a wall");
    x = 1.6f; z = 0;
    cover.move(x,z,2.4f,0.6f,0.32f,0,1.7f);
    check(x < 1.69f && z > 0.55f, "diagonal movement slides along cover");
    WorldCollision doorway;
    doorway.addBox({{-4,0,-0.25f},{-0.8f,3,0.25f}});
    doorway.addBox({{0.8f,0,-0.25f},{4,3,0.25f}});
    x = 0; z = -2;
    doorway.move(x,z,0,2,0.32f,0,1.7f);
    check(near(z,2), "player fits through an open doorway");
    WorldCollision lowCeiling;
    lowCeiling.addBox({{-1,1.3f,-1},{1,2,1}});
    check(lowCeiling.blocked(0,0,0.32f,0,1.7f), "standing actor hits a low ceiling");
    check(!lowCeiling.blocked(0,0,0.32f,0,1.15f), "crouched actor fits under a low ceiling");

    Heightmap terrain(80,80,9);
    const float level = terrain.heightAt(0,0), untouched = terrain.heightAt(34,34);
    terrain.flattenArea(0,0,10,10,6);
    check(near(terrain.heightAt(-9.3f,9.7f),level), "camp interior is exactly level");
    check(near(terrain.heightAt(34,34),untouched), "flattening preserves the distant forest");
    WorldCollision land;
    land.setTerrain(&terrain);
    check(near(land.trace({0,level+10,0},{0,level-10,0}),0.5f), "terrain intercepts downward shots");
    check(near(land.trace({0,level-1,0},{0,level+10,0}),0), "underground shot starts blocked");
    check(land.blocked(39.9f,0,0.32f,0,1.7f), "actors remain inside the terrain boundary");
    // A slanted ray intersects multiple terrain triangles. The reported point
    // must lie on the same surface used for actor feet, not a bilinear patch.
    const WorldPoint a = {-33,30,-19}, b = {31,-30,26};
    const float hit = land.trace(a,b);
    const float hx = a.x+(b.x-a.x)*hit, hz = a.z+(b.z-a.z)*hit;
    check(hit > 0 && hit < 1, "slanted terrain ray finds a hit");
    check(near(a.y+(b.y-a.y)*hit,terrain.heightAt(hx,hz),0.005f), "terrain hit matches its rendered triangle");

    Heightmap flat(40,40,0);
    WorldCollision navigation;
    navigation.setTerrain(&flat);
    navigation.addBox({{-0.15f,0,-5},{0.15f,3,5}});
    auto path = navigation.findPath({-4,0,0},{4,0,0});
    clearPath(navigation,{-4,0,0},path,0.45f);
    check(near(path.back().x,4) && near(path.back().z,0), "navigation reaches its requested destination");
    bool wentAround = false;
    for (const WorldPoint& p : path) if (fabsf(p.z) > 5.45f) wentAround = true;
    check(wentAround, "guard routes around a wall instead of walking into it");
    // New static obstacles invalidate the cached grid used by subsequent routes.
    navigation.addBox({{-5,0,-20},{-3,3,20}});
    check(navigation.findPath({-8,0,0},{4,0,0}).empty(), "new full-width barrier invalidates navigation cache");

    WorldCollision corners;
    corners.setTerrain(&flat);
    corners.addBox({{-1,0,-4},{0,3,0}});
    corners.addBox({{0,0,0},{4,3,1}});
    clearPath(corners,{-3,0,3},corners.findPath({-3,0,3},{3,0,-3}),0.45f);
    WorldCollision enclosed;
    enclosed.setTerrain(&flat);
    enclosed.addBox({{-2,0,-2},{2,3,-1.5f}});
    enclosed.addBox({{-2,0,1.5f},{2,3,2}});
    enclosed.addBox({{-2,0,-2},{-1.5f,3,2}});
    enclosed.addBox({{1.5f,0,-2},{2,3,2}});
    check(enclosed.findPath({-6,0,0},{0,0,0}).empty(), "unreachable enclosed destinations fail cleanly");
    check(enclosed.findPath({-6,0,0},{1.75f,0,0}).empty(), "destination inside a wall is rejected");
    Heightmap forest(128,240,12);
    forest.flattenArea(0,46,25,25);
    WorldCollision approaches;
    approaches.setTerrain(&forest);
    check(!approaches.findPath({0,0,0},{0,0,30}).empty(), "camp plateau is reachable from the insertion terrain");
    check(!approaches.findPath({0,0,0},{-24,0,46}).empty(), "western approach stays reachable across the flatten transition");
    std::cout << "World collision, terrain, movement and navigation checks passed.\n";
}
