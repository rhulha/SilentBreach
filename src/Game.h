#pragma once
#include "Renderer.h"
#include "Camera.h"
#include "Input.h"
#include "ScreenCapture.h"
#include "Heightmap.h"
#include "TextureGen.h"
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

class Game {
public:
    Game(Renderer& renderer);
    ~Game();

    void update(float dt, const Input& input);
    void render();

private:
    void createTerrain();
    void createTrees();
    void createSky();
    Mesh buildMesh(const std::vector<Vertex>& verts,
                   const std::vector<uint32_t>& indices,
                   Texture texture);

    Renderer& renderer;
    Camera camera;
    ScreenCapture screenCapture;
    Heightmap heightmap;
    std::vector<Mesh> meshes;
    std::vector<Tree> trees;

    const float eyeHeight = 1.7f;
    const float treeRadius = 1.4f;
};
