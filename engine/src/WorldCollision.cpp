#include "WorldCollision.h"
#include "Heightmap.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace {
constexpr float actorHeight = 1.8f;
constexpr float navStep = 1.0f;
constexpr float maxSlope = 0.85f;

float segmentBox(WorldPoint a, WorldPoint b, const WorldBox& box) {
    float first = 0.0f, last = 1.0f;
    const float origin[] = {a.x, a.y, a.z};
    const float direction[] = {b.x - a.x, b.y - a.y, b.z - a.z};
    const float low[] = {box.min.x, box.min.y, box.min.z};
    const float high[] = {box.max.x, box.max.y, box.max.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (fabsf(direction[axis]) < 0.000001f) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) return 1.0f;
        } else {
            float near = (low[axis] - origin[axis]) / direction[axis];
            float far = (high[axis] - origin[axis]) / direction[axis];
            if (near > far) std::swap(near, far);
            first = std::max(first, near);
            last = std::min(last, far);
            if (first > last) return 1.0f;
        }
    }
    return first;
}

WorldPoint lerp(WorldPoint a, WorldPoint b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}
}

void WorldCollision::setTerrain(const Heightmap* value) {
    terrain = value;
    navDirty = true;
}

void WorldCollision::addBox(WorldBox box) {
    if (box.min.x > box.max.x) std::swap(box.min.x, box.max.x);
    if (box.min.y > box.max.y) std::swap(box.min.y, box.max.y);
    if (box.min.z > box.max.z) std::swap(box.min.z, box.max.z);
    boxes.push_back(box);
    navDirty = true;
}

float WorldCollision::ground(float x, float z) const {
    return terrain ? terrain->heightAt(x, z) : 0.0f;
}

float WorldCollision::trace(WorldPoint from, WorldPoint to) const {
    float hit = 1.0f;
    for (const WorldBox& box : boxes) hit = std::min(hit, segmentBox(from, to, box));
    if (!terrain || hit == 0.0f) return hit;

    // Terrain is piecewise linear. Include every crossed grid line AND the
    // b--c triangle diagonal, so even a grazing shot across a ridge is exact.
    std::vector<float> cuts = {0.0f, hit};
    const float step = terrain->worldSize() / terrain->cells();
    const float half = terrain->worldSize() * 0.5f;
    auto addCrossings = [&](float a, float b, float offset) {
        if (fabsf(b - a) < 0.000001f) return;
        const float end = a + (b - a) * hit;
        const int first = int(floorf((std::min(a, end) + offset) / step)) + 1;
        const int last = int(floorf((std::max(a, end) + offset) / step));
        for (int line = first; line <= last; ++line) {
            float t = (line * step - offset - a) / (b - a);
            if (t > 0.0f && t < hit) cuts.push_back(t);
        }
    };
    addCrossings(from.x, to.x, half);
    addCrossings(from.z, to.z, half);
    addCrossings(from.x + from.z, to.x + to.z, half * 2.0f);
    std::sort(cuts.begin(), cuts.end());
    float previousT = 0.0f;
    float previousHeight = from.y - ground(from.x, from.z);
    if (previousHeight <= 0.0f) return 0.0f;
    for (float t : cuts) {
        WorldPoint p = lerp(from, to, t);
        const float clearance = p.y - ground(p.x, p.z);
        if (clearance <= 0.0f) {
            const float denominator = previousHeight - clearance;
            return denominator > 0.000001f
                ? previousT + (t - previousT) * previousHeight / denominator : t;
        }
        previousT = t;
        previousHeight = clearance;
    }
    return hit;
}

bool WorldCollision::blocked(float x, float z, float radius, float feet, float height) const {
    if (terrain) {
        const float edge = terrain->worldSize() * 0.5f - radius;
        if (fabsf(x) > edge || fabsf(z) > edge) return true;
    }
    for (const WorldBox& box : boxes) {
        if (feet + height <= box.min.y + 0.001f || feet >= box.max.y - 0.001f) continue;
        const float nearX = std::clamp(x, box.min.x, box.max.x);
        const float nearZ = std::clamp(z, box.min.z, box.max.z);
        const float dx = x - nearX, dz = z - nearZ;
        if (dx * dx + dz * dz < radius * radius + 0.000001f) return true;
    }
    return false;
}

void WorldCollision::move(float& x, float& z, float targetX, float targetZ,
                          float radius, float feet, float height) const {
    const float dx = targetX - x, dz = targetZ - z;
    const float length = sqrtf(dx * dx + dz * dz);
    const int steps = std::max(1, int(ceilf(length / std::max(0.05f, radius * 0.45f))));
    const float sx = dx / steps, sz = dz / steps;
    // Preserve a jumping player's offset above ground while testing slopes.
    const float aboveGround = std::max(0.0f, feet - ground(x, z));
    auto allowed = [&](float nx, float nz) {
        const float stepLength = hypotf(nx - x, nz - z);
        const float oldGround = ground(x, z), newGround = ground(nx, nz);
        if (fabsf(newGround - oldGround) > stepLength * maxSlope + 0.06f) return false;
        return !blocked(nx, nz, radius, newGround + aboveGround, height);
    };
    for (int i = 0; i < steps; ++i) {
        if (allowed(x + sx, z + sz)) { x += sx; z += sz; }
        else {
            if (allowed(x + sx, z)) x += sx;
            if (allowed(x, z + sz)) z += sz;
        }
    }
}

bool WorldCollision::walkSegment(WorldPoint from, WorldPoint to, float radius) const {
    const float distance = hypotf(to.x - from.x, to.z - from.z);
    const int steps = std::max(1, int(ceilf(distance / 0.2f)));
    float lastHeight = ground(from.x, from.z);
    for (int i = 0; i <= steps; ++i) {
        const WorldPoint p = lerp(from, to, float(i) / steps);
        const float feet = ground(p.x, p.z);
        if (blocked(p.x, p.z, radius, feet, actorHeight)) return false;
        if (i > 0 && fabsf(feet - lastHeight) > distance / steps * maxSlope + 0.01f) return false;
        lastHeight = feet;
    }
    return true;
}

void WorldCollision::buildNavigation(float radius) const {
    if (!navDirty && fabsf(radius - navRadius) < 0.001f) return;
    const float size = terrain ? terrain->worldSize() : 240.0f;
    navOrigin = -size * 0.5f;
    navSide = int(size / navStep) + 1;
    navOpen.assign(size_t(navSide) * navSide, 0);
    navHeight.resize(navOpen.size());
    for (int z = 0; z < navSide; ++z) {
        for (int x = 0; x < navSide; ++x) {
            const float wx = navOrigin + x * navStep, wz = navOrigin + z * navStep;
            const int index = z * navSide + x;
            navHeight[index] = ground(wx, wz);
            navOpen[index] = !blocked(wx, wz, radius, navHeight[index], actorHeight);
        }
    }
    navRadius = radius;
    navDirty = false;
}

std::vector<WorldPoint> WorldCollision::findPath(WorldPoint from, WorldPoint to, float radius) const {
    from.y = ground(from.x, from.z);
    to.y = ground(to.x, to.z);
    if (walkSegment(from, to, radius)) return {to};
    buildNavigation(radius);
    auto point = [&](int index) -> WorldPoint {
        return {navOrigin + float(index % navSide) * navStep, navHeight[index],
                navOrigin + float(index / navSide) * navStep};
    };
    auto nearest = [&](WorldPoint position) {
        int best = -1;
        float bestDistance = std::numeric_limits<float>::max();
        const int cx = int(roundf((position.x - navOrigin) / navStep));
        const int cz = int(roundf((position.z - navOrigin) / navStep));
        for (int z = cz - 3; z <= cz + 3; ++z) {
            for (int x = cx - 3; x <= cx + 3; ++x) {
                if (x < 0 || z < 0 || x >= navSide || z >= navSide) continue;
                int index = z * navSide + x;
                if (!navOpen[index]) continue;
                WorldPoint p = point(index);
                const float d = hypotf(p.x - position.x, p.z - position.z);
                if (d < bestDistance && walkSegment(position, p, radius)) {
                    bestDistance = d;
                    best = index;
                }
            }
        }
        return best;
    };
    const int start = nearest(from), goal = nearest(to);
    if (start < 0 || goal < 0) return {};
    struct Node { float score; int index; bool operator<(const Node& b) const { return score > b.score; } };
    std::priority_queue<Node> open;
    std::vector<float> cost(navOpen.size(), std::numeric_limits<float>::max());
    std::vector<int> parent(navOpen.size(), -1);
    std::vector<unsigned char> closed(navOpen.size(), 0);
    const WorldPoint end = point(goal);
    auto heuristic = [&](int index) { WorldPoint p = point(index); return hypotf(p.x - end.x, p.z - end.z); };
    cost[start] = 0.0f;
    open.push({heuristic(start), start});
    while (!open.empty()) {
        int current = open.top().index;
        open.pop();
        if (closed[current]) continue;
        if (current == goal) break;
        closed[current] = 1;
        const int cx = current % navSide, cz = current / navSide;
        for (int dz = -1; dz <= 1; ++dz) for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dz == 0) continue;
            const int x = cx + dx, z = cz + dz;
            if (x < 0 || z < 0 || x >= navSide || z >= navSide) continue;
            const int next = z * navSide + x;
            if (!navOpen[next] || closed[next]) continue;
            if (dx && dz && (!navOpen[cz * navSide + x] || !navOpen[z * navSide + cx])) continue;
            const float candidate = cost[current] + (dx && dz ? 1.41421356f : 1.0f) * navStep;
            if (candidate >= cost[next]) continue;
            if (!walkSegment(point(current), point(next), radius)) continue;
            cost[next] = candidate;
            parent[next] = current;
            open.push({candidate + heuristic(next), next});
        }
    }
    if (goal != start && parent[goal] < 0) return {};
    std::vector<WorldPoint> path;
    for (int i = goal; i >= 0; i = parent[i]) {
        path.push_back(point(i));
        if (i == start) break;
    }
    std::reverse(path.begin(), path.end());
    path.push_back(to);
    // Keep the grid's tested segments. Guards consume these short waypoints;
    // rounding a path corner would otherwise let them clip through cover.
    return path;
}
