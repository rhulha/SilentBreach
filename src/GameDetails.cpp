#include "Game.h"
#include "GameTextures.h"
#include <algorithm>
#include <cmath>

namespace {
using TextureGen::rgba;
enum Tint { Bark, BarkLight, Vine, Moss, Ochre, Bronze, Black, Rubber,
            Khaki, Canvas, Glass, Metal, Signal, Blue, Gold, White };
constexpr int butterflies=24, seeds=192;
const Texture palette{{rgba(83,58,39),rgba(121,87,54),rgba(55,84,29),rgba(113,131,50),
    rgba(198,140,51),rgba(153,81,35),rgba(25,27,26),rgba(55,56,48),
    rgba(86,88,57),rgba(115,112,77),rgba(55,94,111),rgba(86,92,89),
    rgba(255,47,19),rgba(49,171,252),rgba(255,203,71),rgba(236,245,206)},16,1};

// A palette keeps small pieces of geometry in one draw per moving part.
struct Detail {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    void point(XMFLOAT3 p, int tint, XMFLOAT3 n) {
        vertices.push_back({p,{(tint+0.5f)/16,0.5f},n});
    }
    void quad(XMFLOAT3 a,XMFLOAT3 b,XMFLOAT3 c,XMFLOAT3 d,int tint,XMFLOAT3 n={0,1,0}) {
        uint32_t i = uint32_t(vertices.size());
        for (auto p : {a,b,c,d}) point(p,tint,n);
        indices.insert(indices.end(),{i,i+1,i+2,i,i+2,i+3});
    }
    void tube(XMFLOAT3 a,XMFLOAT3 b,float r,float end,int tint,int sides=7) {
        auto start=XMLoadFloat3(&a), finish=XMLoadFloat3(&b);
        auto axis=XMVector3Normalize(finish-start);
        auto u=XMVector3Normalize(XMVector3Orthogonal(axis));
        auto v=XMVector3Cross(axis,u);
        uint32_t base=uint32_t(vertices.size());
        for(int i=0;i<sides;++i) {
            float angle=i*XM_2PI/sides;
            auto normal=u*cosf(angle)+v*sinf(angle);
            XMFLOAT3 p,q,n;
            XMStoreFloat3(&n,normal);
            XMStoreFloat3(&p,start+normal*r);
            XMStoreFloat3(&q,finish+normal*end);
            point(p,tint,n);
            point(q,tint,n);
            auto j=base+2*i, k=base+2*((i+1)%sides);
            indices.insert(indices.end(),{j,k,j+1,k,k+1,j+1});
            if(i>0 && i+1<sides) indices.insert(indices.end(),{base,k,j,base+1,j+1,k+1});
        }
    }
    Mesh mesh(Renderer& r) {
        return createMesh(r,vertices,indices,palette,Renderer::MipMode::None);
    }
};
}

void Game::createDetails() {
    Detail floor;
    auto ground=[&](float x,float z,float lift) {
        return XMFLOAT3{x,heightmap.heightAt(x,z)+lift,z};
    };
    using TextureGen::hash2;
    for (int i=0;i<4200;++i) {
        float x=hash2(i,41)*72-40, z=hash2(i,42)*75-9;
        if(levelData.custom) {
            if(levelData.at(x,z)!=Level::Grass || !levelData.clearOfObjects(x,z)) continue;
        } else if (fabsf(x)<21 && z>25) continue;
        auto trail=GameTextures::trailAt(x,z);
        float a=hash2(i,43)*XM_2PI, dx=cosf(a), dz=sinf(a);
        float r=0.07f+hash2(i,44)*0.13f;
        if (trail.road>0.6f || trail.footpath>0.6f) r*=0.46f;
        floor.quad(ground(x-dx*r,z-dz*r,0.017f),ground(x-dz*r*0.4f,z+dx*r*0.4f,0.036f),
                   ground(x+dx*r,z+dz*r,0.018f),ground(x+dz*r*0.36f,z-dx*r*0.36f,0.024f),
                   Moss+i%3);
        if (i%24 || trail.road>0 || trail.footpath>0) continue;
        auto fork=ground(x+dx*0.62f,z+dz*0.62f,0.06f);
        floor.tube(ground(x,z,0.04f),fork,0.065f,0.043f,Bark,5);
        floor.tube(fork,ground(x+dx*1.1f,z+dz*1.1f,0.02f),0.042f,0.016f,BarkLight,5);
        floor.tube(fork,ground(x+dx*0.8f-dz*0.27f,z+dz*0.8f+dx*0.27f,0.08f),0.03f,0.01f,Bark,5);
    }
    for (const Tree& tree : trees) {
        if(tree.radius<0.44f || fabsf(tree.x)>58 || fabsf(tree.z-24)>62) continue;
        float x=tree.x,z=tree.z,r=tree.radius;
        for(int i=0;i<6;++i) {
            float a=i*XM_PI/3+x, dx=cosf(a)*r,dz=sinf(a)*r;
            auto knee=ground(x+dx*1.7f,z+dz*1.7f,r*0.52f);
            auto tip=ground(x+dx*3.6f,z+dz*3.6f,0.015f);
            auto high=ground(x+dx*0.43f,z+dz*0.43f,3.8f*r);
            floor.tube(high,knee,0.27f*r,0.42f*r,Bark);
            floor.tube(knee,tip,0.43f*r,0.055f,BarkLight);
            floor.quad(high,knee,ground(tip.x,tip.z,-0.05f),ground(x,z,-0.1f),Bark,
                       {-sinf(a),0,cosf(a)});
            if(i%2) continue;
            auto prev=ground(x,z,tree.height*0.63f);
            for(int j=0;j<=9;++j) {
                float t=j/9.f;
                auto p=ground(x+dx*2.7f+0.12f*sinf(j+x),z+dz*2.7f+0.12f*cosf(float(j)),
                              tree.height*(0.62f-0.47f*t));
                floor.tube(prev,p,0.032f,0.025f,Vine,4);
                float s=j%2 ? 0.21f:-0.21f;
                floor.quad(p,{p.x+s,p.y-0.09f,p.z+0.13f},{p.x+s,p.y-0.35f,p.z},
                           {p.x,p.y-0.15f,p.z-0.1f},j%3 ? Vine:Moss);
                prev=p;
            }
        }
    }
    if(!floor.vertices.empty()) meshes.push_back(floor.mesh(renderer));

    // Two wing quads per butterfly and one quad per airborne seed.
    constexpr int quads=butterflies*2+seeds;
    Detail sprites;
    for(int i=0;i<quads;++i) sprites.quad({},{},{},{},White);
    airborne=sprites.mesh(renderer);
    airborne.vertexBuffer=renderer.createDynamicBuffer(airborne.vertexCount*sizeof(Vertex));

    Detail cabin, blades, lamp, zone;
    cabin.tube({0,0,-2},{0,0,1.3f},0.84f,1.21f,Khaki,12);
    cabin.tube({0,0,1.3f},{0,-0.24f,2.7f},1.21f,0.54f,Glass,12);
    cabin.tube({0,1.19f,1.3f},{0,0.31f,2.73f},0.06f,0.05f,Black);
    cabin.tube({0,-0.73f,2.68f},{0,0.31f,2.73f},0.05f,0.05f,Black);
    cabin.tube({0,-0.71f,2.5f},{0,-0.98f,1.42f},0.34f,0.5f,Khaki);
    cabin.tube({0,0,-1.7f},{0,0.6f,-6.9f},0.57f,0.15f,Khaki);
    cabin.tube({0,0.5f,-6.8f},{0,1.95f,-7.3f},0.29f,0.12f,Khaki);
    cabin.tube({0,0,0},{0,1.65f,0},0.16f,0.10f,Black);
    for(float side : {-1.f,1.f}) {
        cabin.tube({side*1.12f,0.4f,1.32f},{side*0.52f,-0.12f,2.73f},0.047f,0.04f,Black);
        cabin.tube({side*1.21f,0,1.3f},{side*0.73f,0.94f,1.3f},0.07f,0.06f,Metal);
        for (int j=0;j<2;++j) {
            float z=-1.24f+j*1.12f;
            float w=side*(0.95f+j*0.12f);
            cabin.quad({w,0,z},{w+side*0.11f,0,z+0.93f},
                       {w-side*0.05f,0.61f,z+0.93f},{w-side*0.16f,0.61f,z},Glass,{side,0,0});
            cabin.tube({w,-0.05f,z},{w+side*0.11f,-0.05f,z+0.93f},0.047f,0.047f,Black);
        }
        cabin.tube({side*0.84f,0.46f,-1.14f},{side*0.84f,0.46f,-0.89f},0.09f,0.09f,side>0 ? Signal:Gold);
        cabin.tube({side,-1.44f,-2},{side,-1.44f,2},0.065f,0.065f,Metal);
        for(float z : {-1.f,1.f})
            cabin.tube({side,-1.44f,z},{side*0.5f,-0.4f,z},0.05f,0.05f,Black);
        cabin.tube({side*0.5f,0.85f,-1.1f},{side*0.5f,0.85f,0.8f},0.35f,0.35f,Metal);
        blades.tube({0,0,0},{side*5.9f,0,0},0.13f,0.07f,Black,4);
        blades.tube({0,0,0},{0,0,side*5.9f},0.13f,0.07f,Black,4);
    }
    helicopter=cabin.mesh(renderer);
    rotor=blades.mesh(renderer);
    lamp.tube({0,0,0},{0,0.39f,0},0.23f,0.18f,Signal);
    for(auto& v:lamp.vertices) v.normal={};
    beacon=lamp.mesh(renderer);
    auto ring=[&](float x,float z,float lift) {
        return ground(x+levelData.spawn.x,z+levelData.spawn.z,lift);
    };
    for(int i=0;i<32;++i) {
        float a=i*XM_2PI/32, b=a+0.15f;
        zone.quad(ring(3*cosf(a),3*sinf(a),0.06f),ring(3*cosf(b),3*sinf(b),0.06f),
                  ring(2.82f*cosf(b),2.82f*sinf(b),0.06f),ring(2.82f*cosf(a),2.82f*sinf(a),0.06f),Gold,{});
    }
    marker=zone.mesh(renderer);

    // Fictional first-person silhouette, authored in view space like the hands.
    Detail rifle;
    auto band=[&](float y,float nearZ,float farZ,float r,float end,int tint,int sides=12) {
        rifle.tube({0.24f,y,nearZ},{0.24f,y,farZ},r,end,tint,sides);
    };
    band(-0.233f,0.22f,0.49f,0.046f,0.072f,Khaki,8);
    band(-0.205f,0.36f,0.84f,0.059f,0.044f,Black,8);
    band(-0.21f,0.46f,0.91f,0.061f,0.047f,Canvas,8);
    for(int i=0;i<9;++i) {
        float z=0.56f+0.036f*i;
        band(-0.21f,z,z+0.014f,0.062f-0.001f*i,0.062f-0.001f*i,Khaki,8);
    }
    band(-0.2f,0.89f,1.21f,0.029f,0.025f,Metal);
    band(-0.2f,1.13f,1.53f,0.049f,0.049f,Black,24);
    for (float z:{1.15f,1.19f,1.47f}) band(-0.2f,z,z+0.017f,0.051f,0.051f,Rubber,24);
    band(-0.105f,0.39f,0.75f,0.044f,0.044f,Metal,24);
    for(float z:{0.48f,0.61f}) {
        rifle.tube({0.24f,-0.21f,z},{0.24f,-0.11f,z},0.033f,0.039f,Black);
        band(-0.105f,z-0.019f,z+0.019f,0.052f,0.052f,Black,24);
    }
    band(-0.105f,0.66f,0.82f,0.044f,0.077f,Black,24);
    band(-0.105f,0.345f,0.46f,0.069f,0.048f,Rubber,32);
    band(-0.105f,0.34f,0.38f,0.071f,0.071f,Black,32);
    band(-0.105f,0.338f,0.34f,0.056f,0.056f,Metal,32);
    band(-0.105f,0.336f,0.338f,0.052f,0.052f,Glass,32);
    rifle.tube({0.24f,-0.09f,0.54f},{0.24f,-0.035f,0.54f},0.03f,0.03f,Black,16);
    rifle.tube({0.24f,-0.048f,0.54f},{0.24f,-0.042f,0.54f},0.031f,0.031f,Gold,16);
    rifleModel=rifle.mesh(renderer);

    // Wrist-local glove and cuff. Keep the sleeve separate so the other hand
    // can reach out independently during interactions.
    Detail arm, hand, open;
    arm.tube({0,-0.31f,-0.56f},{0,0,0},0.088f,0.054f,Khaki,14);
    for(int i=1;i<=5;++i) {
        float z=-0.047f*i;
        float r=0.058f+i*0.003f;
        arm.tube({0,z*0.55f,z},{0,z*0.55f-0.007f,z-0.013f},r,r-0.003f,Khaki,14);
    }
    arm.tube({0,-0.04f,-0.075f},{0,-0.015f,-0.03f},0.073f,0.068f,Canvas,14);
    arm.tube({0,-0.016f,-0.03f},{0,0,0.014f},0.066f,0.06f,Black,14);
    sleeve=arm.mesh(renderer);
    for(auto* h : {&hand,&open}) {
        h->tube({0,0,0},{0,0.023f,0.088f},0.055f,0.051f,Rubber,12);
        h->tube({0,0.032f,0},{0,0.066f,0.085f},0.024f,0.032f,Black,10);
        for(int i=0;i<4;++i) {
            float x=(i-1.5f)*0.024f;
            float length=i==3 ? 0.06f:0.085f;
            XMFLOAT3 base{x,0.03f,0.074f}, mid{x,0.037f,0.111f};
            XMFLOAT3 tip{x,h==&open ? 0.043f:-0.02f,h==&open ? 0.09f+length:0.104f};
            h->tube(base,mid,0.015f,0.013f,Black);
            h->tube(mid,tip,0.013f,0.010f,Rubber);
        }
        h->tube({-0.032f,0,0.023f},{-0.061f,0.032f,0.082f},0.021f,0.017f,Rubber);
        h->tube({-0.061f,0.032f,0.082f},{-0.055f,0.046f,0.116f},0.017f,0.013f,Black);
    }
    glove=hand.mesh(renderer);
    reachingHand=open.mesh(renderer);
}

void Game::drawHands(float phase) {
    const auto right=XMMatrixRotationZ(-0.49f)*XMMatrixTranslation(0.275f,-0.281f,0.337f);
    renderer.drawIndexedWeapon(sleeve,right);
    renderer.drawIndexedWeapon(glove,right);
    float reach=consoleReach*consoleReach*(3-2*consoleReach);
    float action=sinf(XM_PI*takedownTime/0.65f);
    float reload=sinf(phase*XM_PI);
    float extension=std::max(action,reach);
    float tap=reach*sinf(9*shutdownProgress);
    float x=0.18f-0.245f*extension-0.13f*reload;
    float y=-0.295f+0.213f*extension+0.192f*reload+0.012f*tap;
    float z=0.393f+0.16f*extension+0.047f*tap+0.06f*reload;
    if (rifleSelected) {
        float support=(1-extension)*(1-reload);
        x+=0.012f*support;
        y+=0.01f*support;
        z+=0.19f*support;
    }
    auto left=XMMatrixRotationZ(-0.49f+0.71f*extension+0.62f*reload)*XMMatrixTranslation(x,y,z);
    auto forearm=XMMatrixRotationY(0.39f*extension)*left;
    renderer.drawIndexedWeapon(sleeve,forearm);
    // Mirror the wrist-local mesh so the thumbs face one another.
    renderer.drawIndexedWeapon(extension>0.1f || reload>0.2f ? reachingHand:glove,
                               XMMatrixScaling(-1,1,1)*left);
}

void Game::drawAirborne() {
    Detail batch;
    batch.vertices.reserve(airborne.vertexCount);
    batch.indices.reserve(airborne.indexCount);
    float t=static_cast<float>(windSeconds);
    using TextureGen::hash2;
    for(int i=0;i<butterflies+seeds;++i) {
        float a=t*(0.6f+floorf(hash2(i,71)*50)*0.02f)+i;
        float x=hash2(i,72)*39-26+1.6f*sinf(a);
        float z=hash2(i,73)*32-8+1.5f*cosf(a*0.5f);
        float y=heightmap.heightAt(x,z)+0.91f+hash2(i,74)*1.5f+0.39f*sinf(a*2);
        if(i<butterflies) {
            for(float side : {-1.f,1.f}) {
                float flap=0.95f*sinf(36*t+i);
                float dx=0.081f*side*cosf(flap),dy=0.081f*sinf(flap);
                batch.quad({x,y,z-0.026f},{x+dx,y+dy,z-0.043f},{x+dx*0.88f,y+dy,z+0.065f},
                           {x,y,z+0.024f},i%3 ? Blue:Gold,{});
            }
        } else {
            float r=0.007f+hash2(i,75)*0.006f;
            batch.quad({x-r,y,z},{x,y+r,z+r},{x+r,y,z},{x,y-r,z-r},White,{});
        }
    }
    renderer.updateDynamicBuffer(airborne.vertexBuffer.Get(),batch.vertices.data(),batch.vertices.size()*sizeof(Vertex));
    renderer.drawIndexed(airborne,XMMatrixIdentity());
}

WorldPoint Game::aircraftPosition() const {
    float a=alarmTime-arrivalTime;
    float travel=std::clamp((fabsf(a)-1)/8,0.f,1.5f);
    // Climb vertically before clearing the gap between the tree crowns.
    return {-a*travel*travel*5,heightmap.heightAt(0,18)+1.55f+52*travel*travel,18};
}

void Game::drawArrival() {
    if(extracting) renderer.drawIndexed(marker,XMMatrixIdentity());
    if(!alarmRaised || alarmTime>arrivalTime+8) return;
    if(fmodf(alarmTime,1)<0.6f)
        renderer.drawIndexed(beacon,XMMatrixTranslation(3.2f,heightmap.heightAt(0,26)+2.4f,26));
    auto p=aircraftPosition();
    auto pose=XMMatrixRotationY(-XM_PIDIV2)*XMMatrixTranslation(p.x,p.y,p.z);
    renderer.drawIndexed(helicopter,pose);
    renderer.drawIndexed(rotor,XMMatrixRotationY(32*alarmTime)*XMMatrixTranslation(0,1.65f,0)*pose);
}
