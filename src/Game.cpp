// Game flow: startup order, the per-frame update (movement, enemies, weapon
// state), and the per-frame draw order. Construction of the individual scene
// pieces lives in GameScene.cpp / GameEnemies.cpp / GameHud.cpp.
#include "Game.h"
#include "GameInternal.h"
#include <cmath>
#include <algorithm>
#include <string>
#include <stdexcept>
#include <cstring>

Game::Game(Renderer& r) : renderer(r), heightmap(128, 240.0f, 12.0f) {
    GameLogToFile("Game constructor: start");

    heightmap.flattenArea(0.0f, 46.0f, 25.0f, 25.0f);
    world.setTerrain(&heightmap);
    createTerrain();
    GameLogToFile("Game constructor: terrain created");
    createGrass();
    GameLogToFile("Game constructor: grass created");
    createTrees();
    if (!plants.empty()) {
        // Both passes are recorded before submission. Never overwrite the
        // shadow transforms with the smaller camera-visible list.
        const size_t bytes = plants.size() * sizeof(XMFLOAT4X4);
        visibleTransforms = renderer.createDynamicBuffer(bytes);
        shadowTransforms = renderer.createDynamicBuffer(bytes);
    }
    GameLogToFile("Game constructor: trees created");
    for (const Tree& t : trees) {
        float y = heightmap.heightAt(t.x, t.z);
        world.addBox({{t.x - t.radius, y, t.z - t.radius}, {t.x + t.radius, y + t.height, t.z + t.radius}});
    }
    createDetails();
    createCamp();
    createEnemies();
    GameLogToFile("Game constructor: enemies created");
    createSky();
    GameLogToFile("Game constructor: sky created");
    createWeapon();
    GameLogToFile("Game constructor: weapon created");
    createHud();
    GameLogToFile("Game constructor: hud created");
    audio.loadWav("sounds\\silenced.wav");
    createSounds();
    GameLogToFile("Game constructor: audio loaded");

    resetEncounter();

    renderer.finishInitialization();
    GameLogToFile("Game constructor: renderer finalized");
}

void Game::advanceWind(float dt) {
    // Four tiles east and three north per full cycle, matching the wind.
    cloudPhase = std::fmod(cloudPhase + dt / 2400.0, 1.0);
    // Vegetation frequencies share a 100 * 2pi second period.
    windSeconds = std::fmod(windSeconds + dt, 100.0 * XM_2PI);
}

WindMotion Game::plantWind(size_t batch, size_t part) const {
    // Both tree LODs export rigid wood first, then flexible leaf cards.
    if (batch % PlantCount == Fern)
        return {static_cast<float>(windSeconds),0.025f,0.12f,0.05f};
    if (part != 1) return {};
    const float t = static_cast<float>(windSeconds);
    switch (batch % PlantCount) {
    case Palm: return {t, 0.42f, 0.15f, 0.60f};
    case Ceiba: return {t, 0.23f, 0.19f, 0.32f};
    default: return {};
    }
}

void Game::drawStaticWorld(bool shadowPass) {
    XMMATRIX identity = XMMatrixIdentity();
    for (const Mesh& m : meshes) renderer.drawIndexed(m, identity);

    // Keep off-screen casters in the cached sun pass.
    BoundingFrustum frustum;
    if (!shadowPass) {
        BoundingFrustum view;
        BoundingFrustum::CreateFromMatrix(view, camera.getProjectionMatrix());
        view.Transform(frustum, XMMatrixInverse(nullptr, camera.getViewMatrix()));
    }
    auto& stats = shadowPass ? shadowStats : plantStats;
    stats = {};
    const XMVECTOR eye = camera.getPosition();
    const float focalScale = XMVectorGetY(camera.getProjectionMatrix().r[1]);
    for (auto& batch : plantBatches) batch.clear();
    for (PlantInstance& plant : plants) {
        size_t batch = plant.kind;
        if (!shadowPass) {
            // Allow for bent tips without changing the LOD threshold.
            auto swept = plant.bounds;
            if (plant.kind == Palm || plant.kind == Ceiba) swept.Radius += 0.85f;
            if (!frustum.Intersects(swept)) continue;
            // Estimate apparent size with the current FOV. Separate switch
            // distances avoid flickering between meshes near the threshold.
            const auto delta = XMVectorSubtract(XMLoadFloat3(&plant.bounds.Center), eye);
            const float d2 = XMVectorGetX(XMVector3LengthSq(delta));
            const float cutoff = plant.bounds.Radius * focalScale * (plant.distant ? 6.5f : 7.5f);
            plant.distant = d2 > cutoff * cutoff && !vegetation[plant.kind + PlantCount].empty();
            if (plant.distant) {
                batch += PlantCount;
                ++stats.distant;
            }
        }
        plantBatches[batch].push_back(plant.transform);
        ++stats.visible;
    }
    if (!stats.visible) return;

    auto* buffer = shadowPass ? shadowTransforms.Get() : visibleTransforms.Get();
    void* mapped = nullptr;
    D3D12_RANGE noRead{};
    if (FAILED(buffer->Map(0, &noRead, &mapped))) throw std::runtime_error("Cannot upload vegetation");
    auto* dst = static_cast<XMFLOAT4X4*>(mapped);
    for (const auto& batch : plantBatches) {
        if (batch.empty()) continue;
        std::memcpy(dst, batch.data(), batch.size() * sizeof(XMFLOAT4X4));
        dst += batch.size();
    }
    buffer->Unmap(0, nullptr);

    renderer.beginInstances(buffer);
    uint32_t first = 0;
    for (size_t i = 0; i < plantBatches.size(); ++i) {
        const auto count = static_cast<uint32_t>(plantBatches[i].size());
        if (!count) continue;
        if (shadowPass) shadowCounts[i] = count;
        for (size_t j = 0; j < vegetation[i].size(); ++j) {
            const Mesh& part = vegetation[i][j];
            const WindMotion wind = plantWind(i, j);
            if (shadowPass && wind.bend > 0) continue;
            renderer.drawInstances(part, first, count, wind);
            ++stats.draws;
            stats.triangles += count * (part.indexCount / 3);
        }
        first += count;
    }
    renderer.endInstances();
}

// Reuse the full-detail, species-sorted instance stream from the first
// frame. Moving crowns must only appear in the dynamic depth layer.
void Game::drawWindShadows() {
    if (!shadowTransforms) return;
    renderer.beginInstances(shadowTransforms.Get());
    uint32_t first = 0;
    for (size_t i = 0; i < shadowCounts.size(); ++i) {
        const auto count = shadowCounts[i];
        if (!count) continue;
        for (size_t j = 0; j < vegetation[i].size(); ++j) {
            const WindMotion wind = plantWind(i, j);
            if (wind.bend > 0) renderer.drawInstances(vegetation[i][j], first, count, wind);
        }
        first += count;
    }
    renderer.endInstances();
}

void Game::drawEnemies() {
    for (size_t i = 0; i < enemies.size(); i++) {
        const Enemy& en = enemies[i];
        float gy = heightmap.heightAt(en.x, en.z) + en.groundOffset;
        XMMATRIX model = XMMatrixRotationY(en.yaw) * XMMatrixTranslation(en.x, gy, en.z);
        if (en.health <= 0 && enemyDeathAnim < 0 && !en.proneDeath) {
            // Fallback for installations that only have the original soldier.
            float p = fminf(en.fallTime / enemyFallDuration, 1.0f);
            model = XMMatrixRotationX(-(XM_PIDIV2 - 0.06f) * p * p) * model;
        }
        for (size_t j = 0; j < enemyParts.size(); j++) {
            renderer.drawIndexed(enemyParts[j], model, enemyVertexBuffers[i][j].Get());
        }
        // Reuse the existing game prop at the posed wrist in both render passes.
        if (en.health > 0 && aimClip >= 0 && (en.animIndex == aimClip || en.animIndex == fireClip)) {
            const float scale = 1.0f / weaponScale;
            const auto prop = XMMatrixTranslation(-weaponOffset.x,-weaponOffset.y,-weaponOffset.z) *
                XMMatrixScaling(scale,scale,scale) *
                XMMatrixTranslation(en.hand.x-0.034f,en.hand.y+0.065f,en.hand.z+0.13f) * model;
            for (const Mesh& part : weaponParts) renderer.drawIndexed(part, prop);
        }
    }
}

void Game::render(bool allowVsync) {
    camera.setAspectRatio(static_cast<float>(renderer.getWidth()) / renderer.getHeight());
    renderer.beginFrame();
    XMMATRIX proj = camera.getProjectionMatrix();
    // The sky and shadows share this sun direction. The low angle compresses the 240 m
    // terrain along light-space Y. Leave room above it for the tree crowns.
    const XMVECTOR sun = XMVector3Normalize(XMVectorSet(0, 0.4f, 1, 0));
    const XMVECTOR center = XMVectorSet(0, 7, 0, 1);
    const XMMATRIX lightView = XMMatrixLookAtLH(XMVectorAdd(center, XMVectorScale(sun, 160)),
                                                center, XMVectorSet(0, 1, 0, 0));
    const XMMATRIX lightProj = XMMatrixOrthographicLH(256, 144, 1, 320);
    CeilingLights lights;
    if (compoundLoaded) {
        const float floor = heightmap.heightAt(0,46);
        lights.lower = {0.1f, floor, 45.01f, productionDisabled ? 0.f : 1.f};
        lights.upper = {15.9f, floor+3.51f, 58.95f, floor+3.1f};
        lights.grid = {3,46,5,4};
    }
    XMFLOAT4 weather;
    XMStoreFloat4(&weather, camera.getPosition());
    weather.w = static_cast<float>(cloudPhase);
    // Keep motion translational. The centre ray stays parallel to the
    // unmodified view, and motion fades away during precision aiming.
    float motion = motionEnabled ? 1-aimBlend : 0;
    float sway = motion*walkAmount*0.012f*sinf(stridePhase);
    float bob = motion*(0.0035f*sinf(breath)+0.014f*walkAmount*sinf(2*stridePhase)-landingDip);
    auto view = camera.getViewMatrix()*XMMatrixTranslation(-sway,-bob,0);
    renderer.updateConstantBuffer(view, proj, lightView * lightProj, sun, lights, weather);

    if (!staticShadowsReady) {
        renderer.beginShadowPass(Renderer::ShadowLayer::Static);
        drawStaticWorld(true);
        renderer.endShadowPass(Renderer::ShadowLayer::Static);
        staticShadowsReady = true;
    }

    // Skin once so both passes use the same pose, including during falls.
    updateEnemySkinning();
    renderer.beginShadowPass(Renderer::ShadowLayer::Dynamic);
    drawWindShadows();
    drawArrival();
    drawEnemies();
    renderer.endShadowPass(Renderer::ShadowLayer::Dynamic);

    renderer.beginColorPass();
    renderer.clear(0.53f, 0.81f, 0.92f, 1.0f);
    drawStaticWorld(false);
    renderer.drawSky(skyMesh, camera.getPosition());

    // Grass: only the clumps in view around the camera exist, rebuilt into one
    // dynamic buffer each frame and drawn as a single world-space batch.
    updateGrass();
    if (!grassTransforms.empty()) {
        renderer.beginInstances(grassBuffer.Get());
        renderer.drawInstances(grassMesh, 0, static_cast<uint32_t>(grassTransforms.size()),
                               {static_cast<float>(windSeconds), 0.38f, 0.32f, 0.0f});
        renderer.endInstances();
    }

    drawEnemies();
    drawArrival();
    drawAirborne();

    // Weapon renders in view space with a recoil kick and, while reloading, a
    // dip-down-and-back animation.
    float kick = recoilTime / recoilDuration;
    float reloadPhase = reloadTime > 0.0f ? 1.0f - reloadTime / reloadDuration : 0.0f;
    float dip = sinf(reloadPhase * XM_PI);
    XMMATRIX recoil = XMMatrixRotationX(-0.22f * kick) *
                      XMMatrixTranslation(0.0f, 0.02f * kick, -0.12f * kick);
    XMMATRIX reload = XMMatrixRotationX(0.15f * dip) *
                      XMMatrixTranslation(0.0f, -0.12f * dip, 0.0f);
    float dipTakedown = sinf((takedownTime / 0.65f) * XM_PI) * 0.25f;
    // Align the tops of the sights with the aim ray, keeping the receiver below it.
    XMMATRIX aim = XMMatrixTranslation(-weaponOffset.x * aimBlend,
        -(weaponOffset.y + weaponSightHeight * weaponScale) * aimBlend - dipTakedown,
        0.04f * aimBlend);
    auto swing = XMMatrixTranslation(sway,bob,0);
    renderer.updateWeaponConstantBuffer(recoil * reload * aim * swing, proj);
    for (const Mesh& part : weaponParts) renderer.drawIndexedWeapon(part);
    if (flashTime > 0.0f) renderer.drawIndexedWeapon(flashMesh);
    drawHands(reloadPhase);

    // HUD overlay (screen-space), drawn last so it sits on top of everything.
    // Uniform HUD scale fits the reference canvas, even on ultrawide displays.
    const float relativeAspect = (renderer.getWidth() * 9.0f) / (renderer.getHeight() * 16.0f);
    renderer.updateHudConstantBuffer(std::min(1.0f, 1.0f/relativeAspect), std::min(1.0f, relativeAspect));
    drawHudText(relativeAspect);

    std::string captureFilename;
    if (screenCapture.takePendingCapture(captureFilename)) {
        renderer.captureCurrentFrame(captureFilename);
    }

    renderer.endFrame(allowVsync && vsync);
}
