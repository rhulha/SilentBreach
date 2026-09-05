// --self-test runs these checks after the real game and renderer initialize.
// The checks exercise the same mission, ballistics and AI methods as gameplay.
#include "Game.h"
#include <algorithm>
#include <cmath>
#include <fstream>

bool Game::runEncounterChecks() {
    std::ofstream log("DirectXFPS_checks.log", std::ios::trunc);
    int passed = 0, failed = 0;
    auto check = [&](bool condition, const char* description) {
        log << (condition ? "PASS " : "FAIL ") << description << '\n';
        log.flush();
        condition ? ++passed : ++failed;
    };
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
    check(enemies.size() == 6, "six guards loaded with independent skinning buffers");
    if (enemies.size() != 6) {
        log << "Cannot run encounter checks without the soldier asset.\n";
        return false;
    }
    const std::vector<Enemy> initial = enemies;
    const WorldPoint spawn{0, heightmap.heightAt(0, 0), 0};
    check(!world.findPath(spawn, shutdownPoint).empty(), "camp navigation connects the player approach to the shutdown console");
    bool routesReachable = true;
    for (const Enemy& guard : enemies)
        for (size_t i = 0; i < guard.patrol.size(); ++i)
            routesReachable &= !world.findPath(guard.patrol[i], guard.patrol[(i + 1) % guard.patrol.size()]).empty();
    check(routesReachable, "every camp patrol route has a navigable return loop");
    tick(2.0f);
    check(health == 100 && detection == 0.0f &&
          std::all_of(enemies.begin(), enemies.end(), [](const Enemy& e) { return e.state == GuardState::Patrol; }),
          "spawn is safe: guards patrol without knowing the concealed player's location");
    bool patrolsMoved = true;
    for (size_t i = 0; i < enemies.size(); ++i)
        patrolsMoved &= std::hypot(enemies[i].x - initial[i].x, enemies[i].z - initial[i].z) > 0.5f;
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
    tick(30.0f);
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
    tick(1.0f);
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
    enemies[1] = Enemy{};
    enemies[1].x = 0; enemies[1].z = 39; enemies[1].health = 0;
    playerAt(80, 80);
    tick(0.1f);
    check((enemies[0].seenBodies & 2u) != 0 && enemies[0].state == GuardState::Investigate,
          "a visible corpse starts a guard investigation");
    tick(31.0f);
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
    firePistol();
    check(enemies[0].health == 0 && kills == 1 && headshots == 1 && magAmmo == 11,
          "one suppressed headshot kills and consumes one round");
    killEnemy(0);
    check(kills == 1, "a dead guard cannot increment kill count twice");
    isolate();
    enemies[0].x = 0; enemies[0].z = 40;
    playerAt(0, 35);
    aimAt({0, heightmap.heightAt(0, 40) + 1.2f, 40});
    firePistol();
    const bool firstBodySurvives = enemies[0].health == 66;
    firePistol();
    const bool secondBodySurvives = enemies[0].health == 32;
    firePistol();
    check(firstBodySurvives && secondBodySurvives && enemies[0].health == 0 && kills == 1 && headshots == 0,
          "body hits require three rounds and preserve headshot accounting");
    isolate();
    enemies[0].x = 0; enemies[0].z = 40;
    playerAt(0, 35);
    aimAt({0, heightmap.heightAt(0, 40) + 1.98f, 40});
    world.addBox({{-2, floor, 37}, {2, floor + 4, 38}});
    firePistol();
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
    updateMission();
    check(mission == MissionState::Playing, "disabled production alone does not win with guards alive");
    productionDisabled = false;
    for (size_t i = 0; i < enemies.size(); ++i) killEnemy(i);
    updateMission();
    check(mission == MissionState::Playing, "eliminating all guards alone does not win with production running");
    productionDisabled = true;
    updateMission();
    check(mission == MissionState::Won, "eliminating the guards and disabling production completes the mission");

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
    magAmmo = 0; reserveAmmo = 0; crouched = true; paused = true; productionDisabled = true;
    kills = 6; headshots = 4; silentKills = 2;
    resetEncounter();
    check(mission == MissionState::Playing && health == 100 && magAmmo == 12 && reserveAmmo == 48 &&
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
    playerAt(0,32);
    notificationTime=0;
    capture("screenshots/encounter-camp.bmp");
    recoilTime=recoilDuration*0.4f; flashTime=flashDuration;
    capture("screenshots/weapon-fire.bmp");
    recoilTime=flashTime=0; reloadTime=reloadDuration*0.5f;
    capture("screenshots/weapon-reload.bmp");
    reloadTime=0;
    playerAt(8,50);
    updateInteractions(1.0f,true,false);
    capture("screenshots/encounter-console.bmp");
    aiming=true; aimBlend=1; camera.setFov(XM_PIDIV2-0.40f);
    capture("screenshots/encounter-aim.bmp");
    mission=MissionState::Won; kills=6; productionDisabled=true;
    capture("screenshots/encounter-success.bmp");
    mission=MissionState::Dead; health=0;
    capture("screenshots/encounter-death.bmp");
    resetEncounter();
    log << "RESULT: " << passed << " passed, " << failed << " failed.\n";
    return failed == 0;
}
