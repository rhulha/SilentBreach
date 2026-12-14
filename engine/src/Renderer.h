#pragma once
#include <d3d12.h>
#include <dxgi1_6.h>
#include <directxmath.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <cstdint>

using Microsoft::WRL::ComPtr;
using namespace DirectX;

struct Vertex {
    XMFLOAT3 position;
    XMFLOAT2 uv;
    // Zero-length normal (the default when brace-initialized without one)
    // means "unlit": the pixel shader skips sun/ambient shading for it.
    XMFLOAT3 normal = {0.0f, 0.0f, 0.0f};
};

struct ConstantBuffer {
    XMMATRIX view;
    XMMATRIX projection;
    XMMATRIX lightViewProjection = XMMatrixIdentity();
    XMFLOAT4 sunDirection = {};
};

// Four consecutive SRVs plus per-draw glTF factors. Zero normal scale
// and occlusion strength disable the corresponding texture lookups.
struct Material {
    D3D12_GPU_DESCRIPTOR_HANDLE textures{};
    XMFLOAT4 baseColor = {1,1,1,1};
    XMFLOAT4 surface = {0, 0.88f, 0, 0}; // normal scale, roughness, metallic, AO strength
};

struct Mesh;

// Per-batch tip displacement in local units. V runs from 1 at the
// attachment point to 0 at the tip. A zero bend leaves geometry rigid.
struct WindMotion {
    float seconds = 0, bend = 0, flutter = 0, lift = 0;
};

class Renderer {
public:
    Renderer(int width, int height, HWND hwnd);
    ~Renderer();

    void finishInitialization();
    enum class ShadowLayer { Static, Dynamic };
    // Resize only between frames, after the previous submission has completed.
    void resize(int width, int height);
    int getWidth() const { return width; }
    int getHeight() const { return height; }
    void beginFrame();
    void beginShadowPass(ShadowLayer layer);
    void endShadowPass(ShadowLayer layer);
    void beginColorPass();
    void endFrame(bool vsync);
    void clear(float r, float g, float b, float a);

    ID3D12Device2* getDevice() { return device.Get(); }
    ID3D12GraphicsCommandList* getCommandList() { return commandList.Get(); }

    ComPtr<ID3D12Resource> createVertexBuffer(const void* data, size_t size);
    ComPtr<ID3D12Resource> createIndexBuffer(const void* data, size_t size);
    enum class MipMode { None, Color, Cutout };
    ComPtr<ID3D12Resource> createTexture(const uint32_t* data, int width, int height,
                                         MipMode mode = MipMode::Color);

    // CPU-writable buffer for data rebuilt every frame (e.g. HUD text).
    ComPtr<ID3D12Resource> createDynamicBuffer(size_t byteSize);
    void updateDynamicBuffer(ID3D12Resource* buffer, const void* data, size_t size);

    Material createMaterial(ID3D12Resource* base, ID3D12Resource* normal = nullptr,
                            ID3D12Resource* metallicRoughness = nullptr, ID3D12Resource* occlusion = nullptr);
    void updateConstantBuffer(const XMMATRIX& view, const XMMATRIX& projection,
                              const XMMATRIX& lightViewProjection, const XMVECTOR& sunDirection);
    void updateWeaponConstantBuffer(const XMMATRIX& view, const XMMATRIX& projection);
    void updateHudConstantBuffer(float scaleX, float scaleY);
    void captureCurrentFrame(const std::string& filename);

    void drawIndexed(
        ID3D12Resource* vertexBuffer,
        ID3D12Resource* indexBuffer,
        uint32_t indexCount,
        uint32_t vertexCount,
        const Material& material,
        const XMMATRIX& model
    );

    // Slot 1 holds one row-major world matrix per instance.
    void beginInstances(ID3D12Resource* transforms);
    void drawInstances(const Mesh& mesh, uint32_t first, uint32_t count, WindMotion wind = {});
    void endInstances();

    // Draws using the weapon constant buffer (view-space) so the mesh stays
    // fixed relative to the camera, like a first-person weapon.
    void drawIndexedWeapon(
        ID3D12Resource* vertexBuffer,
        ID3D12Resource* indexBuffer,
        uint32_t indexCount,
        uint32_t vertexCount,
        const Material& material
    );

    // The HUD projection fits reference coordinates to the current aspect ratio.
    void drawIndexedHud(
        ID3D12Resource* vertexBuffer,
        ID3D12Resource* indexBuffer,
        uint32_t indexCount,
        uint32_t vertexCount,
        const Material& material
    );

private:
    struct PendingCapture {
        ComPtr<ID3D12Resource> readbackBuffer;
        std::string filename;
        UINT rowPitch = 0;
        UINT width = 0;
        UINT height = 0;
    };

    ComPtr<ID3D12Resource> createBuffer(const void* data, size_t size, D3D12_RESOURCE_STATES finalState);
    void flushPendingCaptures();
    static void saveReadbackAsBmp(const PendingCapture& capture, const void* pixelData);
    void createDevice();
    void createSwapChain(HWND hwnd);
    void createRenderTargets();
    void createDepthBuffer();
    void createShadowMaps();
    static constexpr int shadowWidth = 4096, shadowHeight = 2048;
    ComPtr<ID3D12Resource> shadowMaps[2];
    D3D12_CPU_DESCRIPTOR_HANDLE shadowDsv[2] = {};
    D3D12_GPU_DESCRIPTOR_HANDLE shadowSrvs = {};
    ComPtr<ID3D12PipelineState> shadowPipeline;
    ComPtr<ID3DBlob> shadowVS, shadowPS;
    void createCommandList();
    void createRootSignature();
    void createPipelineState();
    void compileShaders();

    ComPtr<ID3D12Device2> device;
    ComPtr<ID3D12CommandQueue> commandQueue;
    ComPtr<IDXGISwapChain4> swapChain;
    ComPtr<ID3D12DescriptorHeap> rtvHeap, dsvHeap, srvHeap;
    ComPtr<ID3D12Resource> renderTargets[2];
    ComPtr<ID3D12Resource> depthBuffer;
    ComPtr<ID3D12CommandAllocator> commandAllocator;
    ComPtr<ID3D12GraphicsCommandList> commandList;
    ComPtr<ID3D12RootSignature> rootSignature;
    ComPtr<ID3D12PipelineState> pipelineState, instancePipeline, shadowInstancePipeline;
    ComPtr<ID3DBlob> instanceVS, shadowInstanceVS;
    bool shadowPass = false;
    ComPtr<ID3D12Resource> constantBuffer;
    ComPtr<ID3D12Resource> weaponConstantBuffer;
    ComPtr<ID3D12Resource> hudConstantBuffer;

    ComPtr<ID3DBlob> vsBlob, psBlob;

    ComPtr<ID3D12Fence> fence;
    uint64_t fenceValue = 0;
    std::vector<ComPtr<ID3D12Resource>> uploadBuffers;
    std::vector<PendingCapture> pendingCaptures;

    int width, height;
    int frameIndex = 0;
    uint32_t rtvDescriptorSize = 0;
    ComPtr<ID3D12Resource> whiteMap;
    uint32_t srvDescriptorSize = 0;
    uint32_t nextSrvIndex = 1;
};
