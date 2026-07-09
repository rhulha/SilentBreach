#include "Game.h"
#include "TextureGen.h"
#include "ModelLoader.h"
#include <fstream>
#include <cmath>
#include <algorithm>
#include <string>

inline void GameLogToFile(const char* msg) {
    std::ofstream log("DirectXFPS_game.log", std::ios::app);
    log << msg << std::endl;
    log.flush();
}

static float hashRand(int i) {
    int n = i * 1103515245 + 12345;
    n = (n ^ (n >> 15)) * 668265263;
    n = n ^ (n >> 13);
    return (n & 0x7fffffff) / float(0x7fffffff);
}

// Box with independent half-extents. Each face maps to a fixed row of the
// gunmetal gradient so up-facing faces look lit and down-facing ones shaded.
static void appendBoxExt(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                         float cx, float cy, float cz, float hx, float hy, float hz) {
    float x0 = cx - hx, x1 = cx + hx;
    float y0 = cy - hy, y1 = cy + hy;
    float z0 = cz - hz, z1 = cz + hz;
    XMFLOAT3 c[8] = {
        {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
        {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1},
    };
    struct F { int a, b, c, d; float shade; };
    F faces[6] = {
        {4, 5, 6, 7, 0.10f}, // top
        {3, 2, 1, 0, 0.90f}, // bottom
        {7, 6, 2, 3, 0.42f}, // +z
        {5, 4, 0, 1, 0.60f}, // -z
        {6, 5, 1, 2, 0.46f}, // +x
        {4, 7, 3, 0, 0.56f}, // -x
    };
    for (auto& f : faces) {
        int ci[4] = {f.a, f.b, f.c, f.d};
        uint32_t base = (uint32_t)verts.size();
        for (int k = 0; k < 4; k++) verts.push_back({c[ci[k]], XMFLOAT2(0.5f, f.shade)});
        idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

static void appendFlashQuad(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                            float cx, float cy, float cz, float angle, float len, float wid) {
    float dx = cosf(angle), dy = sinf(angle);
    float px = -dy, py = dx;
    auto v = [&](float s, float t) {
        return XMFLOAT3(cx + dx * len * s + px * wid * t, cy + dy * len * s + py * wid * t, cz);
    };
    uint32_t base = (uint32_t)verts.size();
    verts.push_back({v(1, 1), XMFLOAT2(1, 1)});
    verts.push_back({v(1, -1), XMFLOAT2(1, 0)});
    verts.push_back({v(-1, -1), XMFLOAT2(0, 0)});
    verts.push_back({v(-1, 1), XMFLOAT2(0, 1)});
    idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

// Rectangle in clip space. cx/cy/half sizes are given in height-normalized
// units (so shapes stay square); x is divided by the aspect ratio.
static void appendRect(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                       float cx, float cy, float hx, float hy, float z, float aspect) {
    float x0 = (cx - hx) / aspect, x1 = (cx + hx) / aspect;
    float y0 = cy - hy, y1 = cy + hy;
    uint32_t base = (uint32_t)verts.size();
    verts.push_back({XMFLOAT3(x0, y0, z), XMFLOAT2(0, 0)});
    verts.push_back({XMFLOAT3(x1, y0, z), XMFLOAT2(1, 0)});
    verts.push_back({XMFLOAT3(x1, y1, z), XMFLOAT2(1, 1)});
    verts.push_back({XMFLOAT3(x0, y1, z), XMFLOAT2(0, 1)});
    idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

static void appendCrosshair(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                            float halfThick, float len, float gap, float z, float aspect) {
    float arm = gap + len * 0.5f;
    appendRect(verts, idx, 0, arm, halfThick, len * 0.5f, z, aspect);  // top
    appendRect(verts, idx, 0, -arm, halfThick, len * 0.5f, z, aspect); // bottom
    appendRect(verts, idx, -arm, 0, len * 0.5f, halfThick, z, aspect); // left
    appendRect(verts, idx, arm, 0, len * 0.5f, halfThick, z, aspect);  // right
}

// A single font glyph as a clip-space quad sampling cell g of the 11-glyph atlas.
static void appendGlyphQuad(std::vector<Vertex>& v, std::vector<uint32_t>& idx,
                            float x, float yBottom, float wx, float wy, int g) {
    const int glyphs = 11;
    float u0 = (float)g / glyphs, u1 = (float)(g + 1) / glyphs;
    float x1 = x + wx, y1 = yBottom + wy, z = 0.002f;
    uint32_t base = (uint32_t)v.size();
    v.push_back({XMFLOAT3(x, y1, z), XMFLOAT2(u0, 0)});
    v.push_back({XMFLOAT3(x1, y1, z), XMFLOAT2(u1, 0)});
    v.push_back({XMFLOAT3(x1, yBottom, z), XMFLOAT2(u1, 1)});
    v.push_back({XMFLOAT3(x, yBottom, z), XMFLOAT2(u0, 1)});
    idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

static void emitText(std::vector<Vertex>& v, std::vector<uint32_t>& idx,
                     const std::string& s, float x, float yBottom, float wx, float wy) {
    for (char c : s) {
        int g = (c == '/') ? 10 : (c - '0');
        appendGlyphQuad(v, idx, x, yBottom, wx, wy, g);
        x += wx;
    }
}

Game::Game(Renderer& r) : renderer(r), heightmap(128, 240.0f, 12.0f) {
    GameLogToFile("Game constructor: start");
    camera.setAspectRatio(16.0f / 9.0f);

    createTerrain();
    GameLogToFile("Game constructor: terrain created");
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

    // Enemies turn to face the player and walk toward them, stopping just short.
    for (Enemy& en : enemies) {
        float dx = px - en.x;
        float dz = pz - en.z;
        float dist = sqrtf(dx * dx + dz * dz);
        if (dist > 1e-4f) {
            en.yaw = atan2f(dx, dz); // model forward (+Z at yaw 0) points at the player
            if (dist > enemyStopDistance) {
                float step = enemySpeed * dt;
                en.x += dx / dist * step;
                en.z += dz / dist * step;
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
        } else if (reserveAmmo > 0) {
            reloadTime = reloadDuration; // auto-reload on an empty magazine
        }
    }
    fireCooldown -= dt;
    recoilTime -= dt;
    if (recoilTime < 0.0f) recoilTime = 0.0f;
    flashTime -= dt;
    if (flashTime < 0.0f) flashTime = 0.0f;

    enemyAnimTime += dt;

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

    // Instanced trees: each instance redraws its kind's shared base meshes
    // (branches + leaf cards) with its placement matrix.
    for (size_t i = 0; i < treeInstances.size(); i++) {
        XMMATRIX model = XMLoadFloat4x4(&treeInstances[i]);
        for (Mesh& part : treeKinds[treeKindIndex[i]]) {
            renderer.drawIndexed(part.vertexBuffer, part.indexBuffer, part.indexCount,
                                 part.vertexCount, part.textureSRV, model);
        }
    }

    // Instanced enemies: shared skinned meshes, re-posed once then drawn per
    // placement matrix built from each enemy's current position/facing.
    updateEnemySkinning();
    for (size_t i = 0; i < enemies.size(); i++) {
        float gy = heightmap.heightAt(enemies[i].x, enemies[i].z);
        XMMATRIX model = XMMatrixRotationY(enemies[i].yaw) *
                         XMMatrixTranslation(enemies[i].x, gy, enemies[i].z);
        for (Mesh& part : enemyParts) {
            renderer.drawIndexed(part.vertexBuffer, part.indexBuffer, part.indexCount,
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

Mesh Game::buildMesh(const std::vector<Vertex>& verts,
                     const std::vector<uint32_t>& indices,
                     Texture texture) {
    Mesh mesh;
    mesh.vertexBuffer = renderer.createVertexBuffer(verts.data(), verts.size() * sizeof(Vertex)).Detach();
    mesh.indexBuffer = renderer.createIndexBuffer(indices.data(), indices.size() * sizeof(uint32_t)).Detach();
    mesh.vertexCount = (uint32_t)verts.size();
    mesh.indexCount = (uint32_t)indices.size();
    mesh.texture = renderer.createTexture(texture.data.data(), texture.width, texture.height).Detach();
    mesh.textureSRV = renderer.createTextureSRV(mesh.texture);
    return mesh;
}

void Game::createTerrain() {
    int cells = heightmap.cells();
    float world = heightmap.worldSize();
    float half = world * 0.5f;
    int stride = cells + 1;

    std::vector<Vertex> verts;
    verts.reserve((size_t)stride * stride);
    for (int iz = 0; iz <= cells; iz++) {
        for (int ix = 0; ix <= cells; ix++) {
            float x = -half + (float)ix / cells * world;
            float z = -half + (float)iz / cells * world;
            float y = heightmap.at(ix, iz);
            verts.push_back({XMFLOAT3(x, y, z), XMFLOAT2(x * 0.15f, z * 0.15f)});
        }
    }

    std::vector<uint32_t> idx;
    idx.reserve((size_t)cells * cells * 6);
    for (int iz = 0; iz < cells; iz++) {
        for (int ix = 0; ix < cells; ix++) {
            uint32_t a = iz * stride + ix;
            uint32_t b = a + 1;
            uint32_t c = a + stride;
            uint32_t d = c + 1;
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    }

    meshes.push_back(buildMesh(verts, idx, TextureGen::generateGrass(128)));
}

// Box-average an RGBA image down until neither side exceeds maxDim. The tree
// albedos ship at 1-2K but createTexture uploads a single mip, so distant
// minification would alias and thrash the texture cache at full size.
static void downsampleToMax(std::vector<uint32_t>& px, int& w, int& h, int maxDim) {
    while ((w > maxDim || h > maxDim) && w >= 2 && h >= 2) {
        int nw = w / 2, nh = h / 2;
        std::vector<uint32_t> out((size_t)nw * nh);
        for (int y = 0; y < nh; y++) {
            for (int x = 0; x < nw; x++) {
                uint32_t sum[4] = {0, 0, 0, 0};
                for (int sy = 0; sy < 2; sy++) {
                    for (int sx = 0; sx < 2; sx++) {
                        uint32_t p = px[(size_t)(y * 2 + sy) * w + (x * 2 + sx)];
                        for (int c = 0; c < 4; c++) sum[c] += (p >> (c * 8)) & 0xFF;
                    }
                }
                out[(size_t)y * nw + x] = (sum[0] / 4) | (sum[1] / 4 << 8) | (sum[2] / 4 << 16) | (sum[3] / 4 << 24);
            }
        }
        px = std::move(out);
        w = nw;
        h = nh;
    }
}

void Game::createTrees() {
    float half = heightmap.worldSize() * 0.5f;

    // SeedThree-exported trees (models/tree_*.glb): baked merged meshes in
    // meters, trunk base at the local origin, bark + alpha-keyed leaf-card
    // textures embedded. Unskinned, so each mesh is placed by its node's
    // global transform, Z-flipped into our left-handed world, and normalized
    // to a common height; instances then reuse the parts via model matrices.
    const char* files[] = {"models\\tree_oak.glb", "models\\tree_maple.glb", "models\\tree_pine.glb"};
    for (const char* file : files) {
        SkinnedModel model;
        if (!loadSkinnedGlb(file, model)) {
            GameLogToFile((std::string("createTrees: failed to load ") + file).c_str());
            continue;
        }

        std::vector<GltfMat> globals;
        poseAnimation(model, -1, 0.0f, globals);

        // World-space (glTF) vertices per mesh, plus the model's overall height.
        std::vector<std::vector<Vertex>> partVerts(model.meshes.size());
        float maxY = 0.0f;
        for (size_t mi = 0; mi < model.meshes.size(); mi++) {
            const SkinnedMesh& sm = model.meshes[mi];
            const GltfMat& g = globals[sm.node];
            partVerts[mi].resize(sm.vertices.size());
            for (size_t i = 0; i < sm.vertices.size(); i++) {
                const XMFLOAT3& p = sm.vertices[i].position;
                float wx = g[0] * p.x + g[4] * p.y + g[8] * p.z + g[12];
                float wy = g[1] * p.x + g[5] * p.y + g[9] * p.z + g[13];
                float wz = g[2] * p.x + g[6] * p.y + g[10] * p.z + g[14];
                partVerts[mi][i] = {XMFLOAT3(wx, wy, -wz), sm.vertices[i].uv};
                maxY = fmaxf(maxY, wy);
            }
        }
        float norm = maxY > 0.001f ? 11.0f / maxY : 1.0f; // all species ~11m before instance scaling
        for (std::vector<Vertex>& verts : partVerts) {
            for (Vertex& v : verts) {
                v.position.x *= norm;
                v.position.y *= norm;
                v.position.z *= norm;
            }
        }

        // Upload the embedded textures once; parts share them by index.
        std::vector<D3D12_GPU_DESCRIPTOR_HANDLE> imageSRVs(model.images.size());
        std::vector<bool> imageValid(model.images.size(), false);
        for (size_t i = 0; i < model.images.size(); i++) {
            GltfImage& im = model.images[i];
            if (im.pixels.empty()) continue;
            downsampleToMax(im.pixels, im.width, im.height, 512);
            ID3D12Resource* tex = renderer.createTexture(im.pixels.data(), im.width, im.height).Detach();
            imageSRVs[i] = renderer.createTextureSRV(tex);
            imageValid[i] = true;
        }

        std::vector<Mesh> parts;
        for (size_t mi = 0; mi < model.meshes.size(); mi++) {
            const SkinnedMesh& sm = model.meshes[mi];
            Mesh part;
            part.vertexBuffer = renderer.createVertexBuffer(partVerts[mi].data(), partVerts[mi].size() * sizeof(Vertex)).Detach();
            part.indexBuffer = renderer.createIndexBuffer(sm.indices.data(), sm.indices.size() * sizeof(uint32_t)).Detach();
            part.vertexCount = (uint32_t)partVerts[mi].size();
            part.indexCount = (uint32_t)sm.indices.size();
            if (sm.imageIndex >= 0 && sm.imageIndex < (int)imageValid.size() && imageValid[sm.imageIndex]) {
                part.textureSRV = imageSRVs[sm.imageIndex];
            } else {
                uint32_t solid = 0xFF3A6B4Fu; // ABGR mid-green fallback
                part.texture = renderer.createTexture(&solid, 1, 1).Detach();
                part.textureSRV = renderer.createTextureSRV(part.texture);
            }
            parts.push_back(part);
        }
        treeKinds.push_back(std::move(parts));
        GameLogToFile((std::string("createTrees: loaded ") + file).c_str());
    }
    if (treeKinds.empty()) {
        GameLogToFile("createTrees: no tree models loaded, level has no trees");
        return;
    }

    for (int i = 0; i < 390; i++) {
        float x = (hashRand(i * 2 + 1) * 2.0f - 1.0f) * (half - 12.0f);
        float z = (hashRand(i * 2 + 2) * 2.0f - 1.0f) * (half - 12.0f);
        if (x * x + z * z < 100.0f) continue; // keep the spawn area clear
        trees.push_back({x, z});

        float groundY = heightmap.heightAt(x, z) - 0.3f;
        float s = 0.75f + hashRand(i * 5 + 9) * 0.5f; // ~8-14m trees after the 11m normalization
        float yaw = hashRand(i * 7 + 3) * XM_2PI;
        XMMATRIX m = XMMatrixScaling(s, s, s) * XMMatrixRotationY(yaw) * XMMatrixTranslation(x, groundY, z);
        XMFLOAT4X4 f;
        XMStoreFloat4x4(&f, m);
        treeInstances.push_back(f);
        treeKindIndex.push_back((int)(hashRand(i * 11 + 4) * (float)treeKinds.size()) % (int)treeKinds.size());
    }
}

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
            verts[i] = {XMFLOAT3(lx, ly, lz), sm.vertices[i].uv};
        }
        renderer.updateDynamicBuffer(enemyParts[mi].vertexBuffer, verts.data(), verts.size() * sizeof(Vertex));
    }
}

void Game::createSky() {
    const float S = 600.0f;

    XMFLOAT3 corners[8] = {
        {-S, -S, -S}, {S, -S, -S}, {S, -S, S}, {-S, -S, S},
        {-S, S, -S}, {S, S, -S}, {S, S, S}, {-S, S, S},
    };

    // Each side/top face: 4 corner indices with UVs oriented so the gradient's
    // top (v=0) sits at the sky's top.
    struct Face { int a, b, c, d; };
    Face faces[5] = {
        {7, 6, 2, 3}, // north (+z)
        {5, 4, 0, 1}, // south (-z)
        {6, 5, 1, 2}, // east  (+x)
        {4, 7, 3, 0}, // west  (-x)
        {4, 5, 6, 7}, // top   (+y)
    };

    XMFLOAT2 uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    auto buildFace = [&](int fi, std::vector<Vertex>& verts, std::vector<uint32_t>& idx) {
        Face f = faces[fi];
        bool top = (fi == 4);
        int ci[4] = {f.a, f.b, f.c, f.d};
        uint32_t base = (uint32_t)verts.size();
        for (int k = 0; k < 4; k++) {
            // The top face samples the clear zenith so it matches the tops of
            // the side faces (v=0) without a visible seam.
            XMFLOAT2 texUv = top ? XMFLOAT2(0.5f, 0.02f) : uv[k];
            verts.push_back({corners[ci[k]], texUv});
        }
        idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };

    // The +z face carries the sun; the remaining faces use a plain sky so the
    // sun appears exactly once in the world.
    std::vector<Vertex> sunV;
    std::vector<uint32_t> sunI;
    buildFace(0, sunV, sunI);
    meshes.push_back(buildMesh(sunV, sunI, TextureGen::generateSky(512, true)));

    std::vector<Vertex> skyV;
    std::vector<uint32_t> skyI;
    for (int fi = 1; fi < 5; fi++) buildFace(fi, skyV, skyI);
    meshes.push_back(buildMesh(skyV, skyI, TextureGen::generateSky(512, false)));
}

void Game::createWeapon() {
    // Built in view space: camera at the origin looking down +z, +x right, +y up.
    std::vector<Vertex> v;
    std::vector<uint32_t> idx;
    appendBoxExt(v, idx, 0.32f, -0.34f, 0.85f, 0.07f, 0.08f, 0.20f); // receiver
    appendBoxExt(v, idx, 0.32f, -0.30f, 1.15f, 0.03f, 0.035f, 0.22f); // barrel
    appendBoxExt(v, idx, 0.32f, -0.48f, 0.74f, 0.05f, 0.10f, 0.06f); // grip
    weaponMesh = buildMesh(v, idx, TextureGen::generateGunmetal(64));

    // Muzzle-flash star at the barrel tip, three crossed quads.
    std::vector<Vertex> fv;
    std::vector<uint32_t> fi;
    float mx = 0.32f, my = -0.30f, mz = 1.40f;
    for (int i = 0; i < 3; i++) {
        appendFlashQuad(fv, fi, mx, my, mz + i * 0.002f, i * (XM_PI / 3.0f), 0.13f, 0.04f);
    }
    flashMesh = buildMesh(fv, fi, TextureGen::generateMuzzleFlash(64));
}

void Game::createHud() {
    const float aspect = 16.0f / 9.0f;
    const float halfThick = 0.004f, len = 0.05f, gap = 0.016f;

    // Dark outline first (slightly larger, drawn just behind), then the white
    // crosshair on top so it reads on any background. Smaller z draws in front.
    std::vector<Vertex> ov;
    std::vector<uint32_t> oi;
    appendCrosshair(ov, oi, halfThick + 0.0025f, len + 0.005f, gap, 0.001f, aspect);
    hudMeshes.push_back(buildMesh(ov, oi, TextureGen::generateSolid(4, 0xFF000000)));

    std::vector<Vertex> cv;
    std::vector<uint32_t> ci;
    appendCrosshair(cv, ci, halfThick, len, gap, 0.0f, aspect);
    hudMeshes.push_back(buildMesh(cv, ci, TextureGen::generateSolid(4, 0xFFFFFFFF)));

    // Font atlas + per-frame dynamic buffers for the numeric readouts.
    Texture font = TextureGen::generateFontAtlas();
    hudText.texture = renderer.createTexture(font.data.data(), font.width, font.height).Detach();
    hudText.textureSRV = renderer.createTextureSRV(hudText.texture);
    hudText.vertexBuffer = renderer.createDynamicBuffer(kHudMaxQuads * 4 * sizeof(Vertex)).Detach();
    hudText.indexBuffer = renderer.createDynamicBuffer(kHudMaxQuads * 6 * sizeof(uint32_t)).Detach();
}

void Game::drawHudText() {
    const float wy = 0.10f, wx = 0.039f;

    std::vector<Vertex> v;
    std::vector<uint32_t> idx;

    emitText(v, idx, std::to_string(health), -0.95f, -0.93f, wx, wy);

    std::string ammo = std::to_string(magAmmo) + "/" + std::to_string(reserveAmmo);
    float ammoWidth = ammo.size() * wx;
    emitText(v, idx, ammo, 0.95f - ammoWidth, -0.93f, wx, wy);

    renderer.updateDynamicBuffer(hudText.vertexBuffer, v.data(), v.size() * sizeof(Vertex));
    renderer.updateDynamicBuffer(hudText.indexBuffer, idx.data(), idx.size() * sizeof(uint32_t));
    hudText.vertexCount = (uint32_t)v.size();
    hudText.indexCount = (uint32_t)idx.size();

    renderer.drawIndexedHud(hudText.vertexBuffer, hudText.indexBuffer,
                            hudText.indexCount, hudText.vertexCount, hudText.textureSRV);
}
