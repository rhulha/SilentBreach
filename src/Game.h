#pragma once
#include "Renderer.h"
#include "Camera.h"
#include "Input.h"
#include "ScreenCapture.h"
#include <directxmath.h>

using namespace DirectX;

struct RoomFace {
    ID3D12Resource* vertexBuffer = nullptr;
    ID3D12Resource* indexBuffer = nullptr;
    ID3D12Resource* texture = nullptr;
    D3D12_GPU_DESCRIPTOR_HANDLE textureSRV;
    uint32_t indexCount = 0;
};

class Game {
public:
    Game(Renderer& renderer);
    ~Game();

    void update(float dt, const Input& input);
    void render();

private:
    void createRoom();
    void createFace(
        const XMVECTOR& p1, const XMVECTOR& p2,
        const XMVECTOR& p3, const XMVECTOR& p4,
        uint32_t textureType
    );

    Renderer& renderer;
    Camera camera;
    ScreenCapture screenCapture;
    RoomFace faces[6];

    enum TextureType { FLOOR, CEILING, WALL1, WALL2, WALL3, WALL4 };
};
