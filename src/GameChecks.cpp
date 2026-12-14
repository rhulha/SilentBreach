// --self-test runs these checks after the real game and renderer initialize.
// The checks exercise the same mission, ballistics and AI methods as gameplay.
#include "Game.h"
#include "Window.h"
#include "GameTextures.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <chrono>

// Three render-only views plus an active response. Warm up the cached shadow pass and
// measure whole frames including the GPU fence with VSync disabled.
bool Game::benchmarkVegetation() {
    std::ofstream out("DirectXFPS_vegetation.csv");
    out << "view,plants,draws,triangles,median_ms,p95_ms\n";
    auto sample = [&](const char* name, float x, float z, float yaw, bool response=false) {
        camera.reset(XMVectorSet(x, heightmap.heightAt(x,z) + eyeHeight, z, 1));
        camera.rotate(0, yaw / 0.002f);
        for (int i = 0; i < 10; ++i) render(false);
        std::array<double, 120> times{};
        for (double& ms : times) {
            const auto start = std::chrono::steady_clock::now();
            advanceWind(1.0f / 60);
            if (response) updateEnemies(1.0f / 60);
            render(false);
            ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
        std::sort(times.begin(), times.end());
        out << name << ',' << plantStats.visible << ',' << plantStats.draws << ',' << plantStats.triangles
            << ',' << times[60] << ',' << times[113] << '\n';
    };
    sample("approach", 0, 0, 0);
    sample("forest", 0, 0, -XM_PIDIV2);
    sample("camp", 0, 32, 0);
    audio.setPaused(true);
    raiseAlarm({0,heightmap.heightAt(0,32),32});
    updateAlarm(arrivalTime-0.5f);
    sample("response",0,10,0,true);
    if (!arrived || enemies.size()!=initialGuards+reliefGuards) return false;
    return out.good() && plantStats.draws > 0;
}

bool Game::previewLevel() {
    if(!levelData.custom || enemies.size()!=levelData.soldiers.size()) return false;
    auto start=levelData.spawn;
    if(XMVectorGetX(camera.getPosition())!=start.x || XMVectorGetZ(camera.getPosition())!=start.z)
        return false;
    for(size_t i=0;i<enemies.size();++i)
        if(enemies[i].x!=levelData.soldiers[i].x || enemies[i].z!=levelData.soldiers[i].z) return false;
    // Check north/south alignment at both terrain corners, outside the camp pad.
    auto sampleHeight=[&](int row,int column) {
        return (levelData.heights[row*129+column]/255.f*2-1)*12;
    };
    if(heightmap.at(0,128)!=sampleHeight(0,0) || heightmap.at(128,0)!=sampleHeight(128,128))
        return false;
    notificationTime=0;
    screenCapture.requestCapture("screenshots/editor-spawn.bmp");
    render(false);
    camera.reset(XMVectorSet(0,122,-1,1));
    camera.rotate(-1.555f/0.002f,0);
    screenCapture.requestCapture("screenshots/editor-overview.bmp");
    render(false);
    if(levelData.camp) {
        auto d=levelData.offset;
        camera.reset(XMVectorSet(d.x,heightmap.heightAt(d.x,d.z+17)+1.7f,d.z+17,1));
        screenCapture.requestCapture("screenshots/editor-camp.bmp");
        render(false);
        camera.reset(XMVectorSet(shutdownPoint.x,shutdownPoint.y+0.25f,shutdownPoint.z-1,1));
        updateInteractions(1,true,false);
        if(!canShutdown) return false;
    }
    resetEncounter();
    return enemies.size()==levelData.soldiers.size();
}

bool Game::runEncounterChecks(Window& window) {
    std::ofstream log("DirectXFPS_checks.log", std::ios::trunc);
    int passed = 0, failed = 0;
    auto check = [&](bool condition, const char* description) {
        log << (condition ? "PASS " : "FAIL ") << description << '\n';
        log.flush();
        condition ? ++passed : ++failed;
    };
    {
        auto buffer = renderer.createDynamicBuffer(sizeof(uint32_t));
        const uint32_t values[] = {1, 2};
        bool rejected = false;
        try {
            renderer.updateDynamicBuffer(buffer.Get(), values, sizeof(values));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "oversized upload is rejected before mapping the buffer");
    }
    const WorldPoint north{0,0,1}, east{5,0,0};
    const auto right = Audio::spatialMix({}, north, east, 20);
    const auto left = Audio::spatialMix({}, {0,0,-1}, east, 20);
    check(right.pan > 0.8f && left.pan < -0.8f && right.gain == left.gain,
          "turning around mirrors a fixed source without changing its volume");
    const auto center = Audio::spatialMix({}, north, {}, 20);
    const auto distant = Audio::spatialMix({}, north, {0,0,15}, 20);
    check(center.pan == 0 && center.gain == 1 && right.gain < center.gain &&
          distant.gain < right.gain && distant.gain > 0 && Audio::spatialMix({}, north, {0,0,20}, 20).gain == 0,
          "distance fades audio to silence at its range and remains stable at the listener");
    check(Audio::spatialMix({}, {0,0.8f,0.6f}, east, 20).pan > 0.8f &&
          Audio::spatialMix({}, north, {0,5,0}, 20).pan == 0,
          "pitch preserves stereo orientation and overhead sounds stay centered");
    resetEncounter();
    callTimer = 0;
    for (int i = 0; i < 30; ++i) updateSoundscape(0.05f);
    const float outside = ambienceLevel;
    camera.reset(XMVectorSet(8, heightmap.heightAt(8,50)+1.7f, 50, 1));
    for (int i = 0; i < 30; ++i) updateSoundscape(0.05f);
    check(ambienceLevel < outside * 0.5f && callTimer > 0,
          "forest calls reschedule and the jungle bed softens inside the lab");
    audio.setAmbienceVolume(0);
    const WorldCollision originalWorld = world;
    auto tick = [&](float seconds) {
        const int steps = static_cast<int>(std::ceil(seconds / 0.05f));
        for (int i = 0; i < steps; ++i) updateEnemies(0.05f);
    };
    auto playerAt = [&](float x, float z, float aboveGround = 1.7f) {
        camera.reset(XMVectorSet(x, heightmap.heightAt(x, z) + aboveGround, z, 1.0f));
    };
    auto aimAt = [&](WorldPoint target) {
        XMVECTOR origin = camera.getPosition();
        const float dx = target.x - XMVectorGetX(origin), dy = target.y - XMVectorGetY(origin);
        const float dz = target.z - XMVectorGetZ(origin);
        camera.reset(origin);
        camera.rotate(std::atan2(dy, std::hypot(dx, dz)) / 0.002f,
                      (std::atan2(dz, dx) - XM_PIDIV2) / 0.002f);
    };
    auto isolate = [&]() {
        resetEncounter();
        world = WorldCollision{};
        world.setTerrain(&heightmap);
        // Bodies from unused guards are far outside the test arena.
        for (size_t i = 0; i < enemies.size(); ++i) {
            enemies[i] = Enemy{};
            enemies[i].health = 0;
            enemies[i].x = -100.0f + static_cast<float>(i) * 2.0f;
            enemies[i].z = -100.0f;
        }
        if (!enemies.empty()) {
            enemies[0] = Enemy{};
            enemies[0].x = 0.0f;
            enemies[0].z = 35.0f;
            enemies[0].yaw = 0.0f;
            enemies[0].animIndex = enemyIdleAnim;
        }
        playerAt(0, 47);
    };

    resetEncounter();
    check(weaponModelLoaded && weaponParts.size() == 8, "Blender pistol loads all eight material parts without fallback");
    check(enemies.size() == 7 && enemies.back().lookout, "six patrols and one tower sentry loaded");
    if (enemies.size() != 7) {
        log << "Cannot run encounter checks without the soldier asset.\n";
        return false;
    }
    check(enemyDeathAnim >= 0 && enemyFallDuration > 1.0f && enemyFallDuration < 3.0f &&
          enemyWalkAnim >= 0 && enemyIdleAnim >= 0 && enemyModel.findAnimation("Run") >= 0 &&
          enemyModel.findAnimation("TPose") >= 0,
          "Blender soldier retains locomotion clips and adds a complete Death clip");
    check(runClip >= 0 && sneakClip >= 0 && crawlClip >= 0 && aimClip >= 0 &&
          fireClip >= 0 && proneRestClip >= 0 && !bracePose.empty(), "all soldier action tracks bind by bone name");
    if (enemyDeathAnim >= 0) {
        auto samePose = [](const std::vector<GltfMat>& a, const std::vector<GltfMat>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                for (int j = 0; j < 16; ++j)
                    if (std::fabs(a[i][j] - b[i][j]) > 0.0001f) return false;
            return true;
        };
        std::vector<GltfMat> firstPose, finalPose, laterPose;
        poseAnimation(enemyModel, enemyDeathAnim, 0, firstPose, false);
        poseAnimation(enemyModel, enemyDeathAnim, enemyFallDuration, finalPose, false);
        poseAnimation(enemyModel, enemyDeathAnim, enemyFallDuration + 10, laterPose, false);
        check(samePose(finalPose, laterPose) && !samePose(firstPose, finalPose),
              "one-shot animation clamps at the final pose instead of looping upright");
        poseAnimation(enemyModel, enemyDeathAnim, -1, laterPose, false);
        check(samePose(firstPose, laterPose), "negative one-shot time clamps to its first frame");
        poseAnimation(enemyModel, enemyIdleAnim, 0.1f, firstPose);
        poseAnimation(enemyModel, enemyIdleAnim, enemyModel.animations[enemyIdleAnim].duration + 0.1f, laterPose);
        check(samePose(firstPose, laterPose), "idle animations still loop after adding one-shot playback");

        isolate();
        enemies[0].animIndex = enemyWalkAnim; enemies[0].animTime = 0.37f;
        poseEnemy(enemies[0], firstPose);
        killEnemy(0);
        poseEnemy(enemies[0], laterPose);
        check(samePose(firstPose, laterPose) && enemies[0].animIndex == enemyDeathAnim,
              "death starts at the current walking pose without an idle-pose snap");
        updateEnemyDeaths(0.4f);
        enemies[1] = Enemy{}; enemies[1].x = 3; enemies[1].z = 35;
        enemies[1].animIndex = enemyIdleAnim;
        killEnemy(1);
        updateEnemyDeaths(0.1f);
        check(std::fabs(enemies[0].fallTime - 0.5f) < 0.001f &&
              std::fabs(enemies[1].fallTime - 0.1f) < 0.001f,
              "multiple guards play independent death animations");
        killEnemy(0);
        check(kills == 2 && std::fabs(enemies[0].fallTime - 0.5f) < 0.001f,
              "repeated damage cannot restart death or count another kill");
        mission = MissionState::Won;
        updateEnemies(10.0f);
        check(enemies[0].fallTime == enemyFallDuration && enemies[1].fallTime == enemyFallDuration &&
              !enemies[0].deathPoseUploaded,
              "death animation finishes after mission completion even without intervening renders");
        updateEnemySkinning();
        check(enemies[0].deathPoseUploaded && enemies[1].deathPoseUploaded,
              "a skipped fall still uploads the final corpse pose");

        float corpseTop = -1e9f, minClearance = 1e9f;
        bool finalBufferMatches = true;
        std::vector<GltfMat> joints;
        std::vector<XMFLOAT3> positions, normals;
        const Enemy& corpse = enemies[0];
        float ground = heightmap.heightAt(corpse.x, corpse.z);
        for (size_t mi = 0; mi < enemyModel.meshes.size(); ++mi) {
            const SkinnedMesh& mesh = enemyModel.meshes[mi];
            buildJointMatrices(enemyModel, mesh.skin, finalPose, joints);
            skinMesh(mesh, joints, positions, normals);
            Vertex* uploaded = nullptr;
            D3D12_RANGE range{0, mesh.vertices.size() * sizeof(Vertex)};
            if (FAILED(enemyVertexBuffers[0][mi]->Map(0, &range, reinterpret_cast<void**>(&uploaded)))) {
                finalBufferMatches = false;
                continue;
            }
            for (size_t i = 0; i < positions.size(); ++i) {
                const XMFLOAT3& p = uploaded[i].position;
                finalBufferMatches &= std::fabs(p.x - (positions[i].x - enemyCx) * enemyScale) < 0.0001f &&
                                      std::fabs(p.y - (positions[i].y - enemyMinY) * enemyScale) < 0.0001f &&
                                      std::fabs(p.z - (-positions[i].z - enemyCz) * enemyScale) < 0.0001f;
                corpseTop = fmaxf(corpseTop, p.y);
                minClearance = fminf(minClearance, p.y + ground + corpse.groundOffset -
                    heightmap.heightAt(corpse.x + p.x, corpse.z + p.z));
            }
            D3D12_RANGE written{0, 0};
            enemyVertexBuffers[0][mi]->Unmap(0, &written);
        }
        check(finalBufferMatches && corpseTop < 0.8f && corpseTop > 0.1f,
              "rendered vertices hold a low skeletal corpse pose without a whole-body tip matrix");
        check(minClearance >= -0.001f && minClearance < 0.03f,
              "the complete corpse rests on terrain without sinking or hovering");
        log << "Corpse height=" << corpseTop << " minimum terrain clearance=" << minClearance << '\n';

        // Turn the corpse across a hillside, checking the yaw-transformed
        // footprint against the actual terrain rather than a flat proxy.
        Enemy& hillside = enemies[0];
        hillside.x = 47; hillside.z = 22; hillside.yaw = 1.2f;
        hillside.deathPoseUploaded = false;
        updateEnemySkinning();
        float slopeClearance = 1e9f;
        float lowestTerrain = 1e9f, highestTerrain = -1e9f;
        ground = heightmap.heightAt(hillside.x, hillside.z);
        for (const SkinnedMesh& mesh : enemyModel.meshes) {
            buildJointMatrices(enemyModel, mesh.skin, finalPose, joints);
            skinMesh(mesh, joints, positions, normals);
            for (const XMFLOAT3& p : positions) {
                float x = (p.x - enemyCx) * enemyScale, z = (-p.z - enemyCz) * enemyScale;
                float terrain = heightmap.heightAt(hillside.x + x*cosf(hillside.yaw) + z*sinf(hillside.yaw),
                                                  hillside.z - x*sinf(hillside.yaw) + z*cosf(hillside.yaw));
                lowestTerrain = fminf(lowestTerrain, terrain); highestTerrain = fmaxf(highestTerrain, terrain);
                slopeClearance = fminf(slopeClearance, (p.y - enemyMinY) * enemyScale + ground +
                                       hillside.groundOffset - terrain);
            }
        }
        check(highestTerrain - lowestTerrain > 0.05f && slopeClearance >= -0.001f && slopeClearance < 0.03f,
              "a rotated corpse is supported on sloping terrain");
        log << "Hillside height difference=" << highestTerrain-lowestTerrain << " clearance=" << slopeClearance << '\n';
        resetEncounter();
        check(std::all_of(enemies.begin(), enemies.end(), [](const Enemy& e) {
                  return e.fallTime == 0 && !e.deathPoseUploaded && e.deathSourcePose.empty() && e.groundOffset == 0;
              }), "retry clears corpse poses, clocks and terrain offsets");
    }
    // The animation checks use an isolated arena. Restore the actual camp and forest.
    world = originalWorld;
    resetEncounter();
    const std::vector<Enemy> initial = enemies;
    std::array<size_t, PlantCount> counts{};
    for (const PlantInstance& plant : plants) ++counts[plant.kind];
    check(vegetation[Palm].size() == 2 && vegetation[Ceiba].size() == 2 &&
          vegetation[Heliconia].size() == 1 && vegetation[Fern].size() == 1 &&
          std::all_of(counts.begin(), counts.end(), [](size_t count) { return count > 0; }),
          "all four rainforest models load and populate the scene");
    check(trees.size() == counts[Palm] + counts[Ceiba] &&
          std::all_of(trees.begin(), trees.end(), [&](const Tree& t) {
              return world.blocked(t.x, t.z, 0.1f, heightmap.heightAt(t.x,t.z), 1.7f);
          }), "only woody plants register trunks and every trunk blocks movement");
    const WorldPoint spawn{0, heightmap.heightAt(0, 0), 0};
    check(!world.findPath(spawn, shutdownPoint).empty(), "camp navigation connects the player approach to the shutdown console");
    const float yardLevel = heightmap.heightAt(0,46);
    check(!world.blocked(0,26,.45f,yardLevel,2.2f) && !world.blocked(-20,46,.45f,yardLevel,2.2f) &&
          !world.findPath({-22,yardLevel,46}, shutdownPoint).empty(), "both gates remain open to the lab");
    check(world.blocked(-6,64.4f,.3f,yardLevel,1.7f) && world.blocked(17.4f,35,.3f,yardLevel,1.7f) &&
          world.blocked(-8,44,.3f,yardLevel,1.7f), "container, generator and stores have solid collision");
    check(world.trace({8,yardLevel+1.6f,43},{8,yardLevel+1.6f,48}) >= 0.999f &&
          world.trace({2,yardLevel+1.6f,43},{2,yardLevel+1.6f,48}) < 0.999f,
          "open lab doorway and closed louvers match visual cover");
    bool routesReachable = true;
    for (const Enemy& guard : enemies)
        for (size_t i = 0; i < guard.patrol.size(); ++i)
            routesReachable &= !world.findPath(guard.patrol[i], guard.patrol[(i + 1) % guard.patrol.size()]).empty();
    check(routesReachable, "every camp patrol route has a navigable return loop");
    bool openTrails = true;
    for (int i=0;i<=100;++i) {
        float z=i*0.25f, x=1.25f*sinf(z*0.24f);
        openTrails &= GameTextures::trailAt(x,z).road>0.9f &&
                      !world.blocked(x,z,0.32f,heightmap.heightAt(x,z),1.82f);
    }
    const WorldPoint fork[] = {{0,0,2},{-12,0,6},{-25,0,13},{-24,0,24},{-26,0,39},{-24,0,46},{-19,0,46}};
    for (size_t j=1;j<std::size(fork);++j) for (int i=0;i<40;++i) {
        float x=std::lerp(fork[j-1].x,fork[j].x,i/40.f);
        float z=std::lerp(fork[j-1].z,fork[j].z,i/40.f);
        openTrails &= GameTextures::trailAt(x,z).footpath>0.9f &&
                      !world.blocked(x,z,0.32f,heightmap.heightAt(x,z),1.82f);
    }
    check(openTrails,"road and footpath centre lines remain clear of solid scenery");
    tick(2.0f);
    check(health == 100 && detection == 0.0f &&
          std::all_of(enemies.begin(), enemies.end(), [](const Enemy& e) { return e.state == GuardState::Patrol; }),
          "spawn is safe: guards patrol without knowing the concealed player's location");
    bool patrolsMoved = true;
    for (size_t i = 0; i < patrolGuards; ++i)
        patrolsMoved &= std::hypot(enemies[i].x - initial[i].x, enemies[i].z - initial[i].z) > 0.5f;
    const auto& lookout = enemies.back();
    check(lookout.x==towerDeck.x && lookout.z==towerDeck.z && guardFloor(lookout)>yardLevel+3 &&
          lookout.yaw!=initial.back().yaw && lookout.path.empty(), "sentry scans from the elevated deck");
    check(patrolsMoved, "all six guards can move along their real camp patrol routes");

    isolate();
    const float floor = heightmap.heightAt(0, 40);
    world.addBox({{-3, floor, 40}, {3, floor + 4, 41}});
    tick(4.0f);
    check(enemies[0].suspicion == 0.0f && health == 100, "solid cover blocks guard sight and attacks");

    isolate();
    playerAt(0, 30);
    tick(3.0f);
    check(enemies[0].suspicion == 0.0f, "player behind a guard is outside its sight cone");

    auto timeToSpot = [&](bool crouch) {
        isolate();
        crouched = crouch;
        playerAt(0, 47, crouch ? 1.05f : 1.7f);
        float seconds = 0.0f;
        while (seconds < 12.0f && enemies[0].state != GuardState::Combat) {
            updateEnemies(0.05f);
            seconds += 0.05f;
        }
        return seconds;
    };
    const float standingTime = timeToSpot(false), crouchingTime = timeToSpot(true);
    check(standingTime > 0.5f && standingTime < 8.0f && crouchingTime > standingTime * 1.3f && crouchingTime < 12.0f,
          "sight detection accumulates and crouching buys more time");
    log << "Detection seconds: standing=" << standingTime << " crouching=" << crouchingTime << '\n';

    isolate();
    const WorldPoint sound{0, heightmap.heightAt(0, 43), 43};
    emitNoise(sound, 10.0f);
    check(enemies[0].state == GuardState::Investigate && std::fabs(enemies[0].lastKnown.z - 43.0f) < 0.01f,
          "nearby ground-level footsteps create a remembered investigation location");
    playerAt(80, 80);
    tick(0.5f);
    check(enemies[0].animIndex == sneakClip && enemies[0].z > 35, "investigation uses a moving sneak cycle");
    tick(29.5f);
    check(enemies[0].state == GuardState::Patrol && std::fabs(enemies[0].lastKnown.z - 43.0f) < 0.01f,
          "unsuccessful investigation ends without following the hidden player's new position");
    isolate();
    emitNoise({0, floor + 1, 60}, 10.0f);
    check(enemies[0].state == GuardState::Patrol, "noise outside hearing radius is ignored");

    isolate();
    enemies[0].state = GuardState::Combat;
    enemies[0].suspicion = 1.0f;
    enemies[0].attackCooldown = 1.0f;
    tick(0.5f);
    check(health == 100, "combat includes an aim delay before the first shot");
    check(enemies[0].animIndex == aimClip && enemies[0].head.y < 1.6f,
          "stationary guard kneels during the aim delay");
    tick(0.6f);
    check(enemies[0].animIndex == fireClip, "firing triggers the one-shot upper body reaction");
    tick(0.4f);
    check(enemies[0].animIndex == aimClip, "guard returns to aim after recovery");
    check(health < 100 && damageFlash > 0.0f, "visible combat target takes damage with hit feedback");
    const int coveredHealth = health;
    world.addBox({{-25, floor, 40}, {25, floor + 4, 41}});
    playerAt(0, 47);
    tick(1.1f);
    check(health == coveredHealth && enemies[0].state == GuardState::Search,
          "breaking line of sight stops fire and starts a search");
    const WorldPoint remembered = enemies[0].lastKnown;
    playerAt(80, 80);
    tick(0.4f);
    check(enemies[0].lastKnown.x == remembered.x && enemies[0].lastKnown.z == remembered.z,
          "search uses the last seen position rather than live player tracking");

    isolate();
    playerAt(0, 60);
    enemies[0].state = GuardState::Combat;
    enemies[0].attackCooldown = 1.1f;
    tick(0.4f);
    check(enemies[0].animIndex == runClip && enemies[0].z > 36, "pursuit plays Run");
    tick(0.55f);
    check(enemies[0].animIndex == aimClip && health == 100, "pursuit stops to aim before firing");
    playerAt(80,80);
    tick(1.8f);
    check(enemies[0].state == GuardState::Search && enemies[0].animIndex == crawlClip &&
          enemies[0].head.y < 0.85f, "moving search starts with a low crawl");
    const auto& prone = enemies[0];
    const float groundY = heightmap.heightAt(prone.x, prone.z);
    playerAt(prone.x,prone.z+5);
    aimAt({prone.x,groundY+1.98f,prone.z});
    fireEquipped();
    check(prone.health == 100, "standing head volume is absent during the crawl");
    aimAt(prone.worldPoint(prone.head, groundY));
    fireEquipped();
    check(prone.health == 0 && headshots == 1, "prone hit zone follows the animated head");
    check(enemies[0].proneDeath && enemies[0].animIndex == proneRestClip, "prone guard settles without rising");

    isolate();
    enemies[1] = Enemy{};
    enemies[1].x = 0; enemies[1].z = 39; enemies[1].health = 0;
    playerAt(80, 80);
    tick(0.1f);
    check((enemies[0].seenBodies & 2u) != 0 && enemies[0].state == GuardState::Investigate,
          "a visible corpse starts a guard investigation");
    check(alarmRaised && !arrived, "body discovery triggers the camp alarm");
    tick(31.0f);
    check(arrived && enemies.size()==initialGuards+reliefGuards, "one helicopter delivers two guards");
    raiseAlarm({});
    tick(0.1f);
    check(enemies.size()==initialGuards+reliefGuards, "repeated alarm cannot duplicate reinforcements");
    check(enemies[0].state == GuardState::Patrol, "the same corpse cannot restart searches forever");

    isolate();
    enemies[1] = Enemy{};
    enemies[1].x = 5; enemies[1].z = 35; enemies[1].yaw = XM_PI;
    enemies[0].suspicion = 0.99f;
    tick(0.1f);
    check(enemies[0].state == GuardState::Combat && enemies[1].state == GuardState::Investigate,
          "spotted-player warning alerts nearby guards without giving them instant combat sight");

    isolate();
    enemies[0].x = 0; enemies[0].z = 40;
    playerAt(0, 35);
    aimAt({0, heightmap.heightAt(0, 40) + 1.98f, 40});
    fireEquipped();
    check(enemies[0].health == 0 && kills == 1 && headshots == 1 && equipped.loaded == 11,
          "one suppressed headshot kills and consumes one round");
    killEnemy(0);
    check(kills == 1, "a dead guard cannot increment kill count twice");
    isolate();
    enemies[0].x = 0; enemies[0].z = 40;
    playerAt(0, 35);
    aimAt({0, heightmap.heightAt(0, 40) + 1.2f, 40});
    fireEquipped();
    const bool firstBodySurvives = enemies[0].health == 66;
    fireEquipped();
    const bool secondBodySurvives = enemies[0].health == 32;
    fireEquipped();
    check(firstBodySurvives && secondBodySurvives && enemies[0].health == 0 && kills == 1 && headshots == 0,
          "body hits require three rounds and preserve headshot accounting");
    isolate();
    enemies[0].x = 0; enemies[0].z = 40;
    playerAt(0, 35);
    aimAt({0, heightmap.heightAt(0, 40) + 1.98f, 40});
    world.addBox({{-2, floor, 37}, {2, floor + 4, 38}});
    fireEquipped();
    check(enemies[0].health == 100 && kills == 0, "world cover stops pistol hits before an enemy");

    isolate();
    enemies[0].x = 0; enemies[0].z = 40;
    playerAt(0, 38.5f, 1.05f);
    updateInteractions(0.05f, false, false);
    check(takedownTarget == 0, "close rear approach enables a takedown prompt");
    playerAt(0, 41.5f, 1.05f);
    aimAt({0, floor + 1.05f, 40});
    updateInteractions(0.05f, false, true);
    check(takedownTarget == -1 && enemies[0].health == 100, "front approach cannot silently take down a guard");
    playerAt(0, 38.5f, 1.05f);
    world.addBox({{-2, floor, 38.9f}, {2, floor + 4, 39.2f}});
    updateInteractions(0.05f, false, true);
    check(takedownTarget == -1 && enemies[0].health == 100, "walls prevent takedowns through cover");
    world = WorldCollision{}; world.setTerrain(&heightmap);
    updateInteractions(0.05f, false, true);
    check(enemies[0].health == 0 && silentKills == 1 && takedownTime > 0.0f,
          "valid rear takedown kills once and starts its recovery animation");

    world = originalWorld;
    resetEncounter();
    playerAt(shutdownPoint.x, shutdownPoint.z - 1.0f);
    updateInteractions(1.0f, true, false);
    check(canShutdown && shutdownProgress > 0.9f && !productionDisabled, "production shutdown requires holding interact");
    updateInteractions(0.05f, false, false);
    check(shutdownProgress == 0.0f, "releasing interact cancels shutdown progress");
    updateInteractions(1.0f, true, false);
    damagePlayer(1);
    check(shutdownProgress == 0.0f, "taking damage interrupts the shutdown");
    for (int i = 0; i < 62; ++i) updateInteractions(0.05f, true, false);
    check(productionDisabled, "holding interact for three seconds disables production in the real lab");
    updateInteractions(0.3f,false,false);
    selectRifle(true);
    updateAim(0.1f,true);
    check(scoped(),"completed console interaction releases equipment controls");
    selectRifle(false);
    updateMission();
    check(mission == MissionState::Playing, "disabled production alone does not win with guards alive");
    productionDisabled = false;
    for (size_t i = 0; i < enemies.size(); ++i) killEnemy(i);
    updateMission();
    check(mission == MissionState::Playing, "eliminating all guards alone does not win with production running");
    productionDisabled = true;
    updateMission();
    check(extracting && mission == MissionState::Playing, "both objectives unlock the extraction zone");
    playerAt(0,0);
    updateMission();
    check(mission == MissionState::Won, "returning to insertion completes the mission");

    resetEncounter();
    shutdownProgress = 1.5f;
    damagePlayer(100);
    const std::vector<Enemy> atDeath = enemies;
    tick(1.0f);
    bool stationary = true;
    for (size_t i = 0; i < enemies.size(); ++i)
        stationary &= enemies[i].x == atDeath[i].x && enemies[i].z == atDeath[i].z;
    check(health == 0 && mission == MissionState::Dead && shutdownProgress == 0.0f && stationary,
          "lethal damage ends the encounter and stops living guard decisions");
    equipped.loaded = 0; equipped.reserve = 0; crouched = true; paused = true; productionDisabled = true;
    kills = initialGuards; headshots = 4; silentKills = 2;
    resetEncounter();
    check(mission == MissionState::Playing && health == 100 && equipped.loaded == 12 && equipped.reserve == 48 &&
          !crouched && !paused && !productionDisabled && kills == 0 && headshots == 0 && silentKills == 0 &&
          std::all_of(enemies.begin(), enemies.end(), [](const Enemy& e) {
              return e.health == 100 && e.state == GuardState::Patrol && e.suspicion == 0.0f && e.seenBodies == 0;
          }), "retry resets player, objectives, ammunition, guards and awareness");

    world = originalWorld;
    resetEncounter();
    auto capture = [&](const char* name) {
        screenCapture.requestCapture(name); render();
        std::ifstream file(name,std::ios::binary|std::ios::ate);
        check(file && file.tellg()>1024,name);
    };
    capture("screenshots/encounter-approach.bmp");
    check(shadowStats.visible == plants.size() && shadowStats.draws == 3 && !shadowStats.distant &&
          plantWind(Fern,0).bend > 0,
          "cached shadows include trunks and heliconias while responsive ferns cast dynamic shadows");
    // A one-pixel-wide source exercises the last stages of rectangular chains.
    const uint32_t strip[] = {0xff000000, 0xff000000, 0xff0000ff};
    const auto tail = TextureGen::buildMipmaps(strip, 1, 3, false);
    check(tail.size() == 1 && tail[0].width == 1 && tail[0].height == 1 &&
          tail[0].data[0] == 0xff000055 && TextureGen::buildMipmaps(strip, 1, 1, false).empty(),
          "mip chain includes odd edges and stops at one texel");
    const uint32_t leaf[] = {0xff209040, 0x00ffffff, 0x00000000, 0xff209040};
    const auto leafMip = TextureGen::buildMipmaps(leaf, 2, 2, true);
    check(leafMip.size() == 1 && (leafMip[0].data[0] & 0x00ffffff) == 0x00209040,
          "transparent texels do not tint the remaining leaf color");
    const Texture blade = GameTextures::generateGrassBlade(128);
    auto coverage = [](const Texture& image) {
        const auto count = std::count_if(image.data.begin(), image.data.end(),
            [](uint32_t p) { return (p >> 24) >= 102; });
        return double(count) / image.data.size();
    };
    const auto grassLevels = TextureGen::buildMipmaps(blade.data.data(), blade.width, blade.height, true);
    check(grassLevels.size() == 7 && std::abs(coverage(grassLevels[3]) - coverage(blade)) < 0.1,
          "grass retains alpha-tested coverage at the 8x8 mip");
    check(hudText.material.maps.baseColor->GetDesc().MipLevels == 1 && hudPanels.material.maps.baseColor->GetDesc().MipLevels == 1,
          "HUD atlas and palette stay at native resolution");
    auto completeChain = [](const Mesh& mesh) {
        if (!mesh.material.maps.baseColor) return false;
        const auto desc = mesh.material.maps.baseColor->GetDesc();
        UINT levels = 1;
        for (auto size = std::max<UINT64>(desc.Width, desc.Height); size > 1; size /= 2) ++levels;
        return desc.MipLevels == levels;
    };
    bool mipReady = completeChain(grassMesh) && !meshes.empty() && completeChain(meshes.front());
    bool lodReady = true;
    for (size_t kind = 0; kind < PlantCount; ++kind) {
        const auto& full = vegetation[kind];
        const auto& lod = vegetation[kind + PlantCount];
        mipReady &= std::all_of(full.begin(), full.end(), completeChain);
        lodReady &= !full.empty() && full.size() == lod.size();
        for (size_t i = 0; i < std::min(full.size(), lod.size()); ++i)
            lodReady &= lod[i].indexCount < full[i].indexCount &&
                        lod[i].material.textures.ptr == full[i].material.textures.ptr &&
                        lod[i].material.maps.baseColor.Get() == full[i].material.maps.baseColor.Get() &&
                        lod[i].material.maps.normal.Get() == full[i].material.maps.normal.Get();
    }
    auto mapped = [](const Mesh& m) {
        const auto& maps = m.material.maps;
        return maps.normal && maps.metallicRoughness && m.material.surface.x > 0 &&
               maps.normal->GetDesc().MipLevels > 1 && maps.metallicRoughness->GetDesc().MipLevels > 1;
    };
    check(compoundLoaded && meshes.size() >= 7 && mapped(meshes[0]) && mapped(meshes[1]) &&
          std::count_if(meshes.begin()+2, meshes.end(), mapped) >= 10,
          "authored compound, terrain and rocks load mipmapped normal and material maps");
    check(!vegetation[Palm].empty() && !vegetation[Ceiba].empty() &&
          mapped(vegetation[Palm].front()) && mapped(vegetation[Ceiba].front()),
          "both trunk types use bark relief");
    check(!enemyParts.empty() && enemyParts.front().material.maps.normal &&
          enemyParts.front().material.surface.x > 0 && enemyParts.front().material.surface.z == 0,
          "embedded glTF normal texture and nonmetallic factor reach the skinned material");
    check(mipReady, "terrain, grass and rainforest materials have complete GPU mip chains");
    check(lodReady, "reduced meshes use fewer triangles and share full-detail textures");
    check(plantStats.visible < plants.size() && plantStats.distant > 0 &&
          plantStats.distant < plantStats.visible && plantStats.draws > 0 && plantStats.draws <= 12,
          "camera pass culls plants and batches both detail levels by material");
    check(!grassTransforms.empty() && grassTransforms.size() < kGrassMaxClumps &&
          grassMesh.vertexCount == 12, "grass shares a segmented mesh with flexible tips");
    showPerformance = true;
    capture("screenshots/vegetation-stats.bmp");
    showPerformance = false;
    notificationTime=0;
    playerAt(-10,22,10);
    aimAt({0,yardLevel+1.5f,43});
    capture("screenshots/compound-overview.bmp");
    playerAt(0,17);
    aimAt({0,yardLevel+2.3f,26});
    capture("screenshots/compound-gate.bmp");
    selectRifle(true);
    capture("screenshots/sniper.bmp");
    aimAt({towerDeck.x,towerDeck.y+1.5f,towerDeck.z});
    for (int i=0;i<20;++i) updateAim(0.05f,true);
    capture("screenshots/tower-scope.bmp");
    check(scoped() && equipped.loaded==5 && rifleModel.indexCount>0, "second slot loads and zooms");
    auto magnification=[&]() { return XMVectorGetY(camera.getProjectionMatrix().r[1]); };
    check(fabsf(magnification()-6)<0.01f,"initial scope view is 6x");
    updateAim(0.016f,true,WHEEL_DELTA/2);
    check(zoomTarget==6,"partial wheel movement waits for a full notch");
    updateAim(0.016f,true,WHEEL_DELTA/2);
    check(zoomTarget==7 && zoom>6 && zoom<7,"wheel notches change zoom smoothly");
    auto settleZoom=[&](int notches) {
        updateAim(0.016f,true,notches*WHEEL_DELTA);
        float sensitivity=0;
        for(int i=0;i<20;++i) sensitivity=updateAim(0.05f,true);
        return sensitivity;
    };
    float highSensitivity=settleZoom(20);
    check(fabsf(magnification()-16)<0.01f && fabsf(highSensitivity-1.f/16)<0.001f,
          "zoom stops at 16x and scales screen motion");
    capture("screenshots/zoom-16x.bmp");
    float lowSensitivity=settleZoom(-20);
    check(fabsf(magnification()-4)<0.01f && fabsf(lowSensitivity-0.25f)<0.001f,
          "negative scrolling stops at 4x");
    capture("screenshots/zoom-4x.bmp");
    settleZoom(5);
    updateAim(0.1f,false,WHEEL_DELTA);
    selectRifle(false);
    updateAim(0.1f,true,-WHEEL_DELTA);
    selectRifle(true);
    settleZoom(0);
    check(fabsf(magnification()-9)<0.01f,"zoom persists across slot changes and ignores unscoped scrolling");
    settleZoom(-3);
    fireEquipped();
    check(enemies.back().health==0 && kills==1 && equipped.loaded==4,
          "tower sentry uses platform height for gameplay and mission count");
    selectRifle(false);
    check(!scoped() && equipped.loaded==12 && equipped.reserve==48, "pistol ammo survives switching");
    selectRifle(true);
    check(equipped.loaded==4 && equipped.reserve==15, "rifle ammo survives switching");
    resetEncounter();
    check(!rifleSelected && stowed.loaded==5 && stowed.reserve==15 &&
          enemies.back().lookout && enemies.back().health==100, "retry restores both slots and lookout");
    notificationTime=0;
    playerAt(0,17);
    aimAt({12, yardLevel+17, 47});
    capture("screenshots/clouds.bmp");
    playerAt(0,0);
    aimAt({0,heightmap.heightAt(0,10),10});
    capture("screenshots/road.bmp");
    playerAt(-3,9,3);
    raiseAlarm({0,0,35});
    updateAlarm(arrivalTime-3);
    aimAt({0,heightmap.heightAt(0,18)+4.2f,18});
    capture("screenshots/arrival.bmp");
    productionDisabled=true;
    for (size_t i=0; i<enemies.size(); ++i) killEnemy(i);
    updateMission();
    check(!extracting && mission==MissionState::Playing,"a pending arrival holds extraction");
    updateAlarm(3.1f);
    check(enemies.size()==initialGuards+reliefGuards &&
          !world.blocked(enemies.back().x,enemies.back().z,0.45f,heightmap.heightAt(0,18),2.2f),
          "relief guards spawn outside the compound in open terrain");
    for (size_t i=initialGuards; i<enemies.size(); ++i) killEnemy(i);
    updateMission();
    check(extracting,"clearing the response unlocks extraction");
    playerAt(0,7);
    aimAt({0,heightmap.heightAt(0,0),0});
    capture("screenshots/extraction.bmp");
    notificationTime=0;
    resetEncounter();
    check(!alarmRaised && !arrived && enemies.size()==initialGuards && !extracting,
          "restart clears response and extraction");
    notificationTime=0;
    playerAt(-24,46);
    aimAt({-14,yardLevel+1.6f,46});
    capture("screenshots/compound-west.bmp");
    playerAt(10,38);
    aimAt({17.4f,yardLevel+1.4f,35});
    capture("screenshots/compound-generator.bmp");
    playerAt(7,48);
    aimAt({7,yardLevel+1.5f,54});
    capture("screenshots/compound-lab.bmp");
    productionDisabled = true;
    capture("screenshots/compound-offline.bmp");
    productionDisabled = false;
    playerAt(-12,39);
    aimAt({-17.5f,yardLevel+3.2f,30.3f});
    capture("screenshots/compound-tower.bmp");
    playerAt(-9,55);
    aimAt({-6,yardLevel+1.4f,64.4f});
    capture("screenshots/compound-freight.bmp");
    playerAt(0,32);
    notificationTime=0;
    capture("screenshots/encounter-camp.bmp");
    recoilTime=recoilDuration*0.4f; flashTime=flashDuration;
    capture("screenshots/weapon-fire.bmp");
    recoilTime=flashTime=0; reloadTime=equipped.reloadSeconds*0.5f;
    capture("screenshots/weapon-reload.bmp");
    reloadTime=0;
    playerAt(8,50);
    updateInteractions(1.0f,true,false);
    capture("screenshots/encounter-console.bmp");
    shutdownProgress=consoleReach=0;
    aiming=true; aimBlend=1; camera.setFov(XM_PIDIV2-0.40f);
    capture("screenshots/encounter-aim.bmp");
    mission=MissionState::Won; kills=initialGuards; productionDisabled=true;
    capture("screenshots/encounter-success.bmp");
    mission=MissionState::Dead; health=0;
    capture("screenshots/encounter-death.bmp");

    isolate();
    notificationTime=0;
    playerAt(3.2f,38.5f,2.0f);
    aimAt({0,heightmap.heightAt(0,35)+0.85f,35});
    camera.setFov(0.85f);
    if (aimClip >= 0 && crawlClip >= 0) {
        Enemy& actor = enemies[0];
        auto action = [&](int clip, float elapsed, float travelled, const char* filename) {
            advanceGuardMotion(actor, clip, elapsed, travelled);
            capture(filename);
        };
        action(runClip, 0.5f, 0.39f, "screenshots/guard-run.bmp");
        action(sneakClip, 0.5f, 0.28f, "screenshots/guard-sneak.bmp");
        action(crawlClip, 0.9f, 0.19f, "screenshots/guard-crawl.bmp");
        check(actor.head.y < 0.85f, "crawling guard has a low head position");
        action(aimClip, 0.9f, 0, "screenshots/guard-aim.bmp");
        check(actor.head.y > 0.95f && actor.head.y < 1.6f, "crouched guard uses a lowered head position");
        action(fireClip, 0.055f, 0, "screenshots/guard-fire.bmp");
        actor = Enemy{};
        actor.z = 35;
        actor.animIndex = enemyIdleAnim;
    }
    capture("screenshots/guard-death-standing.bmp");
    killEnemy(0);
    updateEnemyDeaths(0.375f);
    capture("screenshots/guard-death-hit.bmp");
    updateEnemyDeaths(0.292f);
    capture("screenshots/guard-death-collapse.bmp");
    updateEnemyDeaths(0.375f);
    capture("screenshots/guard-death-impact.bmp");
    updateEnemyDeaths(2.0f);
    capture("screenshots/guard-death-settled.bmp");
    // Sample small patches of the same gravel in the fixed camera captures.
    // The renderer writes uncompressed, top-down 32-bit BMPs. Use relative
    // coordinates because the client area can vary with window decoration.
    auto brightness = [](const char* path, float u, float v) {
        std::ifstream bmp(path, std::ios::binary);
        BITMAPFILEHEADER file{};
        BITMAPINFOHEADER info{};
        bmp.read(reinterpret_cast<char*>(&file), sizeof(file));
        bmp.read(reinterpret_cast<char*>(&info), sizeof(info));
        if (!bmp || info.biBitCount != 32 || info.biHeight >= 0) return -1;
        const int x = static_cast<int>(u * info.biWidth);
        const int y = static_cast<int>(v * -info.biHeight);
        int sum = 0;
        for (int row = y - 2; row <= y + 2; ++row) {
            bmp.seekg(file.bfOffBits + 4 * (row * info.biWidth + x - 2));
            unsigned char pixels[5][4] = {};
            bmp.read(reinterpret_cast<char*>(pixels), sizeof(pixels));
            if (!bmp) return -1;
            for (const auto& pixel : pixels) sum += pixel[0] + pixel[1] + pixel[2];
        }
        return sum / 75;
    };
    check(brightness("screenshots/compound-lab.bmp",0.51f,0.65f) >
          brightness("screenshots/compound-offline.bmp",0.51f,0.65f)+8,
          "production shutdown dims the lab floor under the ceiling fixtures");
    const int yard = brightness("screenshots/encounter-camp.bmp", 0.26f, 0.69f);
    const int shade = brightness("screenshots/encounter-camp.bmp", 0.51f, 0.69f);
    check(shade > 0 && yard > shade + 10, "lab casts a shadow on the courtyard");
    const int standing = brightness("screenshots/guard-death-standing.bmp", 0.3125f, 0.528f);
    const int settled = brightness("screenshots/guard-death-settled.bmp", 0.3125f, 0.528f);
    check(standing > 0 && settled > standing + 10, "animated shadow clears the ground as the guard falls");

    world = originalWorld;
    resetEncounter();
    // Hold the camera, simulation and sun fixed while changing a single
    // material input. Compare patches away from the HUD and crosshair.
    auto difference = [&](const char* a, const char* b) {
        int changed = 0;
        for (int y=0; y<10; ++y) for (int x=0; x<14; ++x) {
            float u = 0.15f+x*0.05f, v = 0.25f+y*0.05f;
            int first = brightness(a,u,v), second = brightness(b,u,v);
            if (first < 0 || second < 0) return 0;
            if (std::abs(first-second) >= 2) ++changed;
        }
        return changed;
    };
    playerAt(8, 29, 1.1f);
    aimAt({8, heightmap.heightAt(8,26)+0.8f, 26});
    capture("screenshots/materials-wall.bmp");
    std::vector<XMFLOAT4> factors;
    for (auto& m : meshes) {
        factors.push_back(m.material.surface);
        m.material.surface.x = 0;
    }
    capture("screenshots/materials-flat.bmp");
    for (size_t i=0; i<meshes.size(); ++i) meshes[i].material.surface = factors[i];
    check(difference("screenshots/materials-wall.bmp","screenshots/materials-flat.bmp") > 10,
          "tangent-space normals change sunlit wall and ground shading");

    playerAt(8, 37, 8.9f);
    aimAt({8, heightmap.heightAt(8,50)+3.7f, 50});
    capture("screenshots/materials-roof.bmp");
    for (auto& m : meshes) m.material.surface.y = 0.35f;
    capture("screenshots/materials-gloss.bmp");
    for (size_t i=0; i<meshes.size(); ++i) meshes[i].material.surface = factors[i];
    check(difference("screenshots/materials-roof.bmp","screenshots/materials-gloss.bmp") > 10,
          "roughness changes the sun highlight on the metal roof");
    for (auto& m : meshes) m.material.surface.z = 0;
    capture("screenshots/materials-dielectric.bmp");
    for (size_t i=0; i<meshes.size(); ++i) meshes[i].material.surface = factors[i];
    check(difference("screenshots/materials-roof.bmp","screenshots/materials-dielectric.bmp") > 10,
          "metallic channel changes roof reflectance at fixed roughness");
    playerAt(0, 0, 5);
    aimAt({30, heightmap.heightAt(30, 0), 0});
    capture("screenshots/forest-shadows.bmp");
    playerAt(0, 3);
    aimAt({-8, heightmap.heightAt(-8, 10) + 4, 10});
    capture("screenshots/rainforest-trail.bmp");
    advanceWind(1.2f);
    capture("screenshots/rainforest-gust.bmp");
    // Check motion at fixed screen locations with the same camera and LODs.
    // Sum a small grid so the test does not depend on a single leaf edge.
    auto motion = [&](float x, float y) {
        int change = 0;
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
            const float u = x + 0.02f*i, v = y + 0.02f*j;
            const int a = brightness("screenshots/rainforest-trail.bmp", u, v);
            const int b = brightness("screenshots/rainforest-gust.bmp", u, v);
            if (a < 0 || b < 0) return -1;
            change += std::abs(a-b);
        }
        return change;
    };
    check(motion(0.42f, 0.27f) > 5, "palm fronds move in a gust");
    check(motion(0.20f, 0.30f) > 5, "canopy leaves move in a gust");
    check(motion(0.40f, 0.84f) > 5, "grass bends in a gust");
    check(motion(0.69f, 0.32f) > 0, "clouds drift above the trail");
    // A level north-facing camera with a 90 degree vertical FOV puts
    // the sun (slope 0.4) at 30 percent of the screen height.
    playerAt(0, 17);
    camera.setFov(XM_PIDIV2);
    capture("screenshots/sun.bmp");
    advanceWind(30);
    capture("screenshots/sun-drift.bmp");
    check(brightness("screenshots/sun.bmp",0.5f,0.30f) >= 249 &&
          brightness("screenshots/sun-drift.bmp",0.5f,0.30f) >= 249,
          "sun stays aligned with scene lighting as clouds move");
    // A subpixel pan across the far canopy for comparing texture aliasing.
    playerAt(0, 32, 3.5f);
    camera.rotate(85.0f, 0);
    capture("screenshots/canopy.bmp");
    camera.rotate(0, 0.25f);
    capture("screenshots/canopy-pan.bmp");
    resetEncounter();
    // Exercise the same Win32 transitions as interactive play on the hidden
    // test window. Read back rendered frames to verify the actual buffers.
    const HWND hwnd = window.getHandle();
    RECT original{};
    GetWindowRect(hwnd, &original);
    MONITORINFO display{sizeof(MONITORINFO)};
    GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &display);
    auto verifyFrame = [&](const char* path, int w, int h) {
        renderer.resize(window.getWidth(), window.getHeight());
        screenCapture.requestCapture(path);
        render();
        std::ifstream bmp(path, std::ios::binary);
        BITMAPINFOHEADER info{};
        bmp.seekg(sizeof(BITMAPFILEHEADER));
        bmp.read(reinterpret_cast<char*>(&info), sizeof(info));
        const auto projection = camera.getProjectionMatrix();
        const float aspect = XMVectorGetY(projection.r[1]) / XMVectorGetX(projection.r[0]);
        return bmp && info.biWidth == w && -info.biHeight == h &&
               std::abs(aspect - float(w)/h) < 0.0001f;
    };
    Input input;
    PostMessage(hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);
    PostMessage(hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA/2),0);
    check(window.processMessages(input) && input.getWheelDelta()==-3*WHEEL_DELTA/2 &&
          window.processMessages(input) && input.getWheelDelta()==0,
          "mouse wheel deltas accumulate with sign and clear on the next frame");
    PostMessage(hwnd, WM_KEYDOWN, VK_F11, 0);
    PostMessage(hwnd, WM_KEYDOWN, VK_F11, 1L << 30);
    check(window.processMessages(input), "message pump dispatches queued fullscreen keys");
    RECT full{};
    GetWindowRect(hwnd, &full);
    showPerformance = true;
    check(window.fullscreen() && EqualRect(&full, &display.rcMonitor) &&
          verifyFrame("screenshots/native-fullscreen.bmp", full.right-full.left, full.bottom-full.top),
          "fullscreen covers the current monitor at desktop resolution and ignores key repeat");
    log << "Native fullscreen " << renderer.getWidth() << "x" << renderer.getHeight() << '\n';
    PostMessage(hwnd, WM_SYSKEYDOWN, VK_RETURN, 1L << 29);
    check(window.processMessages(input), "message pump dispatches queued system keys");
    RECT restored{};
    GetWindowRect(hwnd, &restored);
    check(!window.fullscreen() && !IsWindowVisible(hwnd) && EqualRect(&original, &restored) &&
          verifyFrame("screenshots/restored.bmp", 1280, 720),
          "Alt+Enter restores window placement, decorations and client pixels");
    renderer.resize(0, 0);
    check(renderer.getWidth() == 1280 && renderer.getHeight() == 720,
          "minimization leaves the last nonzero buffers intact");
    auto resizeClient = [&](int w, int h, const char* path) {
        RECT frame{0, 0, w, h};
        AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
        SetWindowPos(hwnd, nullptr, 0, 0, frame.right-frame.left, frame.bottom-frame.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        check(verifyFrame(path, w, h), path);
    };
    resizeClient(1024, 768, "screenshots/aspect-4x3.bmp");
    resizeClient(1920, 810, "screenshots/aspect-wide.bmp");
    resizeClient(1920, 1080, "screenshots/full-hd.bmp");
    resizeClient(3840, 2160, "screenshots/uhd.bmp");
    PostMessage(hwnd, WM_CLOSE, 0, 0);
    check(!window.processMessages(input), "closing the window stops the message pump");
    log << "RESULT: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0;
}
