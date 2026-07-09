#pragma once
#include "Renderer.h"
#include "Camera.h"
#include "Input.h"
#include "ScreenCapture.h"
#include "Heightmap.h"
#include "TextureGen.h"
#include "Audio.h"
#include "ModelLoader.h"
#include <directxmath.h>
#include <vector>

using namespace DirectX;

struct Mesh {
    ID3D12Resource* vertexBuffer = nullptr;
    ID3D12Resource* indexBuffer = nullptr;
    ID3D12Resource* texture = nullptr;
    D3D12_GPU_DESCRIPTOR_HANDLE textureSRV{};
    uint32_t indexCount = 0;
    uint32_t vertexCount = 0;
};

struct Tree {
    float x, z;
};

struct Enemy {
    float x, z;    // world position on the terrain
    float yaw;     // facing (radians); model forward is +Z at yaw 0
    int health = 100;
    float fallTime = 0.0f; // advances once dead, drives the fall-over animation
};

class Game {
public:
    Game(Renderer& renderer);
    ~Game();

    void update(float dt, const Input& input);
    void render();

private:
    void createTerrain();
    void createTrees();
    void createEnemies();
    void createSky();
    void createWeapon();
    void createHud();
    void updateEnemySkinning();
    void drawHudText();
    Mesh buildMesh(const std::vector<Vertex>& verts,
                   const std::vector<uint32_t>& indices,
                   Texture texture);

    Renderer& renderer;
    Camera camera;
    ScreenCapture screenCapture;
    Audio audio;
    Heightmap heightmap;
    std::vector<Mesh> meshes; // static world geometry (terrain, sky), identity model

    std::vector<Tree> trees;
    std::vector<std::vector<Mesh>> treeKinds; // parts of each loaded tree GLB, reused per instance
    std::vector<int> treeKindIndex;           // which kind each instance draws
    std::vector<XMFLOAT4X4> treeInstances;    // per-tree model matrices

    std::vector<Mesh> enemyParts;          // skinned meshes, re-posed into dynamic VBs each frame
    std::vector<Enemy> enemies;            // per-enemy AI state
    SkinnedModel enemyModel;               // source geometry + skeleton + animations
    int enemyAnimIndex = -1;
    float enemyAnimTime = 0.0f;
    float enemyScale = 1.0f, enemyCx = 0.0f, enemyCz = 0.0f, enemyMinY = 0.0f;
    const float enemySpeed = 3.0f;
    const float enemyStopDistance = 2.5f;
    const int shotDamage = 34;             // 3 body shots with the pistol
    const float enemyHitRadius = 0.45f;    // body capsule radius
    const float enemyFallDuration = 0.7f;

    Mesh weaponMesh;
    Mesh flashMesh;
    std::vector<Mesh> hudMeshes;
    Mesh hudText;
    float fireCooldown = 0.0f;
    float recoilTime = 0.0f;
    float flashTime = 0.0f;

    int health = 100;
    int magAmmo = 12;
    int reserveAmmo = 48;
    float reloadTime = 0.0f;

    float verticalVelocity = 0.0f;
    bool onGround = true;

    const float eyeHeight = 1.7f;
    const float jumpSpeed = 6.0f;
    const float gravity = 18.0f;
    const float treeRadius = 1.4f;
    const float fireRate = 0.18f;
    const float recoilDuration = 0.12f;
    const float flashDuration = 0.05f;
    const int magSize = 12;
    const float reloadDuration = 1.1f;
    static const int kHudMaxQuads = 16;
};
