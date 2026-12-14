#include "Game.h"
#include "GameInternal.h"
#include "CombatMath.h"
#include <algorithm>
#include <cmath>

static WorldPoint point(FXMVECTOR v) {
    return {XMVectorGetX(v), XMVectorGetY(v), XMVectorGetZ(v)};
}

void Game::resetEncounter() {
    audio.resetEffects();
    callTimer = 2.5f;
    alarmRaised = arrived = extracting = false;
    alarmTime = sirenTimer = rotorTimer = 0;
    alarmReport = {};
    stridePhase = walkAmount = breath = landingDip = consoleReach = 0;
    mission = MissionState::Playing;
    paused = crouched = aiming = productionDisabled = canShutdown = false;
    health = 100;
    equipped = pistolStart;
    stowed = rifleStart;
    rifleSelected = false;
    wheelRemainder = 0;
    reloadTime = fireCooldown = recoilTime = flashTime = 0.0f;
    detection = shutdownProgress = damageFlash = hitMarker = takedownTime = 0.0f;
    footstepTime = aimBlend = verticalVelocity = 0.0f;
    currentEyeHeight = eyeHeight; onGround = true;
    kills = headshots = silentKills = 0; takedownTarget = -1;
    previousFire = previousReload = previousJump = previousTakedown = false;
    previousPause = previousRestart = false;
    auto start=levelData.spawn;
    camera.reset(XMVectorSet(start.x, heightmap.heightAt(start.x,start.z)+eyeHeight, start.z, 1.0f));
    camera.setFov(XM_PIDIV2);
    resetEnemies();
    notification = "REACH THE LAB. ELIMINATE THE GUARDS. SHUT DOWN PRODUCTION.";
    if(levelData.custom) notification=levelData.camp ? "CUSTOM LEVEL - REACH THE LAB" : "CUSTOM LEVEL - FREE ROAM";
    notificationTime = 9.0f;
}

void Game::selectRifle(bool select) {
    if (select == rifleSelected || takedownTime > 0 || consoleReach > 0) return;
    std::swap(equipped,stowed);
    rifleSelected = select;
    wheelRemainder = 0;
    aiming = false;
    reloadTime = aimBlend = recoilTime = flashTime = 0;
    camera.setFov(XM_PIDIV2);
}

float Game::updateAim(float dt, bool held, int wheelDelta) {
    aiming = held && reloadTime <= 0 && takedownTime <= 0 && consoleReach <= 0;
    aimBlend += ((aiming ? 1.0f : 0.0f)-aimBlend)*fminf(1.0f,dt*12.0f);
    if (aiming && scoped()) {
        // Preserve partial notches from high-resolution wheels across frames.
        wheelRemainder += wheelDelta;
        int next = std::clamp(zoomTarget + wheelRemainder/WHEEL_DELTA, minZoom, maxZoom);
        wheelRemainder %= WHEEL_DELTA;
        if (next != zoomTarget) {
            zoomTarget = next;
            audio.playCue(static_cast<int>(SoundCue::ZoomClick),0.16f);
        }
    } else wheelRemainder = 0;

    zoom += (zoomTarget-zoom)*(1-expf(-18*dt));
    if (fabsf(zoom-zoomTarget)<0.001f) zoom=static_cast<float>(zoomTarget);
    float zoomFov = rifleSelected ? 2*atanf(1/zoom) : XM_PIDIV2-0.40f;
    float fov = XM_PIDIV2+(zoomFov-XM_PIDIV2)*aimBlend;
    camera.setFov(fov);
    // Keep on-screen motion consistent throughout the zoom transition.
    return rifleSelected ? tanf(fov*0.5f) : 1-aimBlend*0.35f;
}

void Game::update(float dt, const Input& input) {
    // Count wall-clock frames before clamping the simulation step.
    fpsTime += dt;
    ++fpsFrames;
    if (fpsTime >= 0.5f) {
        fps = static_cast<int>(std::round(fpsFrames / fpsTime));
        fpsTime = 0;
        fpsFrames = 0;
    }
    const bool performance = input.isKeyPressed(VK_F3);
    if (performance && !previousPerformance) showPerformance = !showPerformance;
    previousPerformance = performance;
    bool motion = input.isKeyPressed(VK_F6);
    if (motion && !previousMotion) motionEnabled = !motionEnabled;
    previousMotion = motion;
    const bool syncKey = input.isKeyPressed(VK_F8);
    if (syncKey && !previousVsync) vsync = !vsync;
    previousVsync = syncKey;
    dt = std::clamp(dt, 0.0f, 0.05f);
    bool fire = input.isKeyPressed(VK_LBUTTON), reload = input.isKeyPressed('R');
    bool jump = input.isKeyPressed(VK_SPACE), takedown = input.isKeyPressed('F');
    bool pause = input.isKeyPressed('P'), restart = input.isKeyPressed(VK_RETURN);
    bool firePressed = fire && !previousFire, reloadPressed = reload && !previousReload;
    bool jumpPressed = jump && !previousJump, takedownPressed = takedown && !previousTakedown;
    bool pausePressed = pause && !previousPause;
    bool restartPressed = restart && !previousRestart && !input.isKeyPressed(VK_MENU);
    previousFire = fire; previousReload = reload; previousJump = jump;
    previousTakedown = takedown; previousPause = pause; previousRestart = restart;
    if (restartPressed && (mission != MissionState::Playing || paused)) {
        resetEncounter(); previousRestart = true; return;
    }
    if (pausePressed && mission == MissionState::Playing) paused = !paused;
    bool capture = input.isKeyPressed(VK_F12);
    if (capture && !previousCapture) screenCapture.requestCapture();
    previousCapture = capture;
    const bool suspended = paused || !input.isFocused();
    audio.setPaused(suspended);
    if (suspended) return;
    advanceWind(dt);
    if (mission != MissionState::Playing) {
        updateEnemyDeaths(dt);
        return;
    }

    damageFlash = fmaxf(0, damageFlash-dt); hitMarker = fmaxf(0, hitMarker-dt);
    takedownTime = fmaxf(0, takedownTime-dt); notificationTime = fmaxf(0, notificationTime-dt);
    fireCooldown = fmaxf(0, fireCooldown-dt); recoilTime = fmaxf(0, recoilTime-dt);
    flashTime = fmaxf(0, flashTime-dt);
    WorldPoint before = point(camera.getPosition());
    float feet = before.y-currentEyeHeight;
    bool wantedCrouch = input.isKeyPressed(VK_CONTROL);
    if (!wantedCrouch && crouched && world.blocked(before.x,before.z,0.32f,feet,eyeHeight+0.12f))
        wantedCrouch = true;
    crouched = wantedCrouch;
    currentEyeHeight += ((crouched ? 1.05f : eyeHeight)-currentEyeHeight)*fminf(1.0f,dt*12.0f);
    if (input.isKeyPressed('1')) selectRifle(false);
    else if (input.isKeyPressed('2')) selectRifle(true);
    float sensitivity = updateAim(dt,input.isKeyPressed(VK_RBUTTON),input.getWheelDelta());
    camera.rotate(-input.getMouseDeltaY()*sensitivity,-input.getMouseDeltaX()*sensitivity);
    float forward = (input.isKeyPressed('W') ? 1.0f : 0.0f)-(input.isKeyPressed('S') ? 1.0f : 0.0f);
    float right = (input.isKeyPressed('D') ? 1.0f : 0.0f)-(input.isKeyPressed('A') ? 1.0f : 0.0f);
    if (takedownTime > 0) forward = right = 0;
    camera.move(forward,right,dt,onGround,crouched ? 0.38f : (aiming ? 0.65f : 1.0f));
    WorldPoint desired = point(camera.getPosition());
    float px = before.x, pz = before.z;
    world.move(px,pz,desired.x,desired.z,0.32f,feet,currentEyeHeight+0.12f);
    float limit = heightmap.worldSize()*0.5f-2.0f;
    px = std::clamp(px,-limit,limit); pz = std::clamp(pz,-limit,limit);
    float ground = heightmap.heightAt(px,pz);
    if (onGround) {
        if (feet <= ground+0.3f) feet = ground;
        else {
            WorldPoint top{px,feet+0.04f,pz}, bottom{px,feet-0.25f,pz};
            float support=world.trace(top,bottom);
            if (support < 1.0f) feet=top.y+(bottom.y-top.y)*support;
            else onGround=false;
        }
    }
    if (jumpPressed && onGround && !crouched && takedownTime <= 0) {
        verticalVelocity = jumpSpeed; onGround = false;
        emitNoise({px,feet,pz},12.0f);
    }
    if (!onGround) {
        verticalVelocity -= gravity*dt;
        float nextFeet = feet+verticalVelocity*dt;
        if (verticalVelocity <= 0) {
            WorldPoint top{px,feet+0.02f,pz}, bottom{px,nextFeet,pz};
            float landing=world.trace(top,bottom);
            if (landing < 1.0f || nextFeet <= ground) {
                nextFeet=landing < 1.0f ? top.y+(bottom.y-top.y)*landing : ground;
                landingDip = std::min(0.06f,-verticalVelocity*0.006f);
                verticalVelocity=0; onGround=true;
            }
        } else {
            WorldPoint head{px,feet+currentEyeHeight+0.12f,pz};
            float ceiling=world.trace(head,{px,nextFeet+currentEyeHeight+0.12f,pz});
            if (ceiling < 1.0f) {
                nextFeet=feet+(nextFeet-feet)*ceiling-0.01f;
                verticalVelocity=0;
            }
        }
        feet = nextFeet;
    }
    camera.setPosition(XMVectorSet(px,feet+currentEyeHeight,pz,1));
    updateSoundscape(dt);
    float distance = sqrtf((px-before.x)*(px-before.x)+(pz-before.z)*(pz-before.z));
    breath = fmodf(breath+dt*1.65f,XM_2PI);
    stridePhase = fmodf(stridePhase+distance*(crouched ? 3.1f:1.75f),XM_2PI);
    walkAmount += ((onGround && distance > 0.005f ? 1.f:0.f)-walkAmount)*std::min(1.f,dt*10);
    landingDip *= expf(-dt*9);
    footstepTime -= dt;
    if (onGround && distance > 0.005f && footstepTime <= 0) {
        emitNoise({px,feet,pz},crouched ? 1.4f : 9.0f);
        playStep({px,feet,pz}, true);
        footstepTime = crouched ? 0.70f : 0.43f;
    }

    if (reloadTime > 0) {
        reloadTime = fmaxf(0,reloadTime-dt);
        if (reloadTime == 0) {
            int take = (std::min)(equipped.capacity-equipped.loaded,equipped.reserve);
            equipped.loaded += take; equipped.reserve -= take;
        }
    }
    if (reloadPressed && reloadTime <= 0 && equipped.loaded < equipped.capacity && equipped.reserve > 0)
        reloadTime = equipped.reloadSeconds;
    if (firePressed && fireCooldown <= 0 && reloadTime <= 0 && takedownTime <= 0) {
        if (equipped.loaded > 0) fireEquipped();
        else if (equipped.reserve > 0) reloadTime = equipped.reloadSeconds;
    }
    updateInteractions(dt,input.isKeyPressed('E'),takedownPressed);
    updateEnemies(dt);
    updateMission();
}

void Game::fireEquipped() {
    if (mission != MissionState::Playing || equipped.loaded <= 0) return;
    equipped.loaded--; fireCooldown = equipped.interval; recoilTime = recoilDuration; flashTime = flashDuration;
    if (rifleSelected) audio.playCue(static_cast<int>(SoundCue::Sniper),0.58f);
    else audio.play();
    WorldPoint origin = point(camera.getPosition()), dir = point(camera.getForward());
    constexpr float range = 120.0f;
    WorldPoint end{origin.x+dir.x*range,origin.y+dir.y*range,origin.z+dir.z*range};
    float wall = world.trace(origin,end)*range;
    float nearest = wall; int target = -1; bool head = false;
    for (size_t i=0; i<enemies.size(); ++i) {
        const Enemy& e = enemies[i];
        if (e.health <= 0) continue;
        float y = guardFloor(e);
        float headT = CombatMath::sphere(origin,dir,e.worldPoint(e.head,y),0.24f);
        float bodyT = -1;
        if (e.lowWeight <= 0) {
            bodyT = CombatMath::capsule(origin,dir,{e.x,y,e.z},0.45f,1.42f,0.34f);
        } else {
            // Trace the bent torso and legs instead of leaving a standing hit volume behind.
            auto test = [&](XMFLOAT3 center, float radius) {
                float t = CombatMath::sphere(origin,dir,e.worldPoint(center,y),radius);
                if (t >= 0 && (bodyT < 0 || t < bodyT)) bodyT = t;
            };
            for (float f : {0.f, 0.5f, 1.f}) {
                XMFLOAT3 p;
                XMStoreFloat3(&p, XMVectorLerp(XMLoadFloat3(&e.hips),XMLoadFloat3(&e.chest),f));
                test(p,0.29f);
            }
            for (const auto& leg : e.legs) test(leg,0.20f);
        }
        bool isHead = headT >= 0 && (bodyT < 0 || headT < bodyT);
        float hit = isHead ? headT : bodyT;
        if (hit >= 0 && hit < nearest) { nearest=hit; target=(int)i; head=isHead; }
    }
    emitNoise(origin,12.0f);
    if (target >= 0) {
        Enemy& e = enemies[target];
        hitMarker = head ? 0.35f : 0.18f;
        int damage = head || rifleSelected ? 100 : shotDamage;
        if (e.health <= damage) {
            if (head) headshots++;
            killEnemy((size_t)target);
            notification = head ? "HEADSHOT" : "GUARD DOWN"; notificationTime = 1.4f;
        } else {
            e.health -= damage; e.state = GuardState::Combat; e.suspicion = 1;
            e.lastKnown = origin; e.lostSightTime=0; e.attackCooldown=0.9f;
            e.path.clear(); e.repathTime=0;
        }
    } else if (wall < range) {
        emitNoise({origin.x+dir.x*wall,origin.y+dir.y*wall,origin.z+dir.z*wall},7.0f);
    }
}

void Game::updateInteractions(float dt, bool interact, bool takedown) {
    takedownTarget = -1; canShutdown = false;
    WorldPoint p = point(camera.getPosition()), facing = point(camera.getForward());
    float nearest = 2.0f;
    for (size_t i=0; i<enemies.size(); ++i) {
        const Enemy& e = enemies[i];
        if (e.health <= 0 || e.state == GuardState::Combat || reloadTime > 0 || takedownTime > 0) continue;
        float dx=e.x-p.x,dz=e.z-p.z, dist=sqrtf(dx*dx+dz*dz);
        float ey=guardFloor(e)+(e.lowWeight > 0 ? e.chest.y : 1.3f);
        if (dist < nearest && fabsf(p.y-ey) < 1.2f && CombatMath::behind(e.x,e.z,e.yaw,p.x,p.z) &&
            (dx*facing.x+dz*facing.z)/(dist+0.001f) > 0.65f && world.trace(p,{e.x,ey,e.z}) >= 0.999f) {
            nearest=dist; takedownTarget=(int)i;
        }
    }
    if (takedown && takedownTarget >= 0) {
        killEnemy((size_t)takedownTarget); silentKills++; takedownTime=0.65f;
        const Enemy& target = enemies[takedownTarget];
        playAt(SoundCue::Takedown, {target.x, guardFloor(target)+1, target.z}, 1, 8);
        emitNoise(p,2.0f); takedownTarget=-1;
        notification="SILENT TAKEDOWN"; notificationTime=1.8f;
    }
    float dx=p.x-shutdownPoint.x,dz=p.z-shutdownPoint.z;
    canShutdown = levelData.camp && !productionDisabled && onGround && dx*dx+dz*dz < 2.5f*2.5f &&
                  fabsf(p.y-shutdownPoint.y) < 2.0f && world.trace(p,shutdownPoint) >= 0.999f;
    if (canShutdown && interact && takedownTime <= 0 && reloadTime <= 0) {
        shutdownProgress = fminf(3.0f,shutdownProgress+dt);
        if (shutdownProgress >= 3.0f) {
            productionDisabled=true; canShutdown=false;
            playAt(SoundCue::Shutdown, shutdownPoint, 0.85f, 16);
            notification="PRODUCTION DISABLED. CLEAR THE REMAINING GUARDS."; notificationTime=4;
            emitNoise(shutdownPoint,18.0f);
        }
    } else if (!productionDisabled) shutdownProgress=0;
    float targetReach = !productionDisabled && shutdownProgress > 0 ? 1.f : 0.f;
    consoleReach += std::clamp(targetReach-consoleReach,-dt*4,dt*4);
}

void Game::updateMission() {
    if (mission != MissionState::Playing) return;
    if (health <= 0) { mission=MissionState::Dead; return; }
    if (productionDisabled && (levelData.custom || !enemies.empty()) &&
        std::all_of(enemies.begin(),enemies.end(),[](const Enemy& e){return e.health<=0;})) {
        if (alarmRaised && !arrived) return;
        if (!extracting) {
            extracting = true;
            notification="RETURN TO INSERTION FOR EXTRACTION";
            notificationTime=6;
        }
        auto p = point(camera.getPosition());
        p.x-=levelData.spawn.x; p.z-=levelData.spawn.z;
        if (!onGround || p.x*p.x+p.z*p.z > 9) return;
        mission=MissionState::Won; notification="EXTRACTED"; notificationTime=0;
        GameLogToFile("MISSION COMPLETE");
    }
}
