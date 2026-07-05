#include "Game.h"
#include "TextureGen.h"
#include <fstream>
#include <cmath>
#include <algorithm>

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

static void appendBox(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                      float cx, float baseY, float cz, float halfW, float height) {
    float x0 = cx - halfW, x1 = cx + halfW;
    float y0 = baseY, y1 = baseY + height;
    float z0 = cz - halfW, z1 = cz + halfW;

    XMFLOAT3 c[8] = {
        {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
        {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1},
    };
    int faces[6][4] = {
        {4, 5, 1, 0}, {5, 6, 2, 1}, {6, 7, 3, 2},
        {7, 4, 0, 3}, {7, 6, 5, 4}, {0, 1, 2, 3},
    };
    for (auto& f : faces) {
        uint32_t base = (uint32_t)verts.size();
        verts.push_back({c[f[0]], {0, 0}});
        verts.push_back({c[f[1]], {1, 0}});
        verts.push_back({c[f[2]], {1, 1}});
        verts.push_back({c[f[3]], {0, 1}});
        idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

static void appendCone(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                       float cx, float baseY, float cz, float radius, float height, int segments) {
    XMFLOAT3 apex = {cx, baseY + height, cz};
    for (int s = 0; s < segments; s++) {
        float a0 = (float)s / segments * XM_2PI;
        float a1 = (float)(s + 1) / segments * XM_2PI;
        XMFLOAT3 p0 = {cx + cosf(a0) * radius, baseY, cz + sinf(a0) * radius};
        XMFLOAT3 p1 = {cx + cosf(a1) * radius, baseY, cz + sinf(a1) * radius};

        uint32_t base = (uint32_t)verts.size();
        verts.push_back({apex, {0.5f, 0.0f}});
        verts.push_back({p0, {0.0f, 1.0f}});
        verts.push_back({p1, {1.0f, 1.0f}});
        idx.insert(idx.end(), {base, base + 1, base + 2});
    }
}

Game::Game(Renderer& r) : renderer(r), heightmap(128, 240.0f, 12.0f) {
    GameLogToFile("Game constructor: start");
    camera.setAspectRatio(16.0f / 9.0f);

    createTerrain();
    GameLogToFile("Game constructor: terrain created");
    createTrees();
    GameLogToFile("Game constructor: trees created");
    createSky();
    GameLogToFile("Game constructor: sky created");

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

    camera.move(forward, right, dt);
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

    // Always stand above the heightmap.
    float ground = heightmap.heightAt(px, pz);
    camera.setPosition(XMVectorSet(px, ground + eyeHeight, pz, 1.0f));

    screenCapture.update(dt);
}

void Game::render() {
    renderer.beginFrame();
    renderer.clear(0.53f, 0.81f, 0.92f, 1.0f);

    XMMATRIX view = camera.getViewMatrix();
    XMMATRIX proj = camera.getProjectionMatrix();
    renderer.updateConstantBuffer(view, proj);

    for (Mesh& m : meshes) {
        if (m.vertexBuffer) {
            renderer.drawIndexed(m.vertexBuffer, m.indexBuffer, m.indexCount, m.vertexCount, m.textureSRV);
        }
    }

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

void Game::createTrees() {
    float half = heightmap.worldSize() * 0.5f;

    for (int i = 0; i < 22; i++) {
        float x = (hashRand(i * 2 + 1) * 2.0f - 1.0f) * (half - 12.0f);
        float z = (hashRand(i * 2 + 2) * 2.0f - 1.0f) * (half - 12.0f);
        if (x * x + z * z < 100.0f) continue; // keep the spawn area clear
        trees.push_back({x, z});
    }

    std::vector<Vertex> trunkV, foliageV;
    std::vector<uint32_t> trunkI, foliageI;

    for (const Tree& t : trees) {
        float baseY = heightmap.heightAt(t.x, t.z) - 0.3f;
        float trunkH = 3.0f;
        appendBox(trunkV, trunkI, t.x, baseY, t.z, 0.35f, trunkH);
        appendCone(foliageV, foliageI, t.x, baseY + trunkH - 0.8f, t.z, 2.3f, 3.6f, 10);
        appendCone(foliageV, foliageI, t.x, baseY + trunkH + 1.2f, t.z, 1.5f, 3.0f, 10);
    }

    if (!trunkV.empty()) {
        meshes.push_back(buildMesh(trunkV, trunkI, TextureGen::generateBark(64)));
        meshes.push_back(buildMesh(foliageV, foliageI, TextureGen::generateLeaves(128)));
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

    std::vector<Vertex> verts;
    std::vector<uint32_t> idx;
    XMFLOAT2 uv[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int fi = 0; fi < 5; fi++) {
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
    }

    meshes.push_back(buildMesh(verts, idx, TextureGen::generateSky(512)));
}
