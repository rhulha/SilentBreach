// Static scene construction: terrain, trees, sky, and the first-person weapon.
// Everything here runs once from the Game constructor, recording GPU uploads
// onto the renderer's open command list (executed by finishInitialization).
#include "Game.h"
#include "GameInternal.h"
#include "TextureGen.h"
#include "ModelLoader.h"
#include <cmath>
#include <string>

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
    float terrainSize = heightmap.worldSize();
    float half = terrainSize * 0.5f;
    int stride = cells + 1;

    // Height sample clamped to the grid edge, for central-difference normals.
    auto h = [&](int ix, int iz) {
        ix = ix < 0 ? 0 : (ix > cells ? cells : ix);
        iz = iz < 0 ? 0 : (iz > cells ? cells : iz);
        return heightmap.at(ix, iz);
    };
    float step = terrainSize / cells;

    std::vector<Vertex> verts;
    verts.reserve((size_t)stride * stride);
    for (int iz = 0; iz <= cells; iz++) {
        for (int ix = 0; ix <= cells; ix++) {
            float x = -half + (float)ix / cells * terrainSize;
            float z = -half + (float)iz / cells * terrainSize;
            float y = heightmap.at(ix, iz);
            float nx = h(ix - 1, iz) - h(ix + 1, iz);
            float nz = h(ix, iz - 1) - h(ix, iz + 1);
            float ny = 2.0f * step;
            float len = sqrtf(nx * nx + ny * ny + nz * nz);
            verts.push_back({XMFLOAT3(x, y, z), XMFLOAT2(x * 0.15f, z * 0.15f),
                             XMFLOAT3(nx / len, ny / len, nz / len)});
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

// Deterministic random per placement-grid cell, so a clump keeps the same
// position, size and yaw no matter where the player is standing when it gets
// regenerated — without this the whole field would swim as the camera moves.
static float cellRand(int ix, int iz, int salt) {
    int n = ix * 374761393 + iz * 668265263 + salt * 1442695041;
    n = (n ^ (n >> 13)) * 1274126177;
    n = n ^ (n >> 16);
    return (n & 0x7fffffff) / float(0x7fffffff);
}

// Index buffer and texture for the maximum clump count; the vertex buffer is
// dynamic and refilled by updateGrass each frame.
void Game::createGrass() {
    std::vector<uint32_t> idx;
    idx.reserve((size_t)kGrassMaxClumps * 12);
    for (int c = 0; c < kGrassMaxClumps; c++) {
        for (int q = 0; q < 2; q++) {
            uint32_t b = (uint32_t)c * 8 + q * 4;
            idx.insert(idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
        }
    }
    grassMesh.indexBuffer = renderer.createIndexBuffer(idx.data(), idx.size() * sizeof(uint32_t)).Detach();
    grassMesh.vertexBuffer = renderer.createDynamicBuffer((size_t)kGrassMaxClumps * 8 * sizeof(Vertex)).Detach();

    Texture tex = TextureGen::generateGrassBlade(128);
    grassMesh.texture = renderer.createTexture(tex.data.data(), tex.width, tex.height).Detach();
    grassMesh.textureSRV = renderer.createTextureSRV(grassMesh.texture);
    grassVerts.reserve((size_t)kGrassMaxClumps * 8);
}

// Rebuilds the grass field around the camera. Two things keep the cost bounded
// without a visible boundary:
//   * only clumps inside the camera's side/top/bottom frustum planes are
//     emitted. Because this is re-evaluated against the *current* camera every
//     frame, geometry never pops: whatever turns into view was regenerated the
//     same frame it became visible, and the discarded clumps were off screen.
//   * clumps shrink smoothly to zero between grassFadeStart and grassMaxDist.
//     The engine's PSO has no alpha blending, so this scale-out stands in for
//     an alpha fade — the far blades sink into the terrain instead of the whole
//     field ending on a hard circle.
void Game::updateGrass() {
    grassVerts.clear();
    grassMesh.indexCount = 0;
    grassMesh.vertexCount = 0;

    XMVECTOR camPos = camera.getPosition();
    float camX = XMVectorGetX(camPos);
    float camZ = XMVectorGetZ(camPos);

    // Side/top/bottom planes pulled out of view*projection (row-vector
    // convention: clip.x = p·col0, clip.w = p·col3), normalized so the plane
    // test is in meters and a margin can cover the clump's own extent.
    XMFLOAT4X4 vp;
    XMStoreFloat4x4(&vp, camera.getViewMatrix() * camera.getProjectionMatrix());
    float planes[4][4] = {
        {vp._14 + vp._11, vp._24 + vp._21, vp._34 + vp._31, vp._44 + vp._41}, // left
        {vp._14 - vp._11, vp._24 - vp._21, vp._34 - vp._31, vp._44 - vp._41}, // right
        {vp._14 + vp._12, vp._24 + vp._22, vp._34 + vp._32, vp._44 + vp._42}, // bottom
        {vp._14 - vp._12, vp._24 - vp._22, vp._34 - vp._32, vp._44 - vp._42}, // top
    };
    for (float* p : planes) {
        float len = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        if (len > 1e-6f) for (int k = 0; k < 4; k++) p[k] /= len;
    }
    const float cullMargin = 0.8f; // clump half-extent, so nothing clips at the screen edge

    float limit = heightmap.worldSize() * 0.5f - 1.0f;
    int i0 = (int)floorf((camX - grassMaxDist) / grassSpacing);
    int i1 = (int)floorf((camX + grassMaxDist) / grassSpacing);
    int j0 = (int)floorf((camZ - grassMaxDist) / grassSpacing);
    int j1 = (int)floorf((camZ + grassMaxDist) / grassSpacing);
    const XMFLOAT3 up(0.0f, 1.0f, 0.0f); // lit like the terrain it grows out of

    for (int j = j0; j <= j1 && (int)grassVerts.size() < kGrassMaxClumps * 8; j++) {
        for (int i = i0; i <= i1 && (int)grassVerts.size() < kGrassMaxClumps * 8; i++) {
            float x = ((float)i + cellRand(i, j, 0)) * grassSpacing;
            float z = ((float)j + cellRand(i, j, 1)) * grassSpacing;
            if (fabsf(x) > limit || fabsf(z) > limit) continue;
            if (fabsf(x) < 21.0f && z > 25.0f && z < 67.0f) continue;
            if (fabsf(x) < 2.5f && z > -6.0f && z < 26.0f) continue;
            if (x > -27.0f && x < -19.0f && z > 44.0f && z < 48.0f) continue;

            float dx = x - camX, dz = z - camZ;
            float dist = sqrtf(dx * dx + dz * dz);
            if (dist > grassMaxDist) continue;

            float fade = (grassMaxDist - dist) / (grassMaxDist - grassFadeStart);
            fade = fminf(fmaxf(fade, 0.0f), 1.0f);
            fade = fade * fade * (3.0f - 2.0f * fade);
            if (fade < 0.02f) continue;

            float gy = heightmap.heightAt(x, z);
            float my = gy + 0.25f;
            bool visible = true;
            for (const float* p : planes) {
                if (p[0] * x + p[1] * my + p[2] * z + p[3] < -cullMargin) { visible = false; break; }
            }
            if (!visible) continue;

            float s = (0.72f + cellRand(i, j, 2) * 0.55f) * fade;
            float bh = 0.50f * s;
            float bw = 0.17f * s;
            float yaw = cellRand(i, j, 3) * XM_2PI;
            float y0 = gy - 0.05f; // sunk slightly so the roots never float
            float y1 = gy + bh;
            for (int k = 0; k < 2; k++) { // crossed cards, so a clump has volume from any angle
                float a = yaw + k * XM_PIDIV2;
                float ox = cosf(a) * bw, oz = sinf(a) * bw;
                grassVerts.push_back({XMFLOAT3(x - ox, y0, z - oz), XMFLOAT2(0.0f, 1.0f), up});
                grassVerts.push_back({XMFLOAT3(x + ox, y0, z + oz), XMFLOAT2(1.0f, 1.0f), up});
                grassVerts.push_back({XMFLOAT3(x + ox, y1, z + oz), XMFLOAT2(1.0f, 0.0f), up});
                grassVerts.push_back({XMFLOAT3(x - ox, y1, z - oz), XMFLOAT2(0.0f, 0.0f), up});
            }
        }
    }

    if (grassVerts.empty()) return;
    grassMesh.vertexCount = (uint32_t)grassVerts.size();
    grassMesh.indexCount = grassMesh.vertexCount / 8 * 12;
    renderer.updateDynamicBuffer(grassMesh.vertexBuffer, grassVerts.data(),
                                 grassVerts.size() * sizeof(Vertex));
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
                // Leaf-card normals arrive dome-bent from the SeedThree export,
                // shading the canopy as one rounded mass under the sun.
                const XMFLOAT3& n = sm.vertices[i].normal;
                float nx = g[0] * n.x + g[4] * n.y + g[8] * n.z;
                float ny = g[1] * n.x + g[5] * n.y + g[9] * n.z;
                float nz = g[2] * n.x + g[6] * n.y + g[10] * n.z;
                partVerts[mi][i] = {XMFLOAT3(wx, wy, -wz), sm.vertices[i].uv, XMFLOAT3(nx, ny, -nz)};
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
        // Canopies have a margin around the clearing. Both the front path and
        // the western flank stay physically reachable from the insertion point.
        if (fabsf(x) < 29.0f && z > 17.0f && z < 75.0f) continue;
        if (fabsf(x) < 7.0f && z > -12.0f && z < 23.0f) continue;
        if (x > -30.0f && x < -22.0f && z > 8.0f && z < 50.0f) continue;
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

    // Inset half a texel from the true 0/1 edges: the sampler is address-mode
    // WRAP (shared with tiling terrain textures) and these meshes have no
    // mipmaps, so bilinear filtering exactly at u/v=0 or 1 would blend in the
    // wrapped-around opposite edge -- e.g. the deep-blue zenith row bleeding
    // with the pale horizon row, producing a visible seam at the top face.
    const float texelInset = 0.5f / 512.0f;
    XMFLOAT2 uv[4] = {
        {texelInset, texelInset}, {1.0f - texelInset, texelInset},
        {1.0f - texelInset, 1.0f - texelInset}, {texelInset, 1.0f - texelInset},
    };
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
    // Blender authors X right, Y forward, Z up. glTF exports X right, Y up,
    // Z back; the Z reflection below produces the engine's +Z muzzle direction.
    // Bake only the fixed placement into vertices: recoil/reload/ADS continue
    // to use the weapon constant buffer, independent of the world camera.
    auto place = [&](XMFLOAT3 p) {
        return XMFLOAT3(weaponOffset.x + p.x * weaponScale,
                        weaponOffset.y + p.y * weaponScale,
                        weaponOffset.z + p.z * weaponScale);
    };
    SkinnedModel model;
    if (loadSkinnedGlb("models\\suppressed_pistol.glb", model)) {
        std::vector<GltfMat> globals;
        poseAnimation(model, -1, 0.0f, globals);
        size_t triangles = 0;
        for (const SkinnedMesh& sm : model.meshes) {
            if (sm.vertices.empty() || sm.indices.empty() ||
                sm.node < 0 || sm.node >= (int)globals.size()) continue;

            std::vector<GltfMat> joints;
            if (sm.skin >= 0) buildJointMatrices(model, sm.skin, globals, joints);
            std::vector<XMFLOAT3> positions, normals;
            skinMesh(sm, joints, positions, normals);

            const GltfMat& g = globals[sm.node];
            // Reading a column-major glTF matrix as rows transposes it into
            // DirectX's row-vector convention. Inverse transpose preserves
            // beveled normals even on nodes with nonuniform authoring scales.
            XMMATRIX node = XMMatrixSet(g[0], g[1], g[2], g[3],
                g[4], g[5], g[6], g[7], g[8], g[9], g[10], g[11],
                g[12], g[13], g[14], g[15]);
            if (sm.skin >= 0) node = XMMatrixIdentity(); // joint matrices already include globals
            XMMATRIX normalTransform = XMMatrixTranspose(XMMatrixInverse(nullptr, node));
            std::vector<Vertex> verts(positions.size());
            for (size_t i = 0; i < positions.size(); ++i) {
                XMFLOAT3 p, n;
                XMStoreFloat3(&p, XMVector3TransformCoord(XMLoadFloat3(&positions[i]), node));
                XMStoreFloat3(&n, XMVector3Normalize(
                    XMVector3TransformNormal(XMLoadFloat3(&normals[i]), normalTransform)));
                verts[i] = {place(XMFLOAT3(p.x, p.y, -p.z)), sm.vertices[i].uv,
                            XMFLOAT3(n.x, n.y, -n.z)};
            }

            // Material factors are linear in glTF. This renderer's procedural
            // textures and UNORM backbuffer use display-space colors, so encode
            // factors the same way before applying the existing diffuse light.
            auto displayByte = [](float linear) -> uint32_t {
                linear = fminf(fmaxf(linear, 0.0f), 1.0f);
                float srgb = linear <= 0.0031308f ? linear * 12.92f
                    : 1.055f * powf(linear, 1.0f / 2.4f) - 0.055f;
                return (uint32_t)(srgb * 255.0f + 0.5f);
            };
            uint32_t color = displayByte(sm.color.x) | (displayByte(sm.color.y) << 8) |
                             (displayByte(sm.color.z) << 16) | 0xFF000000u;
            weaponParts.push_back(buildMesh(verts, sm.indices, TextureGen::generateSolid(1, color)));
            triangles += sm.indices.size() / 3;
        }
        weaponModelLoaded = !weaponParts.empty();
        if (weaponModelLoaded) {
            GameLogToFile(("createWeapon: loaded models\\suppressed_pistol.glb (" +
                std::to_string(weaponParts.size()) + " material parts, " +
                std::to_string(triangles) + " triangles)").c_str());
        }
    }
    if (!weaponModelLoaded) {
        GameLogToFile("createWeapon: failed to load pistol geometry; using primitive fallback");
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        appendBoxExt(v, idx, 0.0f, 0.008f, 0.100f, 0.020f, 0.028f, 0.103f); // slide
        appendBoxExt(v, idx, 0.0f, -0.068f, 0.030f, 0.015f, 0.055f, 0.027f); // grip
        appendBoxExt(v, idx, 0.0f, weaponBoreHeight, 0.287f, 0.019f, 0.019f, 0.083f); // suppressor
        appendBoxExt(v, idx, -0.009f, 0.044f, 0.010f, 0.004f, 0.008f, 0.008f); // rear notch
        appendBoxExt(v, idx, 0.009f, 0.044f, 0.010f, 0.004f, 0.008f, 0.008f);
        appendBoxExt(v, idx, 0.0f, 0.044f, 0.190f, 0.003f, 0.008f, 0.006f); // front sight
        for (Vertex& vertex : v) vertex.position = place(vertex.position);
        weaponParts.push_back(buildMesh(v, idx, TextureGen::generateGunmetal(64)));
    }

    // Keep the suppressed flash attached to the authored bore and end cap.
    std::vector<Vertex> fv;
    std::vector<uint32_t> fi;
    const XMFLOAT3 muzzle = place(XMFLOAT3(0.0f, weaponBoreHeight, weaponMuzzleForward));
    for (int i = 0; i < 3; i++) {
        appendFlashQuad(fv, fi, muzzle.x, muzzle.y, muzzle.z + 0.006f + i * 0.002f,
                        i * (XM_PI / 3.0f), 0.042f, 0.014f);
    }
    flashMesh = buildMesh(fv, fi, TextureGen::generateMuzzleFlash(64));
}
