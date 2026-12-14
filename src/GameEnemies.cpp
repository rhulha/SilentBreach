// Enemy setup and per-frame CPU skinning: loads the soldier GLB once, uploads
// its textures, sizes it to human height, and re-poses the shared mesh into
// dynamic vertex buffers every frame (each guard has an independent pose).
#include "Game.h"
#include "GameInternal.h"
#include "ModelLoader.h"
#include <cmath>
#include <algorithm>

void Game::createEnemies() {
    if (!loadSkinnedGlb("models\\soldier_animated.glb", enemyModel)) {
        enemyModel = SkinnedModel{};
        if (!loadSkinnedGlb("models\\soldier.glb", enemyModel)) {
            GameLogToFile("createEnemies: failed to load skinned model");
            return;
        }
    }
    if (!appendAnimationClips("models\\guard_motion.glb", enemyModel))
        GameLogToFile("Guard motion library unavailable, using built-in clips");
    runClip = enemyModel.findAnimation("Run");
    sneakClip = enemyModel.findAnimation("Sneak");
    crawlClip = enemyModel.findAnimation("Crawl");
    aimClip = enemyModel.findAnimation("CrouchAim");
    fireClip = enemyModel.findAnimation("CrouchFire");
    proneRestClip = enemyModel.findAnimation("ProneRest");
    const int braceClip = enemyModel.findAnimation("Brace");
    if (braceClip >= 0) sampleAnimation(enemyModel, braceClip, 0, bracePose);
    headNode = enemyModel.findNode("mixamorig:Head");
    chestNode = enemyModel.findNode("mixamorig:Spine2");
    hipNode = enemyModel.findNode("mixamorig:Hips");
    handNode = enemyModel.findNode("mixamorig:RightHand");
    legNodes = {enemyModel.findNode("mixamorig:LeftLeg"), enemyModel.findNode("mixamorig:LeftFoot"),
                enemyModel.findNode("mixamorig:RightLeg"), enemyModel.findNode("mixamorig:RightFoot")};
    if (headNode < 0 || chestNode < 0 || hipNode < 0 || handNode < 0 ||
        std::any_of(legNodes.begin(),legNodes.end(),[](int n){ return n < 0; }))
        sneakClip = crawlClip = aimClip = fireClip = proneRestClip = -1;
    enemyWalkAnim = enemyModel.findAnimation("Walk");
    enemyIdleAnim = enemyModel.findAnimation("Idle");
    enemyDeathAnim = enemyModel.findAnimation("Death");
    if (enemyDeathAnim >= 0) enemyFallDuration = enemyModel.animations[enemyDeathAnim].duration;
    GameLogToFile(enemyDeathAnim >= 0 ? "createEnemies: Blender Death animation loaded" :
                                      "createEnemies: Death clip missing, using fallback");

    // Use the upright TPose clip: re-exported armatures can have a rotated
    // bind pose, which must not change the soldier's gameplay height. glTF is
    // right-handed, so Z is flipped into our left-handed world.
    std::vector<GltfMat> globals, jointMats;
    std::vector<XMFLOAT3> pos, nrm;
    poseAnimation(enemyModel, enemyModel.findAnimation("TPose"), 0.0f, globals);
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

    // Animated instances share one material and index buffer per part.
    ModelTextures textures(renderer, enemyModel);
    for (const SkinnedMesh& sm : enemyModel.meshes) {
        Mesh part;
        part.indexBuffer = renderer.createIndexBuffer(sm.indices.data(), sm.indices.size() * sizeof(uint32_t));
        part.vertexCount = (uint32_t)sm.vertices.size();
        part.indexCount = (uint32_t)sm.indices.size();

        part.material = textures.load(sm);
        enemyParts.push_back(std::move(part));
    }

    enemies.reserve(initialGuards+reliefGuards);
    for (int e = 0; e < initialGuards+reliefGuards; e++) {

        std::vector<ComPtr<ID3D12Resource>> vbs;
        for (const SkinnedMesh& sm : enemyModel.meshes)
            vbs.push_back(renderer.createDynamicBuffer(sm.vertices.size() * sizeof(Vertex)));
        enemyVertexBuffers.push_back(std::move(vbs));
    }
    resetEnemies();
    GameLogToFile("createEnemies: placed enemies");
}

void Game::updateEnemyDeaths(float dt) {
    for (Enemy& enemy : enemies) {
        if (enemy.health > 0) continue;
        enemy.fallTime = fminf(enemyFallDuration, enemy.fallTime + fmaxf(0.0f, dt));
        if (enemyDeathAnim >= 0) enemy.animTime = enemy.fallTime;
    }
}

namespace {
float smoothTransition(float elapsed, float duration) {
    const float t = duration > 0 ? std::clamp(elapsed / duration, 0.f, 1.f) : 1.f;
    return t*t*(3-2*t);
}
}

void Game::sampleGuardMotion(const Enemy& guard, std::vector<GltfLocalPose>& pose) const {
    sampleAnimation(enemyModel, guard.animIndex, guard.animTime, pose, guard.animIndex != fireClip);
    if (!guard.transitionPose.empty()) {
        const float t = smoothTransition(guard.blendTime, guard.blendDuration);
        blendAnimationPose(guard.transitionPose, pose, t);
        // Keep hands and knees under the body as it lowers or rises.
        if (guard.braceTransition) blendAnimationPose(bracePose, pose, (2*t-1)*(2*t-1));
    }
}

void Game::advanceGuardMotion(Enemy& guard, int clip, float dt, float distance) {
    if (clip < 0) clip = distance > 0 ? enemyWalkAnim : enemyIdleAnim;
    if (clip != guard.animIndex) {
        // Snapshot the blended pose, including when a second transition interrupts the first.
        std::vector<GltfLocalPose> source;
        sampleGuardMotion(guard, source);
        guard.transitionPose = std::move(source);
        guard.startLowWeight = guard.lowWeight;
        guard.blendTime = 0;
        auto prone = [&](int id) { return id >= 0 && (id == crawlClip || id == proneRestClip); };
        guard.braceTransition = prone(clip) != prone(guard.animIndex);
        guard.blendDuration = guard.braceTransition ? 0.82f :
                              clip == fireClip ? 0.055f : clip == aimClip ? 0.32f : 0.22f;
        guard.animIndex = clip;
        guard.animTime = 0;
    }
    guard.blendTime += dt;
    if (guard.blendTime >= guard.blendDuration) guard.transitionPose.clear();
    // Distance-driven cycles pause against obstacles. The stride is a full
    // left/right cycle in world metres, independent of the authored frame rate.
    const float stride = clip == crawlClip ? 0.78f : clip == sneakClip ? 1.12f :
                         clip == runClip ? 2.15f : clip == enemyWalkAnim ? 1.70f : 0;
    if (stride > 0 && clip >= 0)
        guard.animTime += distance * enemyModel.animations[clip].duration / stride;
    else guard.animTime += dt;

    const bool low = clip >= 0 && (clip == sneakClip || clip == crawlClip || clip == proneRestClip || clip == aimClip || clip == fireClip);
    float t = smoothTransition(guard.blendTime, guard.blendDuration);
    guard.lowWeight = guard.startLowWeight*(1-t) + (low ? t : 0);
    if (!guard.lowWeight) {
        guard.head = {0,1.98f,0};
        return;
    }

    // Sample the joints in simulation time so hit tests also work at low render rates.
    std::vector<GltfMat> globals;
    poseEnemy(guard, globals);
    auto joint = [&](int node) {
        const auto& g = globals[node];
        return XMFLOAT3{(g[12]-enemyCx)*enemyScale, (g[13]-enemyMinY)*enemyScale,
                        (-g[14]-enemyCz)*enemyScale};
    };
    guard.head = joint(headNode);
    guard.head.y += 0.115f;
    guard.chest = joint(chestNode);
    guard.hips = joint(hipNode);
    guard.hand = joint(handNode);
    for (size_t i=0; i<legNodes.size(); ++i) guard.legs[i] = joint(legNodes[i]);
}

void Game::poseEnemy(const Enemy& enemy, std::vector<GltfMat>& globals) const {
    std::vector<GltfLocalPose> pose;
    if (enemy.health > 0 || (enemyDeathAnim < 0 && !enemy.proneDeath)) {
        sampleGuardMotion(enemy, pose);
    } else {
        sampleAnimation(enemyModel, enemy.animIndex, enemy.deathStart + enemy.fallTime, pose, false);
        blendAnimationPose(enemy.deathSourcePose, pose, smoothTransition(enemy.fallTime,
                           enemy.deathStart > 0 ? 0.38f : enemyDeathBlendDuration));
    }
    buildPoseGlobals(enemyModel, pose, globals);
}

// Each guard owns its pose buffer. Upload the final corpse pose at least once,
// even if rendering skipped the entire fall, then leave that buffer untouched.
void Game::updateEnemySkinning() {
    if (enemyVertexBuffers.empty()) return;

    std::vector<GltfMat> globals, jointMats;
    std::vector<XMFLOAT3> pos, nrm;
    std::vector<Vertex> verts;
    for (size_t e = 0; e < enemies.size(); e++) {
        Enemy& en = enemies[e];
        if (en.health <= 0 && en.deathPoseUploaded) continue;
        poseEnemy(en, globals);
        en.groundOffset = 0.0f;
        float ground = guardFloor(en);
        float cy = cosf(en.yaw), sy = sinf(en.yaw);

        for (size_t mi = 0; mi < enemyModel.meshes.size(); mi++) {
            const SkinnedMesh& sm = enemyModel.meshes[mi];
            buildJointMatrices(enemyModel, sm.skin, globals, jointMats);
            skinMesh(sm, jointMats, pos, nrm);

            verts.resize(pos.size());
            for (size_t i = 0; i < pos.size(); i++) {
                // Center/scale to human height and Z-flip into our left-handed
                // world; UVs pass through to sample the base-color texture.
                float lx = (pos[i].x - enemyCx) * enemyScale;
                float ly = (pos[i].y - enemyMinY) * enemyScale;
                float lz = (-pos[i].z - enemyCz) * enemyScale;
                verts[i] = {XMFLOAT3(lx, ly, lz), sm.vertices[i].uv,
                            XMFLOAT3(nrm[i].x, nrm[i].y, -nrm[i].z)};
                if (en.lowWeight > 0 || (en.health <= 0 && enemyDeathAnim >= 0)) {
                    // Support the animated body on uneven terrain. The offset
                    // is applied once by its world matrix, across every part.
                    float wx = en.x + lx * cy + lz * sy;
                    float wz = en.z - lx * sy + lz * cy;
                    en.groundOffset = fmaxf(en.groundOffset,
                        (en.lookout ? ground : heightmap.heightAt(wx, wz)) - ground - ly);
                }
            }
            renderer.updateDynamicBuffer(enemyVertexBuffers[e][mi].Get(), verts.data(), verts.size() * sizeof(Vertex));
        }
        if (en.health <= 0 && en.fallTime >= enemyFallDuration) {
            en.deathPoseUploaded = true;
            en.deathSourcePose.clear();
        }
    }
}
