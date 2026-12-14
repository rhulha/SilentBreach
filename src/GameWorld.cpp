// The first playable encounter: two approaches, waist-high perimeter cover,
// an enclosed production shed, and a reachable shutdown console.
#include "Game.h"
#include "GameTextures.h"
#include "GameInternal.h"
#include <map>
#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace {
struct Geometry { std::vector<Vertex> vertices; std::vector<uint32_t> indices; };

void appendSolidBox(Geometry& mesh, WorldBox box) {
    const float x0 = box.min.x, x1 = box.max.x;
    const float y0 = box.min.y, y1 = box.max.y;
    const float z0 = box.min.z, z1 = box.max.z;
    const XMFLOAT3 corners[] = {{x0,y0,z0},{x1,y0,z0},{x1,y0,z1},{x0,y0,z1},
                                {x0,y1,z0},{x1,y1,z0},{x1,y1,z1},{x0,y1,z1}};
    struct Face { int a,b,c,d; XMFLOAT3 normal; };
    const Face faces[] = {{4,5,6,7,{0,1,0}}, {3,2,1,0,{0,-1,0}},
                          {7,6,2,3,{0,0,1}}, {5,4,0,1,{0,0,-1}},
                          {6,5,1,2,{1,0,0}}, {4,7,3,0,{-1,0,0}}};
    // Tile every two metres regardless of wall length.
    auto edge = [&](int a, int b) {
        return 0.5f * XMVectorGetX(XMVector3Length(XMLoadFloat3(&corners[a])-XMLoadFloat3(&corners[b])));
    };
    for (const Face& face : faces) {
        float u = edge(face.a,face.b), v = edge(face.b,face.c);
        const XMFLOAT2 uv[] = {{0,0},{u,0},{u,v},{0,v}};
        const int ids[] = {face.a,face.b,face.c,face.d};
        const uint32_t base = uint32_t(mesh.vertices.size());
        for (int i = 0; i < 4; ++i) mesh.vertices.push_back({corners[ids[i]],uv[i],face.normal});
        mesh.indices.insert(mesh.indices.end(), {base,base+1,base+2,base,base+2,base+3});
    }
}

void appendTank(Geometry& mesh, float x, float y, float z, float radius, float height) {
    constexpr int sides = 20;
    for (int i = 0; i < sides; ++i) {
        const float a = float(i) / sides * XM_2PI, b = float(i+1) / sides * XM_2PI;
        const XMFLOAT3 n0 = {cosf(a),0,sinf(a)}, n1 = {cosf(b),0,sinf(b)};
        const XMFLOAT3 p0 = {x+n0.x*radius,y,z+n0.z*radius};
        const XMFLOAT3 p1 = {x+n1.x*radius,y,z+n1.z*radius};
        uint32_t base = uint32_t(mesh.vertices.size());
        float u0 = a*radius*0.5f, u1 = b*radius*0.5f;
        mesh.vertices.push_back({p0,{u0,height*0.5f},n0});
        mesh.vertices.push_back({p1,{u1,height*0.5f},n1});
        mesh.vertices.push_back({{p1.x,y+height,p1.z},{u1,0},n1});
        mesh.vertices.push_back({{p0.x,y+height,p0.z},{u0,0},n0});
        mesh.indices.insert(mesh.indices.end(), {base,base+1,base+2,base,base+2,base+3});
        base = uint32_t(mesh.vertices.size());
        mesh.vertices.push_back({{x,y+height,z},{0.5f,0.5f},{0,1,0}});
        mesh.vertices.push_back({{p0.x,y+height,p0.z},{0.5f+0.5f*n0.x,0.5f+0.5f*n0.z},{0,1,0}});
        mesh.vertices.push_back({{p1.x,y+height,p1.z},{0.5f+0.5f*n1.x,0.5f+0.5f*n1.z},{0,1,0}});
        mesh.indices.insert(mesh.indices.end(), {base,base+1,base+2});
    }
}
}

// Blender assemblies are separate for editing. Bake transforms once and merge
// by material so a fence post or a pipe does not cost another draw call.
bool Game::loadCompound(float level) {
    SkinnedModel model;
    if (!loadSkinnedGlb("models\\compound.glb", model)) return false;
    std::vector<GltfMat> globals;
    poseAnimation(model, -1, 0, globals);
    struct Batch : Geometry { const SkinnedMesh* source = nullptr; };
    std::map<int, Batch> batches;
    std::vector<WorldBox> collision;
    WorldPoint deck{};
    bool foundDeck = false;
    auto elevation = [&](size_t i) {
        // Only the two approach crates lie outside the flat yard.
        const auto& name = model.nodes[i].name;
        const auto& g = globals[i];
        return name.starts_with("Freight_") || name.starts_with("COL_Freight_")
             ? heightmap.heightAt(g[12]+levelData.offset.x, -g[14]+levelData.offset.z) : level;
    };
    for (size_t i=0; i<model.nodes.size(); ++i) {
        if (!model.nodes[i].name.starts_with("COL_")) continue;
        // The generator exports box centres and full extents as empty nodes.
        const auto& g = globals[i];
        const float x = g[12], y = g[13]+elevation(i), z = -g[14];
        const float w = (fabsf(g[0])+fabsf(g[4])+fabsf(g[8]))*.5f;
        const float h = (fabsf(g[1])+fabsf(g[5])+fabsf(g[9]))*.5f;
        const float d = (fabsf(g[2])+fabsf(g[6])+fabsf(g[10]))*.5f;
        if (w <= 0 || h <= 0 || d <= 0) return false;
        collision.push_back({{x-w,y-h,z-d},{x+w,y+h,z+d}});
        // Anchor the sentry to the broad deck collider, ignoring the posts.
        if (model.nodes[i].name.starts_with("COL_Lookout_0") && w>1 && d>1) {
            deck = {x,y+h,z};
            foundDeck = true;
        }
    }
    if (collision.empty() || model.findNode("Console") < 0 || model.findNode("Lab_shell") < 0)
        return false;
    for (const auto& part : model.meshes) {
        if (part.node < 0 || part.indices.empty() || part.vertices.empty()) return false;
        const auto& g = globals[part.node];
        XMMATRIX local = XMMatrixSet(g[0],g[1],g[2],g[3],g[4],g[5],g[6],g[7],
                                    g[8],g[9],g[10],g[11],g[12],g[13],g[14],g[15]);
        const XMMATRIX transform = local * XMMatrixScaling(1,1,-1) * XMMatrixTranslation(0,elevation(part.node),0);
        const XMMATRIX normals = XMMatrixTranspose(XMMatrixInverse(nullptr, transform));
        const bool luminous = part.materialName == "Luminous ivory" || part.materialName == "Indicator";
        auto& batch = batches[part.materialIndex];
        batch.source = &part;
        const uint32_t first = static_cast<uint32_t>(batch.vertices.size());
        for (const auto& v : part.vertices) {
            Vertex out{};
            XMStoreFloat3(&out.position, XMVector3TransformCoord(XMLoadFloat3(&v.position), transform));
            if (!luminous)
                XMStoreFloat3(&out.normal, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&v.normal), normals)));
            out.uv = v.uv;
            batch.vertices.push_back(out);
        }
        for (auto index : part.indices) batch.indices.push_back(first + index);
    }

    ModelTextures textures(renderer, model);
    for (const auto& [id,batch] : batches) {
        Mesh mesh = createGeometry(renderer, batch.vertices, batch.indices);
        const auto& name = batch.source->materialName;
        const bool masked = name == "Diamond mesh" || name == "Worn lane paint";
        mesh.material = textures.load(*batch.source, masked ? Renderer::MipMode::Cutout : Renderer::MipMode::Color);
        meshes.push_back(std::move(mesh));
    }
    for (auto box : collision) {
        box.min.x+=levelData.offset.x; box.max.x+=levelData.offset.x;
        box.min.z+=levelData.offset.z; box.max.z+=levelData.offset.z;
        world.addBox(box);
    }
    if (foundDeck && !levelData.custom) {
        towerDeck=deck;
        initialGuards=patrolGuards+1;
    }
    GameLogToFile(("Compound loaded: " + std::to_string(batches.size()) + " materials, " +
                   std::to_string(collision.size()) + " collision boxes").c_str());
    return true;
}

void Game::createFallbackCamp(float level) {
    enum Material { Concrete, Timber, Steel, Roof, Olive, Amber, Dark, Count };
    std::array<Geometry, Count> geometry;
    // ABGR colors. Geometry carries real face normals for the existing sun.
    const uint32_t colors[] = {0xFF859DADu,0xFF395570u,0xFF8A9997u,
                               0xFF555E59u,0xFF405747u,0xFF2286D5u,0xFF252D2Au};
    auto box = [&](Material material, float x0,float y0,float z0,float x1,float y1,float z1,
                   bool solid = true) {
        WorldBox bounds = {{x0,level+y0,z0},{x1,level+y1,z1}};
        appendSolidBox(geometry[material],bounds);
        if (solid) {
            bounds.min.x+=levelData.offset.x; bounds.max.x+=levelData.offset.x;
            bounds.min.z+=levelData.offset.z; bounds.max.z+=levelData.offset.z;
            world.addBox(bounds);
        }
    };
    auto crate = [&](float x,float z,float width,float depth,float height) {
        const float floor = heightmap.heightAt(x+levelData.offset.x,z+levelData.offset.z) - level;
        box(Timber,x-width*0.5f,floor,z-depth*0.5f,x+width*0.5f,floor+height,z+depth*0.5f);
        for (float sx : {-0.32f,0.32f})
            box(Dark,x+width*sx-0.04f,floor+0.015f,z-depth*0.5f-0.012f,
                x+width*sx+0.04f,floor+height+0.012f,z+depth*0.5f+0.012f,false);
    };
    auto tank = [&](float x,float z,float radius,float height,Material material) {
        appendTank(geometry[material],x,level,z,radius,height);
        x+=levelData.offset.x; z+=levelData.offset.z;
        world.addBox({{x-radius,level,z-radius},{x+radius,level+height,z+radius}});
        appendTank(geometry[Dark],x,level+height*0.23f,z,radius+0.025f,0.08f);
        appendTank(geometry[Dark],x,level+height*0.76f,z,radius+0.025f,0.08f);
    };

    box(Concrete,-20,0,25.7f,-3,1.65f,26.3f);
    box(Concrete,3,0,25.7f,20,1.65f,26.3f);
    box(Concrete,-20,0,65.7f,20,1.65f,66.3f);
    box(Concrete,19.7f,0,26,20.3f,1.65f,66);
    box(Concrete,-20.3f,0,26,-19.7f,1.65f,43);
    box(Concrete,-20.3f,0,49,-19.7f,1.65f,66);
    // Gateposts frame both routes without sealing them.
    for (float x : {-3.4f,3.4f}) box(Concrete,x-0.3f,0,25.6f,x+0.3f,2.4f,26.4f);
    for (float z : {42.7f,49.3f}) box(Concrete,-20.4f,0,z-0.3f,-19.6f,2.2f,z+0.3f);

    // Production shed. A generous doorway avoids a navigation choke point.
    box(Concrete,0,0,44.75f,5,3.5f,45.25f);
    box(Concrete,11,0,44.75f,16,3.5f,45.25f);
    box(Concrete,5,2.8f,44.75f,11,3.5f,45.25f);
    box(Concrete,-0.25f,0,45,0.25f,3.5f,59);
    box(Concrete,15.75f,0,45,16.25f,3.5f,59);
    box(Concrete,0,0,58.75f,16,3.5f,59.25f);
    box(Roof,-0.8f,3.5f,44.0f,16.8f,3.7f,60.0f);
    for (int x = 0; x <= 16; ++x)
        box(Steel,float(x)-0.025f,3.7f,44,float(x)+0.025f,3.74f,60,false);
    box(Dark,0.65f,2.45f,44.68f,4.35f,3.15f,44.74f,false);

    // Yard cover leaves all six authored guard patrols and both gates open.
    crate(-8,17,2.8f,1.7f,1.35f);
    crate(6,21,2.4f,1.6f,1.25f);
    crate(-5,34,3,2,1.45f);
    crate(4,38,2.6f,1.8f,1.35f);
    crate(-16.8f,47,2.1f,2.0f,1.4f);
    crate(-4,56,2.4f,2.2f,1.3f);
    crate(14,29,2.4f,1.8f,1.45f);
    crate(3,56.5f,2.4f,1.8f,1.0f);
    tank(-16.8f,57,0.7f,1.3f,Olive);
    tank(-16.8f,59,0.7f,1.3f,Olive);
    tank(13.3f,54.8f,1.15f,2.5f,Steel);
    tank(13.3f,57.3f,0.8f,2.0f,Steel);

    // Distillation equipment and front-facing control cabinet. All equipment
    // is solid; the console can be approached from the clear z49--52 aisle.
    box(Steel,6,0,53,10,1.1f,55.2f);
    box(Olive,6.3f,1.1f,53.2f,9.7f,2.0f,55);
    box(Dark,7.15f,1.2f,52.91f,8.85f,1.85f,53.21f,false);
    box(Amber,7.3f,1.37f,52.88f,8.0f,1.7f,52.92f,false);
    box(Steel,8.3f,1.4f,52.87f,8.65f,1.66f,52.92f,false);
    box(Steel,9.4f,2.15f,54,13.3f,2.4f,54.25f,false);
    box(Steel,9.4f,1.8f,54,9.65f,2.4f,54.25f,false);
    box(Amber,6.4f,0.1f,52.94f,6.55f,0.9f,53.01f,false);
    box(Amber,9.45f,0.1f,52.94f,9.6f,0.9f,53.01f,false);
    // A workbench with packaged product provides a visible purpose for the lab.
    box(Timber,1,0,53,4.5f,1.0f,54.2f);
    for (int i = 0; i < 5; ++i)
        box(Concrete,1.2f+i*0.6f,1.0f,53.2f,1.65f+i*0.6f,1.22f,54.0f,false);

    using GameTextures::Surface;
    const Surface finishes[] = {Surface::Concrete, Surface::Timber,
                                Surface::Steel, Surface::Roof};
    for (size_t i = 0; i < geometry.size(); ++i) {
        Geometry& mesh = geometry[i];
        if (mesh.vertices.empty()) continue;
        Texture color = TextureGen::generateSolid(i <= Roof ? 256 : 4, colors[i]);
        SurfaceMaps maps{};
        if (i <= Roof) maps = GameTextures::surfaceMaps(finishes[i], color);
        meshes.push_back(createMesh(renderer, mesh.vertices, mesh.indices, color,
                                    Renderer::MipMode::Color, i <= Roof ? &maps : nullptr));
    }
}

void Game::createCamp() {
    auto d=levelData.offset;
    const float level = heightmap.heightAt(d.x,46+d.z);
    Geometry pad;
    appendSolidBox(pad, {{-20,level-.025f,26},{20,level+.008f,66}});
    auto color = TextureGen::generateSolid(256,0xFF52605Fu);
    auto gravel = GameTextures::surfaceMaps(GameTextures::Surface::Gravel, color);
    meshes.push_back(createMesh(renderer,pad.vertices,pad.indices,color,Renderer::MipMode::Color,&gravel));

    compoundLoaded = loadCompound(level);
    if (!compoundLoaded) {
        GameLogToFile("Compound missing or incomplete, using fallback geometry");
        createFallbackCamp(level);
    }
    // World labels use the same font atlas as mission feedback.
    Geometry labels;
    auto label = [&](const std::string& text,float x,float y,float z,float size) {
        for (char c : text) {
            const int glyph = int(c) - TextureGen::fontFirstChar;
            const float u0 = float(glyph % TextureGen::fontColumns) / TextureGen::fontColumns;
            const float v0 = float(glyph / TextureGen::fontColumns) / TextureGen::fontRows;
            const float u1 = u0 + 1.0f / TextureGen::fontColumns;
            const float v1 = v0 + 1.0f / TextureGen::fontRows;
            uint32_t base = uint32_t(labels.vertices.size());
            labels.vertices.push_back({{x,level+y,z},{u0,v0}});
            labels.vertices.push_back({{x+size*0.78f,level+y,z},{u1,v0}});
            labels.vertices.push_back({{x+size*0.78f,level+y-size,z},{u1,v1}});
            labels.vertices.push_back({{x,level+y-size,z},{u0,v1}});
            labels.indices.insert(labels.indices.end(),{base,base+1,base+2,base,base+2,base+3});
            x += size*0.76f;
        }
    };
    if (compoundLoaded) {
        label("SECTOR  01",-1.92f,4.413f,25.64f,.51f);
        for (float x : {-4.97f,4.97f}) label("ALTO",x-.52f,1.51f,25.30f,.34f);
        label("LABORATORIO  /  01",5.44f,3.304f,44.54f,.38f);
        label("POWER",7.48f,2.01f,52.85f,.27f);
    } else {
        label("LAB / 01",0.85f,3.05f,44.665f,0.52f);
        label("POWER",7.12f,1.99f,52.865f,0.31f);
    }
    meshes.push_back(createMesh(renderer, labels.vertices,labels.indices,TextureGen::generateFontAtlas(), Renderer::MipMode::None));
    shutdownPoint = {8.0f+d.x,level+1.45f,51.0f+d.z};
}
