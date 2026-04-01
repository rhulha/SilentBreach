#include "Game.h"
#include "TextureGen.h"
#include <fstream>

inline void GameLogToFile(const char* msg) {
    std::ofstream log("DirectXFPS_game.log", std::ios::app);
    log << msg << std::endl;
    log.flush();
}

Game::Game(Renderer& r) : renderer(r) {
    GameLogToFile("Game constructor: start");
    camera.setAspectRatio(16.0f / 9.0f);
    GameLogToFile("Game constructor: camera ready");

    createRoom();
    GameLogToFile("Game constructor: room created");
    renderer.finishInitialization();
    GameLogToFile("Game constructor: renderer finalized");
}

Game::~Game() {
}

void Game::update(float dt, const Input& input) {
    GameLogToFile("update: start");
    float forward = 0, right = 0;
    if (input.isKeyPressed('W')) forward += 1;
    if (input.isKeyPressed('S')) forward -= 1;
    if (input.isKeyPressed('A')) right -= 1;
    if (input.isKeyPressed('D')) right += 1;

    camera.move(forward, right, dt);
    camera.rotate(-(float)input.getMouseDeltaY(), -(float)input.getMouseDeltaX());

    screenCapture.update(dt);
    GameLogToFile("update: done");
}

void Game::render() {
    GameLogToFile("render: beginFrame");
    renderer.beginFrame();
    GameLogToFile("render: clear");
    renderer.clear(0.1f, 0.1f, 0.15f, 1.0f);

    GameLogToFile("render: getMatrices");
    XMMATRIX view = camera.getViewMatrix();
    XMMATRIX proj = camera.getProjectionMatrix();
    GameLogToFile("render: updateConstantBuffer");
    renderer.updateConstantBuffer(view, proj);

    GameLogToFile("render: drawing faces");
    for (int i = 0; i < 6; i++) {
        if (faces[i].vertexBuffer) {
            renderer.drawIndexed(faces[i].vertexBuffer, faces[i].indexBuffer,
                                faces[i].indexCount, faces[i].textureSRV);
        }
    }

    std::string captureFilename;
    if (screenCapture.takePendingCapture(captureFilename)) {
        GameLogToFile("render: capturing frame");
        renderer.captureCurrentFrame(captureFilename);
    }

    GameLogToFile("render: endFrame");
    renderer.endFrame();
    GameLogToFile("render: done");
}

void Game::createRoom() {
    GameLogToFile("createRoom: start");
    const float w = 5.0f, h = 2.0f, d = 5.0f;

    XMVECTOR p1 = XMVectorSet(-w, 0, -d, 1);
    XMVECTOR p2 = XMVectorSet(w, 0, -d, 1);
    XMVECTOR p3 = XMVectorSet(w, 0, d, 1);
    XMVECTOR p4 = XMVectorSet(-w, 0, d, 1);

    XMVECTOR p5 = XMVectorSet(-w, h, -d, 1);
    XMVECTOR p6 = XMVectorSet(w, h, -d, 1);
    XMVECTOR p7 = XMVectorSet(w, h, d, 1);
    XMVECTOR p8 = XMVectorSet(-w, h, d, 1);

    GameLogToFile("createRoom: creating FLOOR");
    createFace(p1, p2, p3, p4, FLOOR);
    GameLogToFile("createRoom: FLOOR created");
    createFace(p8, p7, p6, p5, CEILING);
    GameLogToFile("createRoom: CEILING created");
    createFace(p5, p6, p2, p1, WALL1);
    GameLogToFile("createRoom: WALL1 created");
    createFace(p4, p3, p7, p8, WALL2);
    GameLogToFile("createRoom: WALL2 created");
    createFace(p1, p4, p8, p5, WALL3);
    GameLogToFile("createRoom: WALL3 created");
    createFace(p2, p3, p7, p6, WALL4);
    GameLogToFile("createRoom: WALL4 created");
}

void Game::createFace(const XMVECTOR& p1, const XMVECTOR& p2,
                      const XMVECTOR& p3, const XMVECTOR& p4, uint32_t texType) {
    GameLogToFile("createFace: start");
    int faceIdx = texType;
    RoomFace& face = faces[faceIdx];

    GameLogToFile("createFace: creating vertices");
    Vertex verts[] = {
        {XMFLOAT3(XMVectorGetX(p1), XMVectorGetY(p1), XMVectorGetZ(p1)), XMFLOAT2(0, 1)},
        {XMFLOAT3(XMVectorGetX(p2), XMVectorGetY(p2), XMVectorGetZ(p2)), XMFLOAT2(1, 1)},
        {XMFLOAT3(XMVectorGetX(p3), XMVectorGetY(p3), XMVectorGetZ(p3)), XMFLOAT2(1, 0)},
        {XMFLOAT3(XMVectorGetX(p4), XMVectorGetY(p4), XMVectorGetZ(p4)), XMFLOAT2(0, 0)},
    };

    uint32_t indices[] = {0, 1, 2, 0, 2, 3};

    GameLogToFile("createFace: creating vertex buffer");
    face.vertexBuffer = renderer.createVertexBuffer(verts, sizeof(verts)).Detach();
    GameLogToFile("createFace: vertex buffer created");

    face.indexBuffer = renderer.createIndexBuffer(indices, sizeof(indices)).Detach();
    GameLogToFile("createFace: index buffer created");
    face.indexCount = 6;

    GameLogToFile("createFace: generating texture");
    Texture texture;
    if (texType == FLOOR) {
        texture = TextureGen::generateCheckerboard(64, 0xFF000000, 0xFFFFFFFF);
    } else if (texType == CEILING) {
        texture = TextureGen::generateSolid(64, 0xFF888888);
    } else {
        texture = TextureGen::generateBrick(64);
    }

    GameLogToFile("createFace: creating GPU texture");
    face.texture = renderer.createTexture(texture.data.data(), texture.width, texture.height).Detach();
    GameLogToFile("createFace: texture created, creating SRV");
    face.textureSRV = renderer.createTextureSRV(face.texture);
    GameLogToFile("createFace: done");
}
