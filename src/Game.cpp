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
    GameLogToFile("Game constructor: audio loaded");

    resetEncounter();

    renderer.finishInitialization();
    GameLogToFile("Game constructor: renderer finalized");
}

Game::~Game() {
    std::unordered_set<ID3D12Resource*> resources;
    auto collect = [&](const Mesh& m) {
        if (m.vertexBuffer) resources.insert(m.vertexBuffer);
        if (m.indexBuffer) resources.insert(m.indexBuffer);
        if (m.texture) resources.insert(m.texture);
    };
    for (const auto& m : meshes) collect(m);
    for (const auto& kind : treeKinds) for (const auto& m : kind) collect(m);
    for (const auto& m : enemyParts) collect(m);
    for (const auto& m : weaponParts) collect(m);
    for (const auto& m : hudMeshes) collect(m);
    collect(grassMesh); collect(flashMesh); collect(hudText); collect(hudPanels);
    for (const auto& parts : enemyVertexBuffers) for (auto* buffer : parts) if (buffer) resources.insert(buffer);
    for (auto* texture : enemyTextures) if (texture) resources.insert(texture);
    for (auto* resource : resources) resource->Release();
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
