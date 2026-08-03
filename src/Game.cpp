// Game flow: startup order, the per-frame update (movement, enemies, weapon
// state), and the per-frame draw order. Construction of the individual scene
// pieces lives in GameScene.cpp / GameEnemies.cpp / GameHud.cpp.
#include "Game.h"
#include "GameInternal.h"
#include <cmath>
#include <algorithm>
#include <string>

// Closest-approach test between the aim ray and a vertical body capsule
// [a,b] with radius r (segment-segment distance, Ericson 5.1.9). Returns the
// distance along the ray when it passes within r — a hit — else -1.
static float rayCapsuleHit(FXMVECTOR ro, FXMVECTOR rd, FXMVECTOR a, XMVECTOR b, float r) {
    const float range = 120.0f; // pistol reach in meters
    XMVECTOR d1 = XMVectorScale(rd, range);
    XMVECTOR d2 = XMVectorSubtract(b, a);
    XMVECTOR rv = XMVectorSubtract(ro, a);
    float A = range * range;
    float e = XMVectorGetX(XMVector3Dot(d2, d2));
    float f = XMVectorGetX(XMVector3Dot(d2, rv));
    float c = XMVectorGetX(XMVector3Dot(d1, rv));
    float bb = XMVectorGetX(XMVector3Dot(d1, d2));
    float denom = A * e - bb * bb;
    float s = denom > 1e-6f ? std::clamp((bb * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
    float t = std::clamp((bb * s + f) / e, 0.0f, 1.0f);
    s = std::clamp((bb * t - c) / A, 0.0f, 1.0f);
    XMVECTOR onRay = XMVectorAdd(ro, XMVectorScale(d1, s));
    XMVECTOR onBody = XMVectorAdd(a, XMVectorScale(d2, t));
    float dist = XMVectorGetX(XMVector3Length(XMVectorSubtract(onRay, onBody)));
    return dist <= r ? s * range : -1.0f;
}

Game::Game(Renderer& r) : renderer(r), heightmap(128, 240.0f, 12.0f) {
    GameLogToFile("Game constructor: start");
    camera.setAspectRatio(16.0f / 9.0f);

    createTerrain();
    GameLogToFile("Game constructor: terrain created");
    createGrass();
    GameLogToFile("Game constructor: grass created");
    createTrees();
    GameLogToFile("Game constructor: trees created");
    createEnemies();
    GameLogToFile("Game constructor: enemies created");
    createSky();
    GameLogToFile("Game constructor: sky created");
    createWeapon();
    GameLogToFile("Game constructor: weapon created");
    createHud();
    GameLogToFile("Game constructor: hud created");
    audio.loadWav("sounds\\silenced.wav");
    GameLogToFile("Game constructor: audio loaded");

    float ground = heightmap.heightAt(0.0f, 0.0f);
    camera.setPosition(XMVectorSet(0.0f, ground + eyeHeight, 0.0f, 1.0f));

    renderer.finishInitialization();
    GameLogToFile("Game constructor: renderer finalized");
}

Game::~Game() {
}

void Game::update(float dt, const Input& input) {
    float forward = 0, right = 0;
    if (input.isKeyPressed('W')) forward += 1;
    if (input.isKeyPressed('S')) forward -= 1;
    if (input.isKeyPressed('A')) right -= 1;
    if (input.isKeyPressed('D')) right += 1;

    camera.move(forward, right, dt, onGround);
    camera.rotate(-(float)input.getMouseDeltaY(), -(float)input.getMouseDeltaX());

    XMVECTOR pos = camera.getPosition();
    float px = XMVectorGetX(pos);
    float pz = XMVectorGetZ(pos);

    // Push the player out of any tree they walked into (simple radial collision).
    for (const Tree& t : trees) {
        float dx = px - t.x;
        float dz = pz - t.z;
        float d2 = dx * dx + dz * dz;
        if (d2 < treeRadius * treeRadius && d2 > 1e-5f) {
            float d = sqrtf(d2);
            px = t.x + dx / d * treeRadius;
            pz = t.z + dz / d * treeRadius;
        }
    }

    // Keep the player inside the terrain patch.
    float limit = heightmap.worldSize() * 0.5f - 2.0f;
    px = std::clamp(px, -limit, limit);
    pz = std::clamp(pz, -limit, limit);

    // Jumping and gravity. Space launches the player when grounded; the eye
    // position falls under gravity until it lands back on the heightmap.
    float groundEye = heightmap.heightAt(px, pz) + eyeHeight;
    if (input.isKeyPressed(VK_SPACE) && onGround) {
        verticalVelocity = jumpSpeed;
        onGround = false;
    }
    verticalVelocity -= gravity * dt;
    float py = XMVectorGetY(pos) + verticalVelocity * dt;
    if (py <= groundEye) {
        py = groundEye;
        verticalVelocity = 0.0f;
        onGround = true;
    }
    camera.setPosition(XMVectorSet(px, py, pz, 1.0f));

    // Enemies turn to face the player and walk toward them, stopping just
    // short; each plays its own clip (walk while moving, idle when stopped).
    for (Enemy& en : enemies) {
        if (en.health <= 0) {
            en.fallTime += dt; // corpses only advance their fall animation
            continue;
        }
        en.animTime += dt;
        float dx = px - en.x;
        float dz = pz - en.z;
        float dist = sqrtf(dx * dx + dz * dz);
        if (dist > 1e-4f) {
            en.yaw = atan2f(dx, dz); // model forward (+Z at yaw 0) points at the player
            if (dist > enemyStopDistance) {
                float step = enemySpeed * dt;
                en.x += dx / dist * step;
                en.z += dz / dist * step;
                en.animIndex = enemyWalkAnim;
            } else {
                en.animIndex = enemyIdleAnim;
            }
        }
    }

    // Reloading: refills the magazine from the reserve when the animation ends.
    bool reloading = reloadTime > 0.0f;
    if (reloading) {
        reloadTime -= dt;
        if (reloadTime <= 0.0f) {
            reloadTime = 0.0f;
            int need = magSize - magAmmo;
            int take = need < reserveAmmo ? need : reserveAmmo;
            magAmmo += take;
            reserveAmmo -= take;
        }
    }

    // Manual reload with R.
    if (input.isKeyPressed('R') && !reloading && magAmmo < magSize && reserveAmmo > 0) {
        reloadTime = reloadDuration;
        reloading = true;
    }

    // Shooting: left mouse fires, rate-limited, triggering recoil, flash, sound.
    if (input.isKeyPressed(VK_LBUTTON) && fireCooldown <= 0.0f && !reloading) {
        if (magAmmo > 0) {
            fireCooldown = fireRate;
            recoilTime = recoilDuration;
            flashTime = flashDuration;
            audio.play();
            magAmmo--;

            // Hit-scan: the nearest living enemy whose body capsule crosses
            // the aim ray takes the shot.
            XMVECTOR ro = camera.getPosition();
            XMVECTOR rd = camera.getForward();
            int hit = -1;
            float hitT = 1e9f;
            for (size_t i = 0; i < enemies.size(); i++) {
                if (enemies[i].health <= 0) continue;
                float gy = heightmap.heightAt(enemies[i].x, enemies[i].z);
                XMVECTOR a = XMVectorSet(enemies[i].x, gy + 0.4f, enemies[i].z, 1.0f);
                XMVECTOR b = XMVectorSet(enemies[i].x, gy + 1.9f, enemies[i].z, 1.0f);
                float t = rayCapsuleHit(ro, rd, a, b, enemyHitRadius);
                if (t >= 0.0f && t < hitT) {
                    hitT = t;
                    hit = (int)i;
                }
            }
            if (hit >= 0) {
                enemies[hit].health -= shotDamage;
                if (enemies[hit].health <= 0) {
                    enemies[hit].animIndex = enemyIdleAnim; // corpses settle in the neutral pose
                    GameLogToFile("enemy down");
                }
            }
        } else if (reserveAmmo > 0) {
            reloadTime = reloadDuration; // auto-reload on an empty magazine
        }
    }
    fireCooldown -= dt;
    recoilTime -= dt;
    if (recoilTime < 0.0f) recoilTime = 0.0f;
    flashTime -= dt;
    if (flashTime < 0.0f) flashTime = 0.0f;

    screenCapture.update(dt);
}

void Game::render() {
    renderer.beginFrame();
    renderer.clear(0.53f, 0.81f, 0.92f, 1.0f);

    XMMATRIX view = camera.getViewMatrix();
    XMMATRIX proj = camera.getProjectionMatrix();
    renderer.updateConstantBuffer(view, proj);

    XMMATRIX identity = XMMatrixIdentity();
    for (Mesh& m : meshes) {
        if (m.vertexBuffer) {
            renderer.drawIndexed(m.vertexBuffer, m.indexBuffer, m.indexCount, m.vertexCount, m.textureSRV, identity);
        }
    }

    // Grass: only the clumps in view around the camera exist, rebuilt into one
    // dynamic buffer each frame and drawn as a single world-space batch.
    updateGrass();
    if (grassMesh.indexCount > 0) {
        renderer.drawIndexed(grassMesh.vertexBuffer, grassMesh.indexBuffer, grassMesh.indexCount,
                             grassMesh.vertexCount, grassMesh.textureSRV, identity);
    }

    // Instanced trees: each instance redraws its kind's shared base meshes
    // (branches + leaf cards) with its placement matrix. Trees whose bounding
    // sphere lies fully behind the camera's view plane are skipped — with a
    // <180° horizontal FOV they can never be visible.
    XMVECTOR camPos = camera.getPosition();
    XMVECTOR camFwd = camera.getForward();
    for (size_t i = 0; i < treeInstances.size(); i++) {
        const XMFLOAT4X4& f = treeInstances[i];
        // Sphere at mid-tree height; radius covers the tallest scaled canopy.
        XMVECTOR center = XMVectorSet(f._41, f._42 + 6.0f, f._43, 1.0f);
        float d = XMVectorGetX(XMVector3Dot(camFwd, XMVectorSubtract(center, camPos)));
        if (d < -10.0f) continue;

        XMMATRIX model = XMLoadFloat4x4(&f);
        for (Mesh& part : treeKinds[treeKindIndex[i]]) {
            renderer.drawIndexed(part.vertexBuffer, part.indexBuffer, part.indexCount,
                                 part.vertexCount, part.textureSRV, model);
        }
    }

    // Enemies: each instance is skinned into its own vertex buffers for its
    // own clip/clock, then drawn at its placement matrix.
    updateEnemySkinning();
    for (size_t i = 0; i < enemyVertexBuffers.size(); i++) {
        const Enemy& en = enemies[i];
        float gy = heightmap.heightAt(en.x, en.z);
        XMMATRIX model = XMMatrixRotationY(en.yaw) * XMMatrixTranslation(en.x, gy, en.z);
        if (en.health <= 0) {
            // Dead: tip backward around the feet, easing in, then stay down
            // (stopped just shy of flat to avoid z-fighting with the terrain).
            float p = fminf(en.fallTime / enemyFallDuration, 1.0f);
            model = XMMatrixRotationX(-(XM_PIDIV2 - 0.06f) * p * p) * model;
        }
        for (size_t j = 0; j < enemyParts.size(); j++) {
            Mesh& part = enemyParts[j];
            renderer.drawIndexed(enemyVertexBuffers[i][j], part.indexBuffer, part.indexCount,
                                 part.vertexCount, part.textureSRV, model);
        }
    }

    // Weapon renders in view space with a recoil kick and, while reloading, a
    // dip-down-and-back animation.
    float kick = recoilTime / recoilDuration;
    float reloadPhase = reloadTime > 0.0f ? 1.0f - reloadTime / reloadDuration : 0.0f;
    float dip = sinf(reloadPhase * XM_PI);
    XMMATRIX recoil = XMMatrixRotationX(-0.22f * kick) *
                      XMMatrixTranslation(0.0f, 0.02f * kick, -0.12f * kick);
    XMMATRIX reload = XMMatrixRotationX(0.15f * dip) *
                      XMMatrixTranslation(0.0f, -0.12f * dip, 0.0f);
    renderer.updateWeaponConstantBuffer(recoil * reload, proj);
    renderer.drawIndexedWeapon(weaponMesh.vertexBuffer, weaponMesh.indexBuffer,
                               weaponMesh.indexCount, weaponMesh.vertexCount, weaponMesh.textureSRV);
    if (flashTime > 0.0f) {
        renderer.drawIndexedWeapon(flashMesh.vertexBuffer, flashMesh.indexBuffer,
                                   flashMesh.indexCount, flashMesh.vertexCount, flashMesh.textureSRV);
    }

    // HUD overlay (screen-space), drawn last so it sits on top of everything.
    renderer.updateHudConstantBuffer();
    for (Mesh& m : hudMeshes) {
        renderer.drawIndexedHud(m.vertexBuffer, m.indexBuffer, m.indexCount, m.vertexCount, m.textureSRV);
    }
    drawHudText();

    std::string captureFilename;
    if (screenCapture.takePendingCapture(captureFilename)) {
        renderer.captureCurrentFrame(captureFilename);
    }

    renderer.endFrame();
}
