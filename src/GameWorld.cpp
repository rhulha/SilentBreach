// The first playable encounter: two approaches, waist-high perimeter cover,
// an enclosed production shed, and a reachable shutdown console.
#include "Game.h"
#include "GameTextures.h"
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

void Game::createCamp() {
    enum Material { Gravel, Concrete, Timber, Steel, Roof, Olive, Amber, Dark, Count };
    std::array<Geometry, Count> geometry;
    // ABGR colors. Geometry carries real face normals for the existing sun.
    const uint32_t colors[] = {0xFF52605Fu,0xFF859DADu,0xFF395570u,0xFF8A9997u,
                               0xFF555E59u,0xFF405747u,0xFF2286D5u,0xFF252D2Au};
    const float level = heightmap.heightAt(0.0f,46.0f);
    auto box = [&](Material material, float x0,float y0,float z0,float x1,float y1,float z1,
                   bool solid = true) {
        WorldBox bounds = {{x0,level+y0,z0},{x1,level+y1,z1}};
        appendSolidBox(geometry[material],bounds);
        if (solid) world.addBox(bounds);
    };
    auto crate = [&](float x,float z,float width,float depth,float height) {
        const float floor = heightmap.heightAt(x,z) - level;
        box(Timber,x-width*0.5f,floor,z-depth*0.5f,x+width*0.5f,floor+height,z+depth*0.5f);
        for (float sx : {-0.32f,0.32f})
            box(Dark,x+width*sx-0.04f,floor+0.015f,z-depth*0.5f-0.012f,
                x+width*sx+0.04f,floor+height+0.012f,z+depth*0.5f+0.012f,false);
    };
    auto tank = [&](float x,float z,float radius,float height,Material material) {
        appendTank(geometry[material],x,level,z,radius,height);
        world.addBox({{x-radius,level,z-radius},{x+radius,level+height,z+radius}});
        appendTank(geometry[Dark],x,level+height*0.23f,z,radius+0.025f,0.08f);
        appendTank(geometry[Dark],x,level+height*0.76f,z,radius+0.025f,0.08f);
    };

    // A thin visible gravel pad has no collision: feet still use terrain.
    box(Gravel,-20.0f,-0.025f,26.0f,20.0f,0.008f,66.0f,false);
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
    const Surface finishes[] = {Surface::Gravel, Surface::Concrete, Surface::Timber,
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
    label("LAB / 01",0.85f,3.05f,44.665f,0.52f);
    label("POWER",7.12f,1.99f,52.865f,0.31f);
    meshes.push_back(createMesh(renderer, labels.vertices,labels.indices,TextureGen::generateFontAtlas(), Renderer::MipMode::None));
    shutdownPoint = {8.0f,level+1.45f,51.0f};
}
