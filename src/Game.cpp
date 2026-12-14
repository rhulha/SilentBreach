// Game flow: startup order, the per-frame update (movement, enemies, weapon
// state), and the per-frame draw order. Construction of the individual scene
// pieces lives in GameScene.cpp / GameEnemies.cpp / GameHud.cpp.
#include "Game.h"
#include "GameInternal.h"
#include <cmath>
#include <algorithm>
#include <string>
#include <unordered_set>

Game::Game(Renderer& r) : renderer(r), heightmap(128, 240.0f, 12.0f) {
    GameLogToFile("Game constructor: start");
    camera.setAspectRatio(16.0f / 9.0f);

    heightmap.flattenArea(0.0f, 46.0f, 25.0f, 25.0f);
    world.setTerrain(&heightmap);
    createTerrain();
    GameLogToFile("Game constructor: terrain created");
    createGrass();
    GameLogToFile("Game constructor: grass created");
    createTrees();
    GameLogToFile("Game constructor: trees created");
    for (const Tree& t : trees) {
        float y = heightmap.heightAt(t.x, t.z);
        world.addBox({{t.x - 0.65f, y, t.z - 0.65f}, {t.x + 0.65f, y + 8.0f, t.z + 0.65f}});
    }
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

// Short synthesized effects, registered in SoundCue order so the enum doubles
// as the cue index. One noise generator runs across all cues on purpose.
void Game::createSounds() {
    const float rate = static_cast<float>(Audio::kCueSampleRate);
    uint32_t random = 87123;
    for (int cue = 0; cue < static_cast<int>(SoundCue::Count); ++cue) {
        float duration = cue == 3 ? 0.7f : (cue == 4 ? 0.3f : 0.18f);
        std::vector<int16_t> samples(static_cast<size_t>(duration * rate));
        float filtered = 0;
        for (size_t i = 0; i < samples.size(); ++i) {
            float t = static_cast<float>(i) / rate;
            random = random * 1664525u + 1013904223u;
            float noise = static_cast<float>((random >> 8) & 65535) / 32768.0f - 1.0f;
            filtered = filtered * 0.82f + noise * 0.18f;
            float value = 0;
            if (cue == 0) value = (filtered * 0.55f + std::sin(t * 360.0f) * 0.10f) * std::exp(-t * 32.0f);
            if (cue == 1) value = (noise * 0.65f + std::sin(t * 550.0f) * 0.3f) * std::exp(-t * 40.0f);
            if (cue == 2) value = (filtered * 0.7f + std::sin(t * 240.0f) * 0.25f) * std::exp(-t * 24.0f);
            if (cue == 3) value = std::sin(t * (t < 0.3f ? 3600.0f : 4700.0f)) * 0.12f * std::sin(t / duration * 3.141593f);
            if (cue == 4) value = std::sin(t * 2400.0f) * 0.10f * std::sin(t / duration * 3.141593f);
            samples[i] = static_cast<int16_t>(value * 22000.0f);
        }
        audio.addCue(std::move(samples));
    }
}

Game::~Game() {
    std::unordered_set<ID3D12Resource*> resources;
    auto collect = [&](const Mesh& m) {
        if (m.vertexBuffer) resources.insert(m.vertexBuffer);
        if (m.indexBuffer) resources.insert(m.indexBuffer);
        if (m.texture) resources.insert(m.texture);
    };
    for (const auto& m : meshes) collect(m);
    for (const auto& m : skyMeshes) collect(m);
    for (const auto& kind : treeKinds) for (const auto& m : kind) collect(m);
    for (const auto& m : enemyParts) collect(m);
    for (const auto& m : weaponParts) collect(m);
    for (const auto& m : hudMeshes) collect(m);
    collect(grassMesh); collect(flashMesh); collect(hudText); collect(hudPanels);
    for (const auto& parts : enemyVertexBuffers) for (auto* buffer : parts) if (buffer) resources.insert(buffer);
    for (auto* texture : enemyTextures) if (texture) resources.insert(texture);
    for (auto* resource : resources) resource->Release();
}

void Game::drawStaticWorld(bool shadowPass) {
    XMMATRIX identity = XMMatrixIdentity();
    for (Mesh& m : meshes) {
        if (m.vertexBuffer) {
            renderer.drawIndexed(m.vertexBuffer, m.indexBuffer, m.indexCount, m.vertexCount, m.textureSRV, identity);
        }
    }

    // Off-camera trees can still cast shadows into the view.
    XMVECTOR camPos = camera.getPosition();
    XMVECTOR camFwd = camera.getForward();
    for (size_t i = 0; i < treeInstances.size(); i++) {
        const XMFLOAT4X4& f = treeInstances[i];
        // Sphere at mid-tree height; radius covers the tallest scaled canopy.
        XMVECTOR center = XMVectorSet(f._41, f._42 + 6.0f, f._43, 1.0f);
        float d = XMVectorGetX(XMVector3Dot(camFwd, XMVectorSubtract(center, camPos)));
        if (!shadowPass && d < -10.0f) continue;

        XMMATRIX model = XMLoadFloat4x4(&f);
        for (Mesh& part : treeKinds[treeKindIndex[i]]) {
            renderer.drawIndexed(part.vertexBuffer, part.indexBuffer, part.indexCount,
                                 part.vertexCount, part.textureSRV, model);
        }
    }
}

void Game::drawEnemies() {
    for (size_t i = 0; i < enemyVertexBuffers.size(); i++) {
        const Enemy& en = enemies[i];
        float gy = heightmap.heightAt(en.x, en.z) + en.deathGroundOffset;
        XMMATRIX model = XMMatrixRotationY(en.yaw) * XMMatrixTranslation(en.x, gy, en.z);
        if (en.health <= 0 && enemyDeathAnim < 0) {
            // Fallback for installations that only have the original soldier.
            float p = fminf(en.fallTime / enemyFallDuration, 1.0f);
            model = XMMatrixRotationX(-(XM_PIDIV2 - 0.06f) * p * p) * model;
        }
        for (size_t j = 0; j < enemyParts.size(); j++) {
            Mesh& part = enemyParts[j];
            renderer.drawIndexed(enemyVertexBuffers[i][j], part.indexBuffer, part.indexCount,
                                 part.vertexCount, part.textureSRV, model);
        }
    }
}

void Game::render() {
    renderer.beginFrame();
    XMMATRIX proj = camera.getProjectionMatrix();
    // Match the sky sun at (0,240,600). The low angle compresses the 240 m
    // terrain along light-space Y. Leave room above it for the tree crowns.
    const XMVECTOR sun = XMVector3Normalize(XMVectorSet(0, 0.4f, 1, 0));
    const XMVECTOR center = XMVectorSet(0, 7, 0, 1);
    const XMMATRIX lightView = XMMatrixLookAtLH(XMVectorAdd(center, XMVectorScale(sun, 160)),
                                                center, XMVectorSet(0, 1, 0, 0));
    const XMMATRIX lightProj = XMMatrixOrthographicLH(256, 144, 1, 320);
    renderer.updateConstantBuffer(camera.getViewMatrix(), proj, lightView * lightProj, sun);

    if (!staticShadowsReady) {
        renderer.beginShadowPass(Renderer::ShadowLayer::Static);
        drawStaticWorld(true);
        renderer.endShadowPass(Renderer::ShadowLayer::Static);
        staticShadowsReady = true;
    }

    // Skin once so both passes use the same pose, including during falls.
    updateEnemySkinning();
    renderer.beginShadowPass(Renderer::ShadowLayer::Dynamic);
    drawEnemies();
    renderer.endShadowPass(Renderer::ShadowLayer::Dynamic);

    renderer.beginColorPass();
    renderer.clear(0.53f, 0.81f, 0.92f, 1.0f);
    drawStaticWorld(false);
    const XMMATRIX identity = XMMatrixIdentity();
    for (const Mesh& m : skyMeshes)
        renderer.drawIndexed(m.vertexBuffer, m.indexBuffer, m.indexCount, m.vertexCount, m.textureSRV, identity);

    // Grass: only the clumps in view around the camera exist, rebuilt into one
    // dynamic buffer each frame and drawn as a single world-space batch.
    updateGrass();
    if (grassMesh.indexCount > 0) {
        renderer.drawIndexed(grassMesh.vertexBuffer, grassMesh.indexBuffer, grassMesh.indexCount,
                             grassMesh.vertexCount, grassMesh.textureSRV, identity);
    }

    drawEnemies();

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
    renderer.updateWeaponConstantBuffer(recoil * reload * aim, proj);
    for (const Mesh& part : weaponParts) {
        renderer.drawIndexedWeapon(part.vertexBuffer, part.indexBuffer,
                                   part.indexCount, part.vertexCount, part.textureSRV);
    }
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
