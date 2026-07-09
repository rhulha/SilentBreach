// Enemy setup and per-frame CPU skinning: loads the soldier GLB once, uploads
// its textures, sizes it to human height, and re-poses the shared mesh into
// dynamic vertex buffers every frame (all instances draw the same pose).
#include "Game.h"
#include "GameInternal.h"
#include "ModelLoader.h"
#include <cmath>
#include <algorithm>

void Game::createEnemies() {
    if (!loadSkinnedGlb("models\\soldier.glb", enemyModel)) {
        GameLogToFile("createEnemies: failed to load skinned model");
        return;
    }
    enemyAnimIndex = enemyModel.findAnimation("Walk");

    // Bounding box of the *skinned* bind pose (so the fit matches what's drawn
    // each frame regardless of the skeleton's root transform). glTF is
    // right-handed, so Z is flipped into our left-handed world.
    std::vector<GltfMat> globals, jointMats;
    std::vector<XMFLOAT3> pos, nrm;
    poseAnimation(enemyModel, -1, 0.0f, globals);
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    for (const SkinnedMesh& m : enemyModel.meshes) {
        buildJointMatrices(enemyModel, m.skin, globals, jointMats);
        skinMesh(m, jointMats, pos, nrm);
        for (const XMFLOAT3& p : pos) {
            minX = fminf(minX, p.x); maxX = fmaxf(maxX, p.x);
            minY = fminf(minY, p.y); maxY = fmaxf(maxY, p.y);
            minZ = fminf(minZ, -p.z); maxZ = fmaxf(maxZ, -p.z);
        }
    }
    enemyCx = (minX + maxX) * 0.5f;
    enemyCz = (minZ + maxZ) * 0.5f;
    enemyMinY = minY;
    float modelHeight = maxY - minY;
    enemyScale = modelHeight > 0.001f ? 2.2f / modelHeight : 1.0f;

    auto pack = [](float r, float g, float b) {
        auto c = [](float v) { return (uint32_t)std::clamp((int)(v * 255.0f), 0, 255); };
        return c(r) | (c(g) << 8) | (c(b) << 16) | (255u << 24);
    };

    // Upload the decoded base-color textures once; parts share them by index.
    std::vector<D3D12_GPU_DESCRIPTOR_HANDLE> imageSRVs(enemyModel.images.size());
    std::vector<bool> imageValid(enemyModel.images.size(), false);
    for (size_t i = 0; i < enemyModel.images.size(); i++) {
        const GltfImage& im = enemyModel.images[i];
        if (im.pixels.empty()) continue;
        ID3D12Resource* tex = renderer.createTexture(im.pixels.data(), im.width, im.height).Detach();
        imageSRVs[i] = renderer.createTextureSRV(tex);
        imageValid[i] = true;
    }

    // One dynamic vertex buffer per mesh (re-skinned every frame in
    // updateEnemySkinning) plus a static index buffer. Each part samples its
    // material's base-color texture, or a solid base-color fallback.
    for (const SkinnedMesh& sm : enemyModel.meshes) {
        Mesh part;
        part.vertexBuffer = renderer.createDynamicBuffer(sm.vertices.size() * sizeof(Vertex)).Detach();
        part.indexBuffer = renderer.createIndexBuffer(sm.indices.data(), sm.indices.size() * sizeof(uint32_t)).Detach();
        part.vertexCount = (uint32_t)sm.vertices.size();
        part.indexCount = (uint32_t)sm.indices.size();

        if (sm.imageIndex >= 0 && sm.imageIndex < (int)imageValid.size() && imageValid[sm.imageIndex]) {
            part.textureSRV = imageSRVs[sm.imageIndex];
        } else {
            uint32_t solid = pack(sm.color.x, sm.color.y, sm.color.z);
            part.texture = renderer.createTexture(&solid, 1, 1).Detach();
            part.textureSRV = renderer.createTextureSRV(part.texture);
        }
        enemyParts.push_back(part);
    }

    const int enemyCount = 3;
    float half = heightmap.worldSize() * 0.5f;
    for (int e = 0; e < enemyCount; e++) {
        float ex = (hashRand(e * 2 + 501) * 2.0f - 1.0f) * (half - 16.0f);
        float ez = (hashRand(e * 2 + 502) * 2.0f - 1.0f) * (half - 16.0f);
        if (ex * ex + ez * ez < 225.0f) ez += 18.0f; // keep clear of the spawn point
        enemies.push_back({ex, ez, hashRand(e * 3 + 777) * XM_2PI});
    }

    GameLogToFile("createEnemies: placed enemies");
}

// Poses the soldier's skeleton for the current animation time and blends the
// vertices on the CPU into each part's dynamic vertex buffer. All instances
// share this one posed mesh (drawn per placement matrix), so it runs once.
void Game::updateEnemySkinning() {
    if (enemyParts.empty()) return;

    std::vector<GltfMat> globals, jointMats;
    poseAnimation(enemyModel, enemyAnimIndex, enemyAnimTime, globals);

    std::vector<XMFLOAT3> pos, nrm;
    std::vector<Vertex> verts;
    for (size_t mi = 0; mi < enemyModel.meshes.size(); mi++) {
        const SkinnedMesh& sm = enemyModel.meshes[mi];
        buildJointMatrices(enemyModel, sm.skin, globals, jointMats);
        skinMesh(sm, jointMats, pos, nrm);

        verts.resize(pos.size());
        for (size_t i = 0; i < pos.size(); i++) {
            // Center/scale to human height and Z-flip into our left-handed
            // world; UVs pass through to sample the base-color texture (unlit).
            float lx = (pos[i].x - enemyCx) * enemyScale;
            float ly = (pos[i].y - enemyMinY) * enemyScale;
            float lz = (-pos[i].z - enemyCz) * enemyScale;
            verts[i] = {XMFLOAT3(lx, ly, lz), sm.vertices[i].uv,
                        XMFLOAT3(nrm[i].x, nrm[i].y, -nrm[i].z)};
        }
        renderer.updateDynamicBuffer(enemyParts[mi].vertexBuffer, verts.data(), verts.size() * sizeof(Vertex));
    }
}
