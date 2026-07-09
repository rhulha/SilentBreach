// HUD: crosshair construction and the per-frame numeric readouts (health,
// ammo), rendered as clip-space quads over a 3x5 bitmap font atlas.
#include "Game.h"
#include "TextureGen.h"
#include <string>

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
