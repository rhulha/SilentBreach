#pragma once
#include "WorldCollision.h"
#include <cmath>
#include <algorithm>

namespace CombatMath {
// Direction is normalized. Return the first surface hit, or -1 for a miss.
inline float sphere(WorldPoint origin, WorldPoint direction, WorldPoint center, float radius) {
    float x = origin.x - center.x, y = origin.y - center.y, z = origin.z - center.z;
    float b = x * direction.x + y * direction.y + z * direction.z;
    float c = x*x + y*y + z*z - radius*radius;
    if (c <= 0.0f) return 0.0f;
    float d = b*b - c;
    if (d < 0.0f) return -1.0f;
    float t = -b - std::sqrt(d);
    return t >= 0.0f ? t : -1.0f;
}

inline float capsule(WorldPoint origin, WorldPoint direction, WorldPoint base,
                     float low, float high, float radius) {
    float nearest = 1e9f;
    for (float y : {low, high}) {
        float t = sphere(origin, direction, {base.x, base.y+y, base.z}, radius);
        if (t >= 0.0f) nearest = (std::min)(nearest, t);
    }
    float ox = origin.x - base.x, oz = origin.z - base.z;
    float a = direction.x*direction.x + direction.z*direction.z;
    float b = ox*direction.x + oz*direction.z;
    float c = ox*ox + oz*oz - radius*radius;
    if (c <= 0 && origin.y >= base.y+low && origin.y <= base.y+high) return 0;
    float d = b*b - a*c;
    if (a > 1e-7f && d >= 0) {
        float t = (-b - std::sqrt(d)) / a;
        float y = origin.y + direction.y*t;
        if (t >= 0 && y >= base.y+low && y <= base.y+high) nearest = (std::min)(nearest,t);
    }
    return nearest < 1e8f ? nearest : -1.0f;
}

inline bool behind(float guardX, float guardZ, float guardYaw, float playerX, float playerZ) {
    float dx = playerX-guardX, dz = playerZ-guardZ;
    float distance = std::sqrt(dx*dx+dz*dz);
    return distance > 0.05f && distance <= 2.0f &&
           (dx*std::sin(guardYaw)+dz*std::cos(guardYaw))/distance < -0.5f;
}
}
