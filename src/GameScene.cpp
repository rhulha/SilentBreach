// Static scene construction: terrain, trees, sky, and the first-person weapon.
// Everything here runs once from the Game constructor, recording GPU uploads
// onto the renderer's open command list (executed by finishInitialization).
#include "Game.h"
#include "GameInternal.h"
#include "GameTextures.h"
#include "ModelLoader.h"
#include <cmath>
#include <string>
#include <random>
#include <stdexcept>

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

    Texture earth = GameTextures::generateGrass(256);
    auto maps = GameTextures::surfaceMaps(GameTextures::Surface::Earth, earth);
    meshes.push_back(createMesh(renderer, verts, idx, earth, Renderer::MipMode::Color, &maps));

    // Low, partly buried stones beside the trail. Keep these decorative clumps
    // out of the walking corridor and batch them into one static shadow caster.
    verts.clear();
    idx.clear();
    constexpr int sides = 12, rings = 6;
    for (int i = 0; i < 36; ++i) {
        const float side = (i%2) ? -1.f : 1.f;
        const float cx = side*(3.25f + 2.8f*TextureGen::hash2(i,1));
        const float cz = 2 + 19*TextureGen::hash2(i,2);
        const float cy = heightmap.heightAt(cx,cz) - 0.06f;
        const float radius = 0.24f + 0.62f*TextureGen::hash2(i,3);
        const uint32_t base = uint32_t(verts.size());
        for (int row = 0; row <= rings; ++row) {
            float latitude = -0.65f + (XM_PIDIV2+0.65f)*row/rings;
            for (int col = 0; col <= sides; ++col) {
                float angle = XM_2PI*col/sides;
                float r = radius * (0.83f + 0.3f*TextureGen::hash2(i*sides+col%sides,row));
                float x = cosf(latitude)*cosf(angle), z = cosf(latitude)*sinf(angle);
                float y = sinf(latitude);
                if (row == rings) r = radius;
                XMFLOAT3 n;
                XMStoreFloat3(&n, XMVector3Normalize(XMVectorSet(x, y/0.55f, z/0.75f, 0)));
                verts.push_back({{cx+r*x,cy+0.55f*r*y,cz+0.75f*r*z},
                                 {float(col)/sides,1.f-float(row)/rings}, n});
                if (row < rings && col < sides) {
                    uint32_t a = base + row*(sides+1) + col, b = a+sides+1;
                    idx.insert(idx.end(), {a,b,a+1});
                    if (row+1 < rings) idx.insert(idx.end(), {a+1,b,b+1});
                }
            }
        }
    }
    Texture stone = TextureGen::generateSolid(256, TextureGen::rgba(113,111,93));
    maps = GameTextures::surfaceMaps(GameTextures::Surface::Stone, stone);
    meshes.push_back(createMesh(renderer, verts, idx, stone, Renderer::MipMode::Color, &maps));
}

// Preserve the original placement hash with defined 32-bit wraparound.
static float cellRand(int ix, int iz, int salt) {
    int32_t n = ix * 374761393u + iz * 668265263u + salt * 1442695041u;
    n = (n ^ (n >> 13)) * 1274126177u;
    n ^= n >> 16;
    return (n & 0x7fffffff) / float(0x7fffffff);
}

void Game::createGrass() {
    const XMFLOAT3 up(0, 1, 0);
    grassMesh = createMesh(renderer, {
        {{-1,0,0},{0,1},up}, {{1,0,0},{1,1},up},
        {{-1,0.5f,0},{0,0.5f},up}, {{1,0.5f,0},{1,0.5f},up},
        {{-1,1,0},{0,0},up}, {{1,1,0},{1,0},up},
        {{0,0,-1},{0,1},up}, {{0,0,1},{1,1},up},
        {{0,0.5f,-1},{0,0.5f},up}, {{0,0.5f,1},{1,0.5f},up},
        {{0,1,-1},{0,0},up}, {{0,1,1},{1,0},up}},
        {0,1,3,0,3,2,2,3,5,2,5,4, 6,7,9,6,9,8,8,9,11,8,11,10}, GameTextures::generateGrassBlade(128), Renderer::MipMode::Cutout);
    grassBuffer = renderer.createDynamicBuffer(kGrassMaxClumps * sizeof(XMFLOAT4X4));
    if (!grassBuffer) throw std::runtime_error("Cannot allocate grass instance buffer");
    grassTransforms.reserve(kGrassMaxClumps);

    // Terrain and roots never move. Cache the expensive height and rotation
    // calculations once, then scan just the camera's neighborhood each frame.
    const float limit = heightmap.worldSize() * 0.5f - 1.0f;
    grassHalfGrid = static_cast<int>(ceilf(limit / grassSpacing));
    const int stride = 2 * grassHalfGrid;
    grassCells.resize(stride * stride);
    for (int j = -grassHalfGrid; j < grassHalfGrid; ++j) {
        for (int i = -grassHalfGrid; i < grassHalfGrid; ++i) {
            const float x = (i + cellRand(i, j, 0)) * grassSpacing;
            const float z = (j + cellRand(i, j, 1)) * grassSpacing;
            if (fabsf(x) > limit || fabsf(z) > limit) continue;
            if (fabsf(x) < 21.0f && z > 25.0f && z < 67.0f) continue;
            if (fabsf(x) < 2.5f && z > -6.0f && z < 26.0f) continue;
            if (x > -27.0f && x < -19.0f && z > 44.0f && z < 48.0f) continue;
            const float scale = 0.72f + cellRand(i, j, 2) * 0.55f;
            const float yaw = cellRand(i, j, 3) * XM_2PI;
            grassCells[(j + grassHalfGrid)*stride + i + grassHalfGrid] = {
                x, heightmap.heightAt(x,z), z, cosf(yaw)*0.17f*scale, sinf(yaw)*0.17f*scale, 0.50f*scale};
        }
    }
}

// Cull off-screen clumps and shrink distant ones into the ground.
void Game::updateGrass() {
    grassTransforms.clear();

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
    const float cullMargin = 1.0f; // clump half-extent, so nothing clips at the screen edge

    const int stride = 2 * grassHalfGrid;
    auto cell = [&](float p) {
        return std::clamp(static_cast<int>(floorf(p/grassSpacing)) + grassHalfGrid, 0, stride-1);
    };
    const int i0 = cell(camX - grassMaxDist), i1 = cell(camX + grassMaxDist);
    const int j0 = cell(camZ - grassMaxDist), j1 = cell(camZ + grassMaxDist);
    for (int j = j0; j <= j1 && grassTransforms.size() < kGrassMaxClumps; ++j) {
        for (int i = i0; i <= i1 && grassTransforms.size() < kGrassMaxClumps; ++i) {
            const auto& [x, gy, z, widthX, widthZ, height] = grassCells[j*stride + i];
            if (height == 0) continue;
            float dx = x - camX, dz = z - camZ;
            float dist = sqrtf(dx * dx + dz * dz);
            if (dist > grassMaxDist) continue;

            float fade = (grassMaxDist - dist) / (grassMaxDist - grassFadeStart);
            fade = fminf(fmaxf(fade, 0.0f), 1.0f);
            fade = fade * fade * (3.0f - 2.0f * fade);
            if (fade < 0.02f) continue;

            float my = gy + 0.25f;
            bool visible = true;
            for (const float* p : planes) {
                if (p[0] * x + p[1] * my + p[2] * z + p[3] < -cullMargin) { visible = false; break; }
            }
            if (!visible) continue;

            // Keep the bottom 5 cm buried, even as the blades fade out.
            grassTransforms.emplace_back(
                widthX*fade, 0.0f, widthZ*fade, 0.0f,
                0.0f, height*fade + 0.05f, 0.0f, 0.0f,
                -widthZ*fade, 0.0f, widthX*fade, 0.0f,
                x, gy - 0.05f, z, 1.0f);
        }
    }
    renderer.updateDynamicBuffer(grassBuffer.Get(), grassTransforms.data(),
                                 grassTransforms.size() * sizeof(XMFLOAT4X4));
}

void Game::createTrees() {
    float half = heightmap.worldSize() * 0.5f;

    // Assets use meters with the stem base at the origin. Preserve each
    // species' natural proportions and keep indices stable if a file is missing.
    const char* files[PlantCount] = {"models\\rainforest_palm.glb", "models\\rainforest_ceiba.glb",
                                     "models\\rainforest_heliconia.glb", "models\\rainforest_fern.glb"};
    BoundingSphere bounds[PlantCount];
    for (int kind = 0; kind < PlantCount; ++kind) {
        const char* file = files[kind];
        SkinnedModel model;
        if (!loadSkinnedGlb(file, model)) {
            GameLogToFile((std::string("createTrees: failed to load ") + file).c_str());
            continue;
        }

        std::vector<XMFLOAT3> points;
        auto vertices = [&](const SkinnedModel& source) {
            std::vector<GltfMat> globals;
            poseAnimation(source, -1, 0.0f, globals);

            // Bake node transforms and convert to the left-handed world.
            std::vector<std::vector<Vertex>> partVerts(source.meshes.size());
            for (size_t mi = 0; mi < source.meshes.size(); mi++) {
                const SkinnedMesh& sm = source.meshes[mi];
                const GltfMat& g = globals[sm.node];
                partVerts[mi].resize(sm.vertices.size());
                for (size_t i = 0; i < sm.vertices.size(); i++) {
                    const XMFLOAT3& p = sm.vertices[i].position;
                    float wx = g[0] * p.x + g[4] * p.y + g[8] * p.z + g[12];
                    float wy = g[1] * p.x + g[5] * p.y + g[9] * p.z + g[13];
                    float wz = g[2] * p.x + g[6] * p.y + g[10] * p.z + g[14];
                    const XMFLOAT3& n = sm.vertices[i].normal;
                    float nx = g[0] * n.x + g[4] * n.y + g[8] * n.z;
                    float ny = g[1] * n.x + g[5] * n.y + g[9] * n.z;
                    float nz = g[2] * n.x + g[6] * n.y + g[10] * n.z;
                    partVerts[mi][i] = {XMFLOAT3(wx, wy, -wz), sm.vertices[i].uv, XMFLOAT3(nx, ny, -nz)};
                    points.push_back(partVerts[mi][i].position);
                }
            }
            return partVerts;
        };
        auto full = vertices(model);
        if (points.empty()) continue;
        ModelTextures textures;
        for (size_t mi = 0; mi < model.meshes.size(); ++mi) {
            const SkinnedMesh& sm = model.meshes[mi];
            if (sm.indices.empty()) continue;
            Mesh mesh = createGeometry(renderer, full[mi], sm.indices);
            const bool bark = (kind == Palm || kind == Ceiba) && mi == 0;
            SurfaceMaps detail{};
            if (bark && sm.imageIndex >= 0 && !model.images[sm.imageIndex].pixels.empty()) {
                const auto& im = model.images[sm.imageIndex];
                detail = GameTextures::barkMaps(im.pixels, im.width, im.height);
            }
            textures.bind(renderer, mesh, model, sm, Renderer::MipMode::Cutout,
                          detail.normal.data.empty() ? nullptr : &detail);
            // The original plant exports omit metallicFactor (glTF defaults to metal).
            if (sm.metallicRoughnessImage < 0) mesh.material.surface.z = 0;
            vegetation[kind].push_back(mesh);
        }

        // The generator exports the same part order at both resolutions.
        // Missing or incomplete LOD files fall back to full detail.
        SkinnedModel lod;
        std::string lodFile(file);
        lodFile.insert(lodFile.rfind('.'), "_lod");
        if (loadSkinnedGlb(lodFile, lod) && lod.meshes.size() == vegetation[kind].size() &&
            std::all_of(lod.meshes.begin(), lod.meshes.end(), [](const SkinnedMesh& m) {
                return !m.vertices.empty() && !m.indices.empty();
            })) {
            auto reduced = vertices(lod);
            for (size_t mi = 0; mi < lod.meshes.size(); ++mi) {
                const auto& indices = lod.meshes[mi].indices;
                Mesh mesh{};
                mesh.material = vegetation[kind][mi].material;
                mesh.vertexCount = static_cast<uint32_t>(reduced[mi].size());
                mesh.indexCount = static_cast<uint32_t>(indices.size());
                mesh.vertexBuffer = renderer.createVertexBuffer(reduced[mi].data(), reduced[mi].size()*sizeof(Vertex)).Detach();
                mesh.indexBuffer = renderer.createIndexBuffer(indices.data(), indices.size()*sizeof(uint32_t)).Detach();
                vegetation[kind + PlantCount].push_back(mesh);
            }
        }
        BoundingSphere::CreateFromPoints(bounds[kind], points.size(), points.data(), sizeof(XMFLOAT3));
        GameLogToFile((std::string("createTrees: loaded ") + file).c_str());
    }
    std::mt19937 seed(31279);
    auto random = [&]() { return static_cast<float>(seed() >> 8) / 16777216.0f; };
    auto place = [&](Plant kind, float x, float z, float scale, float yaw = -1.0f) {
        if (yaw < 0) yaw = random() * XM_2PI;
        if (vegetation[kind].empty()) return;
        const float y = heightmap.heightAt(x, z);
        const XMMATRIX model = XMMatrixScaling(scale, scale, scale) *
            XMMatrixRotationY(yaw) * XMMatrixTranslation(x, y, z);
        PlantInstance plant{};
        plant.kind = kind;
        XMStoreFloat4x4(&plant.transform, model);
        bounds[kind].Transform(plant.bounds, model);
        plants.push_back(plant);
        // Only trunks are solid and serve as perches for forest sounds.
        if (kind == Palm || kind == Ceiba)
            trees.push_back({x, z, (kind == Palm ? 0.28f : 0.61f)*scale,
                              (kind == Palm ? 6.0f : 10.0f)*scale});
    };

    // A palm at the bend frames the entrance without closing the path.
    place(Palm, -7.5f, 9.0f, 0.87f, 2.2f);

    // Leave room for crowns at the compound, insertion and western path.
    for (int i = 0; i < 630; ++i) {
        const float x = (random()*2-1)*(half-9), z = (random()*2-1)*(half-9);
        if (x*x + z*z < 81 || (fabsf(x) < 29 && z > 17 && z < 75) ||
            (fabsf(x) < 6 && z > -12 && z < 23) ||
            (x > -30 && x < -22 && z > 8 && z < 50)) continue;
        bool crowded = false;
        for (const Tree& tree : trees) {
            const float dx = tree.x-x, dz = tree.z-z;
            if (dx*dx + dz*dz < 12) { crowded = true; break; }
        }
        if (crowded) continue;
        const bool palm = random() < 0.55f;
        place(palm ? Palm : Ceiba, x, z, 0.70f + random()*0.54f);
    }

    // Small colonies share a dominant species. Keep the low growth soft
    // and out of the walking corridors, with a few clusters near the trail.
    for (int i = 0; i < 820; ++i) {
        const float cx = (random()*2-1)*(half-6), cz = (random()*2-1)*(half-6);
        const int count = 2 + static_cast<int>(random()*5);
        const bool grove = random() < 0.48f;
        for (int j = 0; j < count; ++j) {
            const float x = cx + (random()*2-1)*3, z = cz + (random()*2-1)*3;
            if (x*x+z*z < 16 || (fabsf(x) < 22 && z > 24 && z < 68) ||
                (fabsf(x) < 3.8f && z > -7 && z < 27) ||
                (x > -28 && x < -21 && z > 2 && z < 50)) continue;
            place(grove && j%3 != 2 ? Heliconia : Fern, x, z, 0.60f + random()*0.68f);
        }
    }

    // Ferns follow the trail edges, with taller leaves set farther back.
    for (float side : {-1.0f, 1.0f}) {
        for (float z = 2.8f; z < 22; z += 1.3f + random()*1.9f) {
            place(Fern, side*(3.6f + random()), z, 0.68f + random()*0.55f);
            place(Heliconia, side*(5 + random()*1.7f), z + random(), 0.8f + random()*0.42f);
        }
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
    skyMeshes.push_back(createMesh(renderer,sunV, sunI, GameTextures::generateSky(512, true)));

    std::vector<Vertex> skyV;
    std::vector<uint32_t> skyI;
    for (int fi = 1; fi < 5; fi++) buildFace(fi, skyV, skyI);
    skyMeshes.push_back(createMesh(renderer,skyV, skyI, GameTextures::generateSky(512, false)));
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
        ModelTextures textures;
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

            Mesh mesh = createGeometry(renderer, verts, sm.indices);
            textures.bind(renderer, mesh, model, sm);
            weaponParts.push_back(mesh);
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
        weaponParts.push_back(createMesh(renderer,v, idx, GameTextures::generateGunmetal(64)));
    }

    // Keep the suppressed flash attached to the authored bore and end cap.
    std::vector<Vertex> fv;
    std::vector<uint32_t> fi;
    const XMFLOAT3 muzzle = place(XMFLOAT3(0.0f, weaponBoreHeight, weaponMuzzleForward));
    for (int i = 0; i < 3; i++) {
        appendFlashQuad(fv, fi, muzzle.x, muzzle.y, muzzle.z + 0.006f + i * 0.002f,
                        i * (XM_PI / 3.0f), 0.042f, 0.014f);
    }
    flashMesh = createMesh(renderer,fv, fi, GameTextures::generateMuzzleFlash(64));
}
