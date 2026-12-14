// Guard decisions use sight, sound and a remembered location. Navigation and
// weapon visibility share the same solid world, so cover has consistent rules.
#include "Game.h"
#include <algorithm>
#include <cmath>

namespace {
float distanceSquared(float ax, float az, float bx, float bz) {
    const float dx = bx - ax, dz = bz - az;
    return dx * dx + dz * dz;
}

void turnToward(Enemy& guard, float x, float z, float dt) {
    if (distanceSquared(guard.x, guard.z, x, z) < 0.001f) return;
    const float wanted = std::atan2(x - guard.x, z - guard.z);
    const float delta = std::remainder(wanted - guard.yaw, XM_2PI);
    guard.yaw += std::clamp(delta, -3.0f * dt, 3.0f * dt);
}

void changeState(Enemy& guard, GuardState state) {
    if (guard.state == state) return;
    guard.state = state;
    guard.stateTime = 0.0f;
    guard.path.clear();
    guard.pathIndex = 0;
    guard.repathTime = 0.0f;
    guard.patrolWait = 0.0f;
}
}

void Game::resetEnemies() {
    enemies.resize(std::min<size_t>(initialGuards, enemyVertexBuffers.size()));
    // Each route guards an approach or a useful part of the compound. Reusing
    // these enemies preserves their existing dynamic skinning allocations.
    const std::vector<std::vector<WorldPoint>> routes = {
        {{-12, 0, 20}, {-4, 0, 20}},
        {{13, 0, 32}, {13, 0, 40}, {9, 0, 40}, {9, 0, 32}},
        {{-14, 0, 37}, {-10, 0, 37}, {-10, 0, 55}, {-14, 0, 55}},
        {{-12, 0, 62}, {14, 0, 62}},
        {{5, 0, 50}, {11, 0, 50}},
        {{18, 0, 48}, {18, 0, 60}}
    };
    for (size_t i = 0; i < enemies.size(); ++i) {
        Enemy& guard = enemies[i];
        guard = Enemy{};
        guard.animIndex = enemyIdleAnim;
        guard.animTime = static_cast<float>(i) * 0.37f;
        guard.attackCooldown = 1.0f;
        if (levelData.custom) {
            auto p=levelData.soldiers[i];
            guard.x=p.x; guard.z=p.z; guard.yaw=XM_PI;
            guard.lastKnown=p;
            guard.patrol={p};
            continue;
        }
        if (i == patrolGuards) {
            guard.lookout = true;
            guard.x = towerDeck.x;
            guard.z = towerDeck.z;
            guard.yaw = 2.45f;
            guard.lastKnown = towerDeck;
            continue;
        }
        guard.patrol = routes[i];
        for (WorldPoint& point : guard.patrol)
            point.y = heightmap.heightAt(point.x, point.z);
        guard.x = guard.patrol.front().x;
        guard.z = guard.patrol.front().z;
        guard.waypoint = 1;
        guard.yaw = std::atan2(guard.patrol[1].x - guard.x, guard.patrol[1].z - guard.z);
        guard.lastKnown = guard.patrol.front();
    }
}

void Game::emitNoise(WorldPoint position, float radius) {
    if (mission != MissionState::Playing || radius <= 0.0f) return;
    position.y = std::max(position.y, heightmap.heightAt(position.x, position.z) + 0.2f);
    for (Enemy& guard : enemies) {
        if (guard.health <= 0) continue;
        const float d2 = distanceSquared(guard.x, guard.z, position.x, position.z);
        if (d2 > radius * radius) continue;
        const WorldPoint ear = guard.eyePosition(guardFloor(guard));
        // Walls reduce hearing distance; they do not make gunfire inaudible.
        const float heardRadius = world.trace(ear, position) >= 0.999f ? radius : radius * 0.55f;
        if (d2 > heardRadius * heardRadius) continue;
        if (guard.state == GuardState::Combat && guard.lostSightTime < 0.3f) continue;
        const bool moved = distanceSquared(guard.lastKnown.x, guard.lastKnown.z, position.x, position.z) > 2.25f;
        guard.lastKnown = position;
        if (guard.state != GuardState::Combat) changeState(guard, GuardState::Investigate);
        if (moved) {
            guard.repathTime = 0.0f;
            guard.stateTime = 0.0f;
        }
        guard.suspicion = std::max(guard.suspicion, 0.25f);
    }
}

void Game::killEnemy(size_t index) {
    if (index >= enemies.size() || enemies[index].health <= 0) return;
    Enemy& guard = enemies[index];
    sampleGuardMotion(guard, guard.deathSourcePose);
    guard.transitionPose.clear();
    guard.proneDeath = guard.head.y < 0.85f && proneRestClip >= 0;
    // Enter the collapse after its standing lead-in for guards already on a knee.
    if (!guard.proneDeath && guard.head.y < 1.6f) guard.deathStart = 0.64f;
    guard.health = 0;
    guard.fallTime = 0.0f;
    guard.deathPoseUploaded = false;
    guard.groundOffset = 0.0f;
    guard.animIndex = guard.proneDeath ? proneRestClip :
                      enemyDeathAnim >= 0 ? enemyDeathAnim : enemyIdleAnim;
    guard.animTime = 0.0f;
    guard.suspicion = 0.0f;
    guard.path.clear();
    ++kills;
}

void Game::damagePlayer(int amount) {
    if (mission != MissionState::Playing || amount <= 0) return;
    health = std::max(0, health - amount);
    damageFlash = 0.45f;
    shutdownProgress = 0.0f;
    notification = health > 0 ? "UNDER FIRE - FIND COVER" : "YOU WERE KILLED";
    notificationTime = 1.5f;
    if (health == 0) {
        mission = MissionState::Dead;
        aiming = false;
        takedownTarget = -1;
        canShutdown = false;
    }
}

void Game::raiseAlarm(WorldPoint report) {
    if (levelData.custom || alarmRaised || mission != MissionState::Playing) return;
    alarmRaised = true;
    alarmReport = report;
    notification = "CAMP ALARM - REINFORCEMENTS INBOUND";
    notificationTime = 4;
    for (auto& guard : enemies) {
        if (guard.health <= 0 || guard.state != GuardState::Patrol) continue;
        guard.lastKnown = report;
        changeState(guard,GuardState::Investigate);
    }
}

void Game::updateAlarm(float dt) {
    if (!alarmRaised || mission != MissionState::Playing) return;
    alarmTime += dt;
    if (alarmTime < arrivalTime && (sirenTimer -= dt) <= 0) {
        playAt(SoundCue::Siren,{3.2f,heightmap.heightAt(0,26)+2.4f,26},0.38f,85);
        sirenTimer = 1.5f;
    }
    if (alarmTime > 3 && alarmTime < arrivalTime+8 && (rotorTimer -= dt) <= 0) {
        playAt(SoundCue::Rotor,aircraftPosition(),0.52f,95);
        rotorTimer = 0.48f;
    }
    if (arrived || alarmTime < arrivalTime) return;
    arrived = true;
    for (int j=0; j<reliefGuards && enemies.size()<enemyVertexBuffers.size(); ++j) {
        auto& guard = enemies.emplace_back();
        guard.x = j ? 1.25f : -1.25f;
        guard.z = j ? 19.8f : 16.2f;
        guard.lastKnown = alarmReport;
        guard.patrol = {{guard.x,0,18},{guard.x,0,32}};
        guard.animIndex = enemyIdleAnim;
        guard.animTime = 0.3f*j;
        guard.seenBodies = (1u << initialGuards)-1;
        changeState(guard,GuardState::Investigate);
    }
    notification = "REINFORCEMENTS AT THE MAIN GATE";
    notificationTime = 3;
}

void Game::updateEnemies(float dt) {
    updateAlarm(dt);
    updateEnemyDeaths(dt);
    detection = 0.0f;
    const XMVECTOR cameraPosition = camera.getPosition();
    const WorldPoint player{XMVectorGetX(cameraPosition), XMVectorGetY(cameraPosition), XMVectorGetZ(cameraPosition)};

    // A shouted warning shares its reported location, not a live player target.
    // Hearing that warning starts an investigation; each listener must see the
    // player for itself before it can shoot.
    auto alertNearby = [&](size_t source, WorldPoint reported, uint32_t bodyBit) {
        const Enemy& speaker = enemies[source];
        for (size_t j = 0; j < enemies.size(); ++j) {
            Enemy& listener = enemies[j];
            if (j == source || listener.health <= 0 || listener.state == GuardState::Combat) continue;
            if (distanceSquared(speaker.x, speaker.z, listener.x, listener.z) > 22.0f * 22.0f) continue;
            listener.seenBodies |= bodyBit;
            listener.lastKnown = reported;
            listener.suspicion = std::max(listener.suspicion, 0.5f);
            changeState(listener, GuardState::Investigate);
            listener.repathTime = 0.0f;
        }
    };

    for (size_t i = 0; i < enemies.size(); ++i) {
        Enemy& guard = enemies[i];
        if (guard.health <= 0) continue;
        if (mission != MissionState::Playing) {
            continue;
        }
        guard.stateTime += dt;
        guard.repathTime -= dt;
        guard.attackCooldown = std::max(0.0f, guard.attackCooldown - dt);

        const float ground = guardFloor(guard);
        const WorldPoint eye = guard.eyePosition(ground);
        const float dx = player.x - guard.x, dz = player.z - guard.z;
        const float distance = std::sqrt(dx * dx + dz * dz);
        const float facing = distance > 0.001f ?
            (std::sin(guard.yaw) * dx + std::cos(guard.yaw) * dz) / distance : 1.0f;
        const bool fighting = guard.state == GuardState::Combat;
        const float sightRange = fighting ? 42.0f : (crouched ? 22.0f : 34.0f);
        const float cone = fighting ? 0.10f : 0.57f;
        const bool visible = distance < sightRange && (facing > cone || distance < 0.9f) &&
                             world.trace(eye, player) >= 0.999f;

        if (visible) {
            const float closeness = 1.0f - std::min(distance / sightRange, 1.0f);
            const float rate = (crouched ? 0.34f : 0.70f) * (0.6f + closeness) *
                               (guard.state == GuardState::Patrol ? 1.0f : 1.35f);
            guard.suspicion = std::min(1.0f, guard.suspicion + dt * rate);
            guard.lastKnown = player;
            guard.lostSightTime = 0.0f;
            if (guard.suspicion >= 1.0f && guard.state != GuardState::Combat) {
                changeState(guard, GuardState::Combat);
                guard.attackCooldown = 0.95f + static_cast<float>(i) * 0.08f;
                notification = "SPOTTED - BREAK LINE OF SIGHT";
                notificationTime = 2.5f;
                playAt(SoundCue::Alert, eye, 0.48f, 56);
                alertNearby(i, player, 0);
            } else if (guard.suspicion > 0.4f && guard.state == GuardState::Patrol) {
                changeState(guard, GuardState::Investigate);
            }
        } else {
            guard.lostSightTime += dt;
            const float decay = guard.state == GuardState::Patrol ? 0.22f : 0.065f;
            guard.suspicion = std::max(0.0f, guard.suspicion - decay * dt);
            if (guard.state == GuardState::Combat) {
                // Reacquiring a target requires aiming again, even if it steps
                // back out from cover just before the search state starts.
                guard.attackCooldown = std::max(guard.attackCooldown, 0.6f);
                if (guard.lostSightTime > 0.85f) {
                    changeState(guard, GuardState::Search);
                    guard.suspicion = std::min(guard.suspicion, 0.65f);
                }
            }
        }

        // Remember each discovered corpse so it cannot continually restart a
        // guard's search. Nearby guards also remember a reported body.
        if (guard.state != GuardState::Combat) {
            for (size_t body = 0; body < enemies.size() && body < 32; ++body) {
                if (enemies[body].health > 0 || body == i) continue;
                const uint32_t bit = uint32_t(1) << body;
                if ((guard.seenBodies & bit) != 0) continue;
                const Enemy& corpse = enemies[body];
                const float bx = corpse.x - guard.x, bz = corpse.z - guard.z;
                const float bodyDistance = std::sqrt(bx * bx + bz * bz);
                if (bodyDistance > 13.0f) continue;
                if (bodyDistance > 1.0f && (std::sin(guard.yaw) * bx + std::cos(guard.yaw) * bz) / bodyDistance < 0.35f) continue;
                const WorldPoint location{corpse.x, guardFloor(corpse) + 0.35f, corpse.z};
                if (world.trace(eye, location) < 0.999f) continue;
                guard.seenBodies |= bit;
                guard.lastKnown = location;
                guard.suspicion = std::max(guard.suspicion, 0.5f);
                changeState(guard, GuardState::Investigate);
                guard.repathTime = 0.0f;
                notification = "BODY FOUND - GUARDS INVESTIGATING";
                notificationTime = 2.5f;
                alertNearby(i, location, bit);
                raiseAlarm(location);
                break;
            }
        }

        WorldPoint goal = guard.lastKnown;
        float speed = 1.9f;
        bool move = true, fired = false;
        int movingClip = enemyWalkAnim;
        const bool recovering = fireClip >= 0 && guard.animIndex == fireClip &&
                                guard.animTime < enemyModel.animations[fireClip].duration;
        switch (guard.state) {
        case GuardState::Patrol:
            if (guard.patrol.empty()) { move = false; break; }
            goal = guard.patrol[guard.waypoint % guard.patrol.size()];
            speed = 1.15f;
            if (distanceSquared(guard.x, guard.z, goal.x, goal.z) < 0.65f * 0.65f) {
                move = false;
                if (guard.patrolWait <= 0.0f) guard.patrolWait = 1.6f + static_cast<float>(i) * 0.12f;
                guard.patrolWait -= dt;
                guard.yaw += dt * 0.75f * cosf(guard.patrolWait*2+i);
                if (guard.patrolWait <= 0.0f) {
                    guard.waypoint = (guard.waypoint + 1) % guard.patrol.size();
                    guard.path.clear();
                    guard.repathTime = 0.0f;
                }
            }
            break;
        case GuardState::Investigate:
            if (sneakClip >= 0) {
                movingClip = sneakClip;
                speed = 0.98f;
            }
            if (distanceSquared(guard.x, guard.z, goal.x, goal.z) < 1.2f * 1.2f || guard.stateTime > 14.0f)
                changeState(guard, GuardState::Search);
            break;
        case GuardState::Search:
            // Split the search around the last report. Keep the report itself
            // unchanged so regrouping does not accumulate offsets.
            if (guard.stateTime > 3.4f) {
                float angle = XM_2PI * float(i) / float(enemies.size());
                float x = goal.x+3.5f*cosf(angle), z = goal.z+3.5f*sinf(angle);
                float y = heightmap.heightAt(x,z);
                if (!world.blocked(x,z,0.45f,y,2.2f)) goal = {x,y,z};
            }
            // Brief low search after losing contact, then rise into a quiet walk.
            if (crawlClip >= 0 && !visible && guard.stateTime < 3.4f) {
                movingClip = crawlClip;
                speed = 0.48f;
            } else if (sneakClip >= 0) {
                movingClip = sneakClip;
                speed = 0.98f;
            }
            if (distanceSquared(guard.x, guard.z, goal.x, goal.z) < 1.2f * 1.2f) {
                move = false;
                guard.yaw += dt * 0.8f;
            }
            if (guard.stateTime > 12.0f && !visible) {
                changeState(guard, GuardState::Patrol);
                guard.suspicion = 0.0f;
                move = false;
            }
            break;
        case GuardState::Combat: {
            movingClip = runClip >= 0 ? runClip : enemyWalkAnim;
            speed = 2.7f;
            // Pause the pursuit long enough to finish the kneel and the one-shot recovery.
            const bool preparing = aimClip >= 0 && distance < 32 && guard.attackCooldown < 0.48f;
            move = !visible || (distance > 13.0f && !preparing && !recovering);
            turnToward(guard, goal.x, goal.z, dt);
            const bool settled = aimClip < 0 || (guard.animIndex == aimClip && guard.transitionPose.empty());
            if (settled && visible && facing > 0.94f && distance < 32.0f &&
                guard.stateTime > 0.8f && guard.attackCooldown <= 0.0f) {
                fired = true;
                damagePlayer(distance > 23.0f ? 5 : 8);
                playAt(SoundCue::EnemyShot, eye, 0.72f, 68);
                guard.attackCooldown = 1.5f + static_cast<float>(i) * 0.09f;
            }
            break;
        }
        }

        // Ground navigation has no links to the raised platform.
        if (guard.lookout) {
            move = false;
            if (guard.state == GuardState::Patrol) {
                float angle = 2.45f + 0.92f*sinf(guard.stateTime*0.49f);
                turnToward(guard,guard.x+sinf(angle),guard.z+cosf(angle),dt);
            } else if (guard.state != GuardState::Combat) {
                turnToward(guard,guard.lastKnown.x,guard.lastKnown.z,dt);
            }
        }
        const float oldX = guard.x, oldZ = guard.z;
        if (move && mission == MissionState::Playing) {
            if (guard.repathTime <= 0.0f) {
                guard.path = world.findPath({guard.x, ground, guard.z}, goal, 0.45f);
                guard.pathIndex = 0;
                guard.repathTime = 1.3f + static_cast<float>(i) * 0.11f;
            }
            while (guard.pathIndex < guard.path.size() &&
                   distanceSquared(guard.x, guard.z, guard.path[guard.pathIndex].x, guard.path[guard.pathIndex].z) < 0.35f * 0.35f)
                ++guard.pathIndex;
            if (guard.pathIndex < guard.path.size()) {
                const WorldPoint& next = guard.path[guard.pathIndex];
                const float nx = next.x - guard.x, nz = next.z - guard.z;
                const float length = std::sqrt(nx * nx + nz * nz);
                if (length > 0.001f) {
                    const float step = std::min(speed * dt, length);
                    world.move(guard.x, guard.z, guard.x + nx / length * step,
                               guard.z + nz / length * step, 0.45f, ground, 2.2f);
                    if (guard.state != GuardState::Combat || !visible)
                        turnToward(guard, next.x, next.z, dt);
                }
            }
        }

        // Measure actual walking distance, excluding separation pushes.
        const float travelled = std::hypot(guard.x - oldX, guard.z - oldZ);
        const float stepLength = movingClip == sneakClip ? 0.56f : movingClip == runClip ? 1.075f : 0.85f;
        if (movingClip == crawlClip || movingClip != guard.animIndex) guard.stepDistance = 0;
        else guard.stepDistance += travelled;
        if (travelled > 0 && guard.stepDistance >= stepLength) {
            guard.stepDistance -= stepLength;
            playStep({guard.x, heightmap.heightAt(guard.x, guard.z), guard.z}, false);
        }

        // Gentle separation keeps guards from occupying the same spot at a
        // doorway. The world sweep still prevents pushing them through walls.
        for (size_t j = 0; j < enemies.size(); ++j) {
            if (guard.lookout || enemies[j].lookout || j == i || enemies[j].health <= 0 || mission != MissionState::Playing) continue;
            const float sx = guard.x - enemies[j].x, sz = guard.z - enemies[j].z;
            const float d2 = sx * sx + sz * sz;
            if (d2 > 0.001f && d2 < 0.85f * 0.85f) {
                const float d = std::sqrt(d2);
                const float push = std::min((0.85f - d) * 0.5f, dt * 1.2f);
                world.move(guard.x, guard.z, guard.x + sx / d * push,
                           guard.z + sz / d * push, 0.45f, ground, 2.2f);
            }
        }
        int clip = travelled > 0.0001f ? movingClip : enemyIdleAnim;
        if (guard.state == GuardState::Search && !move && guard.stateTime < 3.4f &&
            (guard.animIndex == crawlClip || guard.animIndex == proneRestClip) && proneRestClip >= 0) clip = proneRestClip;
        if (guard.state == GuardState::Combat && !move && aimClip >= 0) {
            clip = fireClip >= 0 && (fired || recovering) ? fireClip : aimClip;
        }
        advanceGuardMotion(guard, clip, dt, travelled);
        detection = std::max(detection, guard.suspicion);
    }
}
