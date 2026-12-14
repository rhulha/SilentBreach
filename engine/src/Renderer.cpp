#include "Renderer.h"
#include "Mesh.h"
#include <d3dcompiler.h>
#include <stdexcept>
#include <cstring>
#include <windows.h>
#include <fstream>
#include <algorithm>

inline void LogToFile(const char* msg) {
    std::ofstream log("DirectXFPS_renderer.log", std::ios::app);
    log << msg << std::endl;
    log.flush();
}

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxguid.lib")

Renderer::Renderer(int w, int h, HWND hwnd) : width(w), height(h) {
    LogToFile("Renderer constructor: start");
    createDevice();
    LogToFile("Renderer constructor: device created");
    createSwapChain(hwnd);
    LogToFile("Renderer constructor: swapchain created");
    createRenderTargets();
    LogToFile("Renderer constructor: render targets created");
    createDepthBuffer();
    LogToFile("Renderer constructor: depth buffer created");
    createCommandList();
    LogToFile("Renderer constructor: command list created");
    createShadowMaps();
    createRootSignature();
    LogToFile("Renderer constructor: root signature created");
    compileShaders();
    LogToFile("Renderer constructor: shaders compiled");
    createPipelineState();
    LogToFile("Renderer constructor: pipeline state created");

    // The newly created command list is already open for uploads.
    LogToFile("Renderer constructor: done");
}

Renderer::~Renderer() {
    if (fence) {
        commandAllocator.Reset();
        commandList.Reset();
        pipelineState.Reset();
        rootSignature.Reset();
        rtvHeap.Reset();
        dsvHeap.Reset();
        srvHeap.Reset();
        for (auto& rt : renderTargets) rt.Reset();
        depthBuffer.Reset();
        constantBuffer.Reset();
        fence.Reset();
        swapChain.Reset();
        commandQueue.Reset();
        device.Reset();
    }
}

void Renderer::createDevice() {
    LogToFile("createDevice: start");

    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        LogToFile("ERROR: Failed to create DXGI factory");
        throw std::runtime_error("Failed to create DXGI factory");
    }

    LogToFile("createDevice: factory created");

    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(factory->EnumAdapters1(0, &adapter))) {
        LogToFile("WARNING: No adapter found, using nullptr");
        adapter = nullptr;
    }

    LogToFile("createDevice: about to create device");

    HRESULT hr = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
    if (FAILED(hr)) {
        char msg[256];
        sprintf_s(msg, "ERROR: Failed to create D3D12 device: 0x%08X", hr);
        LogToFile(msg);
        throw std::runtime_error("Failed to create D3D12 device");
    }

    LogToFile("createDevice: device created");

    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&commandQueue));

    LogToFile("createDevice: command queue created");
}

void Renderer::createSwapChain(HWND hwnd) {
    ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        throw std::runtime_error("Cannot create swap chain factory");

    DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
    swapChainDesc.Width = width;
    swapChainDesc.Height = height;
    swapChainDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.BufferCount = 2;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    ComPtr<IDXGISwapChain1> tempSwapChain;
    if (FAILED(factory->CreateSwapChainForHwnd(commandQueue.Get(), hwnd, &swapChainDesc,
            nullptr, nullptr, &tempSwapChain)) || FAILED(tempSwapChain.As(&swapChain)))
        throw std::runtime_error("Cannot create swap chain");
    // Window owns Alt+Enter. Do not let DXGI enter exclusive fullscreen.
    if (FAILED(factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER)))
        throw std::runtime_error("Cannot configure window association");

    frameIndex = swapChain->GetCurrentBackBufferIndex();
}

void Renderer::resize(int w, int h) {
    if (w <= 0 || h <= 0 || (w == width && h == height)) return;

    // endFrame and finishInitialization already wait for the queue fence.
    // Release every back buffer, but keep the descriptor heaps: the other
    // two DSV slots still refer to the fixed-size shadow maps.
    for (auto& target : renderTargets) target.Reset();
    depthBuffer.Reset();
    if (FAILED(swapChain->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0)))
        throw std::runtime_error("Cannot resize swap chain");
    width = w;
    height = h;
    frameIndex = swapChain->GetCurrentBackBufferIndex();
    createRenderTargets();
    createDepthBuffer();
}

void Renderer::createRenderTargets() {
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    desc.NumDescriptors = 2;
    if (!rtvHeap && FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&rtvHeap))))
        throw std::runtime_error("Cannot create render target heap");

    rtvDescriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (int i = 0; i < 2; i++) {
        if (FAILED(swapChain->GetBuffer(i, IID_PPV_ARGS(&renderTargets[i]))))
            throw std::runtime_error("Cannot acquire swap chain buffer");
        device->CreateRenderTargetView(renderTargets[i].Get(), nullptr, rtvHandle);
        rtvHandle.ptr += rtvDescriptorSize;
    }
}

void Renderer::createDepthBuffer() {
    D3D12_RESOURCE_DESC depthDesc = {};
    depthDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depthDesc.Width = width;
    depthDesc.Height = height;
    depthDesc.DepthOrArraySize = 1;
    depthDesc.MipLevels = 1;
    depthDesc.Format = DXGI_FORMAT_D32_FLOAT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clearValue = {DXGI_FORMAT_D32_FLOAT, {1.0f, 0}};

    D3D12_HEAP_PROPERTIES heapProps = {D3D12_HEAP_TYPE_DEFAULT};
    if (FAILED(device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &depthDesc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue, IID_PPV_ARGS(&depthBuffer))))
        throw std::runtime_error("Cannot allocate screen depth buffer");

    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
    dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.NumDescriptors = 3;
    if (!dsvHeap && FAILED(device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&dsvHeap))))
        throw std::runtime_error("Cannot create depth descriptor heap");

    device->CreateDepthStencilView(depthBuffer.Get(), nullptr, dsvHeap->GetCPUDescriptorHandleForHeapStart());
}

void Renderer::createCommandList() {
    LogToFile("createCommandList: start");

    HRESULT hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&commandAllocator));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateCommandAllocator failed");
        throw std::runtime_error("CreateCommandAllocator failed");
    }
    LogToFile("createCommandList: command allocator created");

    hr = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, commandAllocator.Get(), nullptr,
                              IID_PPV_ARGS(&commandList));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateCommandList failed");
        throw std::runtime_error("CreateCommandList failed");
    }
    LogToFile("createCommandList: command list created");

    hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateFence failed");
        throw std::runtime_error("CreateFence failed");
    }
    LogToFile("createCommandList: fence created");
    fenceValue = 1;

    D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
    srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvHeapDesc.NumDescriptors = 5 + 256*4; // three CBVs, two shadow maps, 256 materials
    srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&srvHeap));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateDescriptorHeap for SRV failed");
        throw std::runtime_error("CreateDescriptorHeap for SRV failed");
    }
    LogToFile("createCommandList: SRV heap created");

    srvDescriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    LogToFile("createCommandList: SRV descriptor size obtained");

    D3D12_RESOURCE_DESC cbDesc = {};
    cbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    cbDesc.Width = (sizeof(ConstantBuffer) + 255) & ~255ull;
    cbDesc.Height = 1;
    cbDesc.DepthOrArraySize = 1;
    cbDesc.MipLevels = 1;
    cbDesc.Format = DXGI_FORMAT_UNKNOWN;
    cbDesc.SampleDesc.Count = 1;
    cbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    D3D12_HEAP_PROPERTIES heapProps = {};
    heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
    heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProps.CreationNodeMask = 1;
    heapProps.VisibleNodeMask = 1;

    hr = device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &cbDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&constantBuffer));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateCommittedResource for constant buffer failed");
        throw std::runtime_error("CreateCommittedResource for constant buffer failed");
    }

    D3D12_CONSTANT_BUFFER_VIEW_DESC cbvDesc = {};
    cbvDesc.BufferLocation = constantBuffer->GetGPUVirtualAddress();
    cbvDesc.SizeInBytes = static_cast<UINT>(cbDesc.Width);

    D3D12_CPU_DESCRIPTOR_HANDLE srvCpuHandle = srvHeap->GetCPUDescriptorHandleForHeapStart();
    device->CreateConstantBufferView(&cbvDesc, srvCpuHandle);
    LogToFile("createCommandList: constant buffer created");

    // Second constant buffer (heap slot 1) for view-space weapon rendering.
    hr = device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &cbDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&weaponConstantBuffer));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateCommittedResource for weapon constant buffer failed");
        throw std::runtime_error("CreateCommittedResource for weapon constant buffer failed");
    }

    D3D12_CONSTANT_BUFFER_VIEW_DESC weaponCbvDesc = {};
    weaponCbvDesc.BufferLocation = weaponConstantBuffer->GetGPUVirtualAddress();
    weaponCbvDesc.SizeInBytes = static_cast<UINT>(cbDesc.Width);

    D3D12_CPU_DESCRIPTOR_HANDLE weaponCpuHandle = srvCpuHandle;
    weaponCpuHandle.ptr += srvDescriptorSize;
    device->CreateConstantBufferView(&weaponCbvDesc, weaponCpuHandle);

    // Third constant buffer (heap slot 2) for the screen-space HUD.
    hr = device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &cbDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&hudConstantBuffer));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateCommittedResource for HUD constant buffer failed");
        throw std::runtime_error("CreateCommittedResource for HUD constant buffer failed");
    }

    D3D12_CONSTANT_BUFFER_VIEW_DESC hudCbvDesc = {};
    hudCbvDesc.BufferLocation = hudConstantBuffer->GetGPUVirtualAddress();
    hudCbvDesc.SizeInBytes = static_cast<UINT>(cbDesc.Width);

    D3D12_CPU_DESCRIPTOR_HANDLE hudCpuHandle = srvCpuHandle;
    hudCpuHandle.ptr += 2 * srvDescriptorSize;
    device->CreateConstantBufferView(&hudCbvDesc, hudCpuHandle);
    nextSrvIndex = 3; // slots 0, 1, 2 are the three constant buffer views

    LogToFile("createCommandList: weapon/HUD constant buffers created");
    LogToFile("createCommandList: done");
}

void Renderer::createShadowMaps() {
    D3D12_RESOURCE_DESC desc = depthBuffer->GetDesc();
    desc.Width = shadowWidth;
    desc.Height = shadowHeight;
    desc.Format = DXGI_FORMAT_R32_TYPELESS;
    D3D12_CLEAR_VALUE clear = {};
    clear.Format = DXGI_FORMAT_D32_FLOAT;
    clear.DepthStencil.Depth = 1.0f;
    D3D12_HEAP_PROPERTIES heap = {D3D12_HEAP_TYPE_DEFAULT};
    D3D12_DEPTH_STENCIL_VIEW_DESC dsv = {};
    dsv.Format = clear.Format;
    dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;

    shadowSrvs = srvHeap->GetGPUDescriptorHandleForHeapStart();
    shadowSrvs.ptr += nextSrvIndex * srvDescriptorSize;
    for (UINT i = 0; i < 2; ++i) {
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&shadowMaps[i]))))
            throw std::runtime_error("Cannot allocate directional shadow map");
        shadowDsv[i] = dsvHeap->GetCPUDescriptorHandleForHeapStart();
        shadowDsv[i].ptr += (i + 1) * device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        device->CreateDepthStencilView(shadowMaps[i].Get(), &dsv, shadowDsv[i]);
        auto handle = srvHeap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += nextSrvIndex++ * srvDescriptorSize;
        device->CreateShaderResourceView(shadowMaps[i].Get(), &srv, handle);
    }
}

void Renderer::createRootSignature() {
    D3D12_DESCRIPTOR_RANGE ranges[3] = {};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    ranges[0].NumDescriptors = 1;
    ranges[0].BaseShaderRegister = 0;

    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[1].NumDescriptors = 4;
    ranges[1].BaseShaderRegister = 0;

    ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[2].NumDescriptors = 2;
    ranges[2].BaseShaderRegister = 4;

    D3D12_ROOT_PARAMETER params[5] = {};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 1;
    params[0].DescriptorTable.pDescriptorRanges = &ranges[0];
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &ranges[1];
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    // b1 holds a model matrix, or wind parameters when slot 1 supplies matrices.
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[2].Constants.ShaderRegister = 1;
    params[2].Constants.RegisterSpace = 0;
    params[2].Constants.Num32BitValues = 16;
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

    params[3] = params[1];
    params[3].DescriptorTable.pDescriptorRanges = &ranges[2];

    params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[4].Constants = {2, 0, 8};
    params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC samplers[2] = {};
    auto& sampler = samplers[0];
    sampler.Filter = D3D12_FILTER_ANISOTROPIC;
    sampler.MaxAnisotropy = 8;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.MinLOD = 0;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    auto& comparison = samplers[1];
    comparison = sampler;
    comparison.ShaderRegister = 1;
    comparison.MaxAnisotropy = 1;
    comparison.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    comparison.AddressU = comparison.AddressV = comparison.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    comparison.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    comparison.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    D3D12_ROOT_SIGNATURE_DESC desc = {};
    desc.NumParameters = 5;
    desc.pParameters = params;
    desc.NumStaticSamplers = 2;
    desc.pStaticSamplers = samplers;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> sigBlob, errorBlob;
    if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errorBlob)))
        throw std::runtime_error(errorBlob ? static_cast<const char*>(errorBlob->GetBufferPointer()) : "Invalid root signature");
    if (FAILED(device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(),
                                IID_PPV_ARGS(&rootSignature))))
        throw std::runtime_error("Cannot create root signature");
}

void Renderer::compileShaders() {
    ComPtr<ID3DBlob> errorBlob;

    const std::string shared = R"(
cbuffer MatrixBuffer : register(b0) {
    float4x4 view;
    float4x4 projection;
    float4x4 lightViewProjection;
    float4 sunDirection;
};

struct VS_OUTPUT {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float3 normal : NORMAL;     // world space; zero length = draw unlit
    float viewDist : TEXCOORD1; // view-space depth, drives the distance fog
    float4 lightPos : TEXCOORD2;
    float3 worldPos : TEXCOORD3;
    float3 toEye : TEXCOORD4;
};
)";
    const std::string vsCode = shared + R"(
#ifdef INSTANCED
cbuffer MotionBuffer : register(b1) {
    float timeSeconds;
    float bend;
    float flutter;
    float lift;
};
#else
cbuffer ModelBuffer : register(b1) {
    float4x4 model;
};
#endif

struct VS_INPUT {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float3 normal : NORMAL;
#ifdef INSTANCED
    float4 row0 : INSTANCE0;
    float4 row1 : INSTANCE1;
    float4 row2 : INSTANCE2;
    float4 row3 : INSTANCE3;
#endif
};

float4x4 worldMatrix(VS_INPUT input) {
#ifdef INSTANCED
    return float4x4(input.row0, input.row1, input.row2, input.row3);
#else
    return model;
#endif
}

// Both passes evaluate the same field in undeformed world coordinates.
// Wind travels along +X/+Z. Nearby plants share gusts, while shorter waves
// break up the motion across individual branches and blades.
float4 worldPosition(VS_INPUT input, float4x4 world, out float3 tilt) {
    float4 pos = mul(float4(input.position, 1), world);
    tilt = 0;
#ifdef INSTANCED
    if (bend > 0) {
        const float2 wind = float2(0.8, 0.6);
        const float2 crosswind = float2(-0.6, 0.8);
        float along = dot(pos.xz, wind);
        float across = dot(pos.xz, crosswind);
        float t = timeSeconds;
        float gust = 0.62 + 0.23*sin(0.83*t - 0.18*along + 0.08*across)
                          + 0.15*sin(1.37*t - 0.27*along - 0.15*across);
        float tip = saturate(1.0 - input.uv.y);
        float sway = sin(2.31*t - 0.49*along + 0.21*across - 0.7*tip);
        float ripple = sin(6.17*t - 1.65*along + 0.93*across + pos.y*0.73);
        float push = gust * (0.50 + 0.62*sway + flutter*ripple);
        float twist = gust * (0.28*sin(1.79*t - 0.38*along + across*0.32) + 0.1*ripple);
        float2 offset = wind*push + crosswind*twist;
        float vertical = lift*gust*(0.6*sway + 0.4*ripple) - 0.5*bend*dot(offset, offset);
        // The quadratic profile fixes roots and bends the outer half most.
        float scale = length(world[1].xyz);
        pos.xyz += float3(offset.x, vertical, offset.y) * (scale*bend*tip*tip);
        tilt.xz = -offset * (tip*bend*0.6);
    }
#endif
    return pos;
}

struct DepthOutput {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

DepthOutput shadow(VS_INPUT input) {
    DepthOutput output;
    float3 tilt;
    output.position = mul(worldPosition(input, worldMatrix(input), tilt), lightViewProjection);
    output.uv = input.uv;
    return output;
}

VS_OUTPUT main(VS_INPUT input) {
    VS_OUTPUT output;
    float4x4 world = worldMatrix(input);
    float3 tilt;
    float4 pos = worldPosition(input, world, tilt);
    output.lightPos = mul(pos, lightViewProjection);
    output.worldPos = pos.xyz;
    pos = mul(pos, view);
    output.toEye = mul((float3x3)view, -pos.xyz);
    output.viewDist = length(pos.xyz); // radial, so the fog cut is view-angle independent
    pos = mul(pos, projection);
    output.position = pos;
    output.uv = input.uv;
    // Model matrices are rotation + uniform scale, so transforming the normal
    // by the model matrix keeps its direction; the pixel shader normalizes.
    output.normal = mul(float4(input.normal, 0.0f), world).xyz;
#ifdef INSTANCED
    output.normal += tilt * length(output.normal);
#endif
    return output;
}
)";

    const std::string psCode = shared + R"(
Texture2D mainTex : register(t0);
SamplerState mainSampler : register(s0);
Texture2D normalTex : register(t1);
Texture2D mrTex : register(t2);
Texture2D occlusionTex : register(t3);
Texture2D<float> staticDepth : register(t4);
Texture2D<float> dynamicDepth : register(t5);
cbuffer MaterialBuffer : register(b2) {
    float4 baseColor;
    float4 surface;
};
SamplerComparisonState depthSampler : register(s1);

float4 sampleCutout(float2 uv) {
    float4 color = mainTex.Sample(mainSampler, uv) * baseColor;
    clip(color.a - 0.4f);
    return color;
}

void shadow(float4 position : SV_POSITION, float2 uv : TEXCOORD0) {
    sampleCutout(uv);
}

// Both orthographic maps share a world-locked projection. Compare both layers
// at each tap before averaging so overlapping shadows don't darken twice.
float sunlight(float3 lightPos) {
    float2 uv = lightPos.xy * float2(0.5, -0.5) + 0.5;
    if (any(uv < 0) || any(uv > 1) || lightPos.z < 0 || lightPos.z > 1) return 1;
    uint w, h;
    staticDepth.GetDimensions(w, h);
    float2 texel = 1.0 / float2(w, h);
    float depth = lightPos.z - 0.00006;
    float sum = 0;
    [unroll] for (int y = 0; y < 2; ++y) {
        [unroll] for (int x = 0; x < 2; ++x) {
            float2 tap = uv + (float2(x, y) - 0.5) * texel;
            sum += min(staticDepth.SampleCmpLevelZero(depthSampler, tap, depth),
                       dynamicDepth.SampleCmpLevelZero(depthSampler, tap, depth));
        }
    }
    return sum * 0.25;
}

static const float3 SUN_COLOR = float3(0.95f, 0.88f, 0.75f);
static const float3 SKY_AMBIENT = float3(0.50f, 0.55f, 0.62f);
static const float3 GROUND_AMBIENT = float3(0.34f, 0.38f, 0.30f);
static const float3 FOG_COLOR = float3(0.70f, 0.82f, 0.93f); // pale horizon blue

// Recover the tangent frame from the final deformed triangle. Preserve
// mirrored UV handedness and fall back to the geometric normal at singularities.
float3 mappedNormal(VS_OUTPUT input, float3 n) {
    float3 dx = ddx(input.worldPos), dy = ddy(input.worldPos);
    float2 du = ddx(input.uv), dv = ddy(input.uv);
    float det = du.x * dv.y - du.y * dv.x;
    float3 t = (dx * dv.y - dy * du.y) * sign(det);
    float3 b = (dy * du.x - dx * dv.x) * sign(det);
    t -= n * dot(n, t);
    if (abs(det) < 1e-12 || dot(t,t) < 1e-20) return n;
    t = normalize(t);
    float3 crossNT = cross(n,t);
    b = crossNT * (dot(crossNT,b) < 0 ? -1 : 1);
    float3 m = normalTex.SampleGrad(mainSampler, input.uv, du, dv).xyz * 2 - 1;
    m.xy *= surface.x;
    return normalize(t * m.x + b * m.y + n * max(0.001, m.z));
}

// GGX distribution, Smith visibility and Schlick Fresnel for the directional sun.
float3 shadeSurface(VS_OUTPUT input, float3 n, float3 color) {
    if (surface.x != 0) n = mappedNormal(input, n);
    float2 rm = saturate(mrTex.Sample(mainSampler, input.uv).gb * surface.yz);
    float ao = 1;
    if (surface.w > 0) ao = lerp(1, occlusionTex.Sample(mainSampler, input.uv).r, surface.w);
    float3 ambient = lerp(GROUND_AMBIENT, SKY_AMBIENT, n.y * 0.5 + 0.5);
    float3 light = sunDirection.xyz;
    float3 v = normalize(input.toEye);
    float3 h = normalize(v + light);
    float nl = saturate(dot(n, light)), nv = max(0.001, saturate(dot(n,v)));
    float nh = saturate(dot(n,h)), vh = saturate(dot(v,h));
    float alpha = max(0.045, rm.x * rm.x);
    float a2 = alpha * alpha;
    float d = nh * nh * (a2 - 1) + 1;
    float distribution = a2 / (3.141593 * d * d);
    float visibility = 0.5 / max(0.001, nl * sqrt(nv*nv*(1-a2)+a2) + nv * sqrt(nl*nl*(1-a2)+a2));
    // The existing color textures and UNORM target are display encoded.
    float3 albedo = color * color;
    float3 f0 = lerp(float3(0.04,0.04,0.04), albedo, rm.y);
    float3 fresnel = f0 + (1 - f0) * pow(1 - vh, 5);
    float3 specular = distribution * visibility * fresnel;
    float3 diffuse = albedo * (1 - rm.y) * (1 - fresnel);
    float sun = nl * (sunDirection.w > 0 ? 1 : sunlight(input.lightPos.xyz));
    float3 indirect = albedo * ambient * ambient * ao;
    return sqrt(indirect + SUN_COLOR * sun * (diffuse + specular));
}

float4 main(VS_OUTPUT input) : SV_TARGET {
    float4 color = sampleCutout(input.uv);
    float3 lit = color.rgb;
    float nlen = length(input.normal);
    if (nlen > 0.001 && dot(sunDirection.xyz,sunDirection.xyz) > 0)
        lit = shadeSurface(input, input.normal / nlen, color.rgb);

    // Distance fog for world geometry; the sky sits at 600m+ and is exempt
    // (it IS the backdrop the fog fades toward).
    float fog = saturate((input.viewDist - 70.0f) / 250.0f) * 0.75f;
    if (input.viewDist > 500.0f) fog = 0.0f;
    lit = lerp(lit, FOG_COLOR, fog);

    return float4(lit, color.a);
}
)";

    auto compile = [&](const std::string& code, const char* entry, const char* target, ComPtr<ID3DBlob>& blob) {
        if (FAILED(D3DCompile(code.data(), code.size(), nullptr, nullptr, nullptr, entry, target, 0, 0, &blob, &errorBlob)))
            throw std::runtime_error(errorBlob ? static_cast<const char*>(errorBlob->GetBufferPointer()) : "Shader compilation failed");
    };
    compile(vsCode, "main", "vs_5_0", vsBlob);
    compile(psCode, "main", "ps_5_0", psBlob);
    compile(vsCode, "shadow", "vs_5_0", shadowVS);
    compile(psCode, "shadow", "ps_5_0", shadowPS);
    const auto instanced = "#define INSTANCED 1\n" + vsCode;
    compile(instanced, "main", "vs_5_0", instanceVS);
    compile(instanced, "shadow", "vs_5_0", shadowInstanceVS);
}

void Renderer::createPipelineState() {
    D3D12_INPUT_ELEMENT_DESC inputLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"INSTANCE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTANCE", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTANCE", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"INSTANCE", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1}};

    D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
    psoDesc.pRootSignature = rootSignature.Get();
    psoDesc.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
    psoDesc.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
    psoDesc.InputLayout = {inputLayout, 3};
    psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    psoDesc.NumRenderTargets = 1;
    psoDesc.SampleDesc.Count = 1;
    psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    psoDesc.SampleMask = UINT_MAX;

    psoDesc.DepthStencilState.DepthEnable = TRUE;
    psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;

    psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    psoDesc.RasterizerState.DepthClipEnable = TRUE;

    psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&pipelineState))))
        throw std::runtime_error("Cannot create color pipeline");

    auto createInstanced = [&](ID3DBlob* vs, ComPtr<ID3D12PipelineState>& pipeline) {
        auto desc = psoDesc;
        desc.InputLayout.NumElements = _countof(inputLayout);
        desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        if (FAILED(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline))))
            throw std::runtime_error("Cannot create instanced pipeline");
    };
    createInstanced(instanceVS.Get(), instancePipeline);

    psoDesc.VS = {shadowVS->GetBufferPointer(), shadowVS->GetBufferSize()};
    psoDesc.PS = {shadowPS->GetBufferPointer(), shadowPS->GetBufferSize()};
    psoDesc.NumRenderTargets = 0;
    psoDesc.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
    psoDesc.RasterizerState.SlopeScaledDepthBias = 1.8f;
    psoDesc.RasterizerState.DepthBiasClamp = 0.0015f;
    if (FAILED(device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&shadowPipeline))))
        throw std::runtime_error("Cannot create shadow pipeline");
    createInstanced(shadowInstanceVS.Get(), shadowInstancePipeline);
}

void Renderer::finishInitialization() {
    commandList->Close();
    ID3D12CommandList* lists[] = {commandList.Get()};
    commandQueue->ExecuteCommandLists(1, lists);

    uint64_t currentFence = fenceValue;
    commandQueue->Signal(fence.Get(), currentFence);
    fenceValue++;

    if (fence->GetCompletedValue() < currentFence) {
        HANDLE event = CreateEventEx(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
        fence->SetEventOnCompletion(currentFence, event);
        WaitForSingleObject(event, INFINITE);
        CloseHandle(event);
    }

    uploadBuffers.clear();
}

void Renderer::beginFrame() {
    commandAllocator->Reset();
    commandList->Reset(commandAllocator.Get(), pipelineState.Get());
    commandList->SetGraphicsRootSignature(rootSignature.Get());
    commandList->SetDescriptorHeaps(1, srvHeap.GetAddressOf());
}

void Renderer::beginShadowPass(ShadowLayer layer) {
    shadowPass = true;
    const auto i = static_cast<unsigned>(layer);
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = shadowMaps[i].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    commandList->ResourceBarrier(1, &barrier);
    commandList->SetPipelineState(shadowPipeline.Get());
    D3D12_VIEWPORT vp = {0, 0, shadowWidth, shadowHeight, 0, 1};
    D3D12_RECT rect = {0, 0, shadowWidth, shadowHeight};
    commandList->RSSetViewports(1, &vp);
    commandList->RSSetScissorRects(1, &rect);
    commandList->OMSetRenderTargets(0, nullptr, FALSE, &shadowDsv[i]);
    commandList->ClearDepthStencilView(shadowDsv[i], D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
}

void Renderer::endShadowPass(ShadowLayer layer) {
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = shadowMaps[static_cast<unsigned>(layer)].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    commandList->ResourceBarrier(1, &barrier);
}

void Renderer::beginColorPass() {
    shadowPass = false;
    commandList->SetPipelineState(pipelineState.Get());
    commandList->SetGraphicsRootDescriptorTable(3, shadowSrvs);

    D3D12_VIEWPORT vp = {0, 0, (float)width, (float)height, 0, 1};
    commandList->RSSetViewports(1, &vp);

    D3D12_RECT scissor = {0, 0, width, height};
    commandList->RSSetScissorRects(1, &scissor);

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = renderTargets[frameIndex].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    commandList->ResourceBarrier(1, &barrier);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += frameIndex * rtvDescriptorSize;

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dsvHeap->GetCPUDescriptorHandleForHeapStart();
    commandList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);
}

void Renderer::clear(float r, float g, float b, float a) {
    float color[] = {r, g, b, a};
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += frameIndex * rtvDescriptorSize;
    commandList->ClearRenderTargetView(rtvHandle, color, 0, nullptr);

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = dsvHeap->GetCPUDescriptorHandleForHeapStart();
    commandList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
}

void Renderer::updateConstantBuffer(const XMMATRIX& view, const XMMATRIX& projection,
                                    const XMMATRIX& lightViewProjection, const XMVECTOR& sunDirection) {
    if (!constantBuffer) return;

    ConstantBuffer cb = {XMMatrixTranspose(view), XMMatrixTranspose(projection), XMMatrixTranspose(lightViewProjection)};
    XMStoreFloat4(&cb.sunDirection, sunDirection);
    void* ptr;
    constantBuffer->Map(0, nullptr, &ptr);
    memcpy(ptr, &cb, sizeof(cb));
    constantBuffer->Unmap(0, nullptr);
}

void Renderer::updateWeaponConstantBuffer(const XMMATRIX& view, const XMMATRIX& projection) {
    if (!weaponConstantBuffer) return;

    ConstantBuffer cb = {XMMatrixTranspose(view), XMMatrixTranspose(projection)};
    // View-space models use a fixed key light and no world shadow coordinates.
    cb.sunDirection = {-0.48f, 0.8f, -0.36f, 1};
    void* ptr;
    weaponConstantBuffer->Map(0, nullptr, &ptr);
    memcpy(ptr, &cb, sizeof(cb));
    weaponConstantBuffer->Unmap(0, nullptr);
}

void Renderer::updateHudConstantBuffer(float scaleX, float scaleY) {
    if (!hudConstantBuffer) return;

    ConstantBuffer cb = {XMMatrixIdentity(), XMMatrixScaling(scaleX, scaleY, 1.0f)};
    void* ptr;
    hudConstantBuffer->Map(0, nullptr, &ptr);
    memcpy(ptr, &cb, sizeof(cb));
    hudConstantBuffer->Unmap(0, nullptr);
}

void Renderer::captureCurrentFrame(const std::string& filename) {
    LogToFile(("Capture requested: " + filename).c_str());
    D3D12_RESOURCE_DESC sourceDesc = renderTargets[frameIndex]->GetDesc();

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT numRows = 0;
    UINT64 rowSize = 0;
    UINT64 totalSize = 0;
    device->GetCopyableFootprints(&sourceDesc, 0, 1, 0, &footprint, &numRows, &rowSize, &totalSize);

    D3D12_RESOURCE_DESC readbackDesc = {};
    readbackDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    readbackDesc.Width = totalSize;
    readbackDesc.Height = 1;
    readbackDesc.DepthOrArraySize = 1;
    readbackDesc.MipLevels = 1;
    readbackDesc.SampleDesc.Count = 1;
    readbackDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    D3D12_HEAP_PROPERTIES readbackHeap = {};
    readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;
    readbackHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    readbackHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    readbackHeap.CreationNodeMask = 1;
    readbackHeap.VisibleNodeMask = 1;

    ComPtr<ID3D12Resource> readbackBuffer;
    HRESULT hr = device->CreateCommittedResource(
        &readbackHeap,
        D3D12_HEAP_FLAG_NONE,
        &readbackDesc,
        D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,
        IID_PPV_ARGS(&readbackBuffer));
    if (FAILED(hr)) {
        throw std::runtime_error("Failed to create readback buffer");
    }

    D3D12_RESOURCE_BARRIER toCopy = {};
    toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toCopy.Transition.pResource = renderTargets[frameIndex].Get();
    toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    commandList->ResourceBarrier(1, &toCopy);

    D3D12_TEXTURE_COPY_LOCATION src = {};
    src.pResource = renderTargets[frameIndex].Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION dst = {};
    dst.pResource = readbackBuffer.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint;

    commandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

    D3D12_RESOURCE_BARRIER backToRenderTarget = {};
    backToRenderTarget.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    backToRenderTarget.Transition.pResource = renderTargets[frameIndex].Get();
    backToRenderTarget.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    backToRenderTarget.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    backToRenderTarget.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    commandList->ResourceBarrier(1, &backToRenderTarget);

    pendingCaptures.push_back({readbackBuffer, filename, footprint.Footprint.RowPitch, static_cast<UINT>(sourceDesc.Width), sourceDesc.Height});
}

void Renderer::saveReadbackAsBmp(const PendingCapture& capture, const void* pixelData) {
#pragma pack(push, 1)
    struct BmpHeader {
        uint16_t signature;
        uint32_t fileSize;
        uint32_t reserved;
        uint32_t dataOffset;
        uint32_t dibHeaderSize;
        int32_t width;
        int32_t height;
        uint16_t planes;
        uint16_t bitsPerPixel;
        uint32_t compression;
        uint32_t imageSize;
        int32_t xPixelsPerMeter;
        int32_t yPixelsPerMeter;
        uint32_t colorsUsed;
        uint32_t importantColors;
    };
#pragma pack(pop)

    std::ofstream file(capture.filename, std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Cannot write capture: " + capture.filename);
    }

    const uint32_t rowBytes = capture.width * 4;
    const uint32_t imageSize = rowBytes * capture.height;
    BmpHeader header = {};
    header.signature = 0x4D42;
    header.fileSize = sizeof(BmpHeader) + imageSize;
    header.dataOffset = sizeof(BmpHeader);
    header.dibHeaderSize = 40;
    header.width = static_cast<int32_t>(capture.width);
    header.height = -static_cast<int32_t>(capture.height);
    header.planes = 1;
    header.bitsPerPixel = 32;
    header.imageSize = imageSize;

    file.write(reinterpret_cast<const char*>(&header), sizeof(header));

    const uint8_t* src = static_cast<const uint8_t*>(pixelData);
    std::vector<uint8_t> row(rowBytes);
    for (UINT y = 0; y < capture.height; ++y) {
        const uint8_t* rgba = src + y * capture.rowPitch;
        for (UINT x = 0; x < capture.width; ++x) {
            row[x*4] = rgba[x*4+2]; row[x*4+1] = rgba[x*4+1];
            row[x*4+2] = rgba[x*4]; row[x*4+3] = 255;
        }
        file.write(reinterpret_cast<const char*>(row.data()), rowBytes);
    }
}

void Renderer::flushPendingCaptures() {
    for (const PendingCapture& capture : pendingCaptures) {
        void* ptr = nullptr;
        // GetCopyableFootprints omits padding after the last row. Mapping a
        // full rowPitch * height exceeds that allocation for non-aligned widths.
        D3D12_RANGE readRange = {0, static_cast<SIZE_T>(capture.readbackBuffer->GetDesc().Width)};
        HRESULT hr = capture.readbackBuffer->Map(0, &readRange, &ptr);
        if (SUCCEEDED(hr)) {
            saveReadbackAsBmp(capture, ptr);
            capture.readbackBuffer->Unmap(0, nullptr);
        } else {
            char message[160];
            sprintf_s(message,"Capture map failed: 0x%08X; device: 0x%08X",hr,device->GetDeviceRemovedReason());
            throw std::runtime_error(message);
        }
    }

    pendingCaptures.clear();
}

void Renderer::endFrame(bool vsync) {
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = renderTargets[frameIndex].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    commandList->ResourceBarrier(1, &barrier);

    commandList->Close();
    ID3D12CommandList* lists[] = {commandList.Get()};
    commandQueue->ExecuteCommandLists(1, lists);

    swapChain->Present(vsync ? 1 : 0, 0);

    uint64_t currentFence = fenceValue;
    commandQueue->Signal(fence.Get(), currentFence);
    fenceValue++;

    if (fence->GetCompletedValue() < currentFence) {
        HANDLE event = CreateEventEx(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
        fence->SetEventOnCompletion(currentFence, event);
        WaitForSingleObject(event, INFINITE);
        CloseHandle(event);
    }

    flushPendingCaptures();
    frameIndex = swapChain->GetCurrentBackBufferIndex();
}

ComPtr<ID3D12Resource> Renderer::createBuffer(const void* data, size_t size, D3D12_RESOURCE_STATES finalState) {
    LogToFile("createVertexBuffer: start");
    char msg[256];
    sprintf_s(msg, "createVertexBuffer: size=%zu", size);
    LogToFile(msg);

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Alignment = 0;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;

    D3D12_HEAP_PROPERTIES heapProps = {};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProps.CreationNodeMask = 1;
    heapProps.VisibleNodeMask = 1;

    ComPtr<ID3D12Resource> buffer;
    HRESULT hr = device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &desc,
                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer));
    if (FAILED(hr)) {
        char errorMsg[256];
        sprintf_s(errorMsg, "ERROR: CreateCommittedResource for vertex buffer failed: 0x%08X", hr);
        LogToFile(errorMsg);
        throw std::runtime_error("CreateCommittedResource failed");
    }
    LogToFile("createVertexBuffer: buffer created");

    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    uploadHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    uploadHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    uploadHeap.CreationNodeMask = 1;
    uploadHeap.VisibleNodeMask = 1;

    ComPtr<ID3D12Resource> uploadBuffer;
    hr = device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&uploadBuffer));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateCommittedResource for upload buffer failed");
        throw std::runtime_error("CreateCommittedResource failed");
    }
    LogToFile("createVertexBuffer: upload buffer created");

    void* ptr;
    uploadBuffer->Map(0, nullptr, &ptr);
    memcpy(ptr, data, size);
    uploadBuffer->Unmap(0, nullptr);
    LogToFile("createVertexBuffer: data copied to upload buffer");

    commandList->CopyResource(buffer.Get(), uploadBuffer.Get());

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = buffer.Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter = finalState;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    commandList->ResourceBarrier(1, &barrier);

    uploadBuffers.push_back(uploadBuffer);
    LogToFile("createVertexBuffer: done");

    return buffer;
}

ComPtr<ID3D12Resource> Renderer::createVertexBuffer(const void* data, size_t size) {
    return createBuffer(data, size, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
}

ComPtr<ID3D12Resource> Renderer::createIndexBuffer(const void* data, size_t size) {
    return createBuffer(data, size, D3D12_RESOURCE_STATE_INDEX_BUFFER);
}

ComPtr<ID3D12Resource> Renderer::createDynamicBuffer(size_t byteSize) {
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = byteSize;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    uploadHeap.CreationNodeMask = 1;
    uploadHeap.VisibleNodeMask = 1;

    ComPtr<ID3D12Resource> buffer;
    device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer));
    return buffer;
}

void Renderer::updateDynamicBuffer(ID3D12Resource* buffer, const void* data, size_t size) {
    if (!buffer || !data || size == 0) return;
    void* ptr = nullptr;
    D3D12_RANGE readRange = {0, 0};
    if (SUCCEEDED(buffer->Map(0, &readRange, &ptr))) {
        memcpy(ptr, data, size);
        buffer->Unmap(0, nullptr);
    }
}

ComPtr<ID3D12Resource> Renderer::createTexture(const uint32_t* data, int texWidth, int texHeight, MipMode mode) {
    if (!data || texWidth <= 0 || texHeight <= 0)
        throw std::invalid_argument("Invalid texture dimensions or data");
    std::vector<Texture> mips;
    if (mode != MipMode::None)
        mips = TextureGen::buildMipmaps(data, texWidth, texHeight, mode == MipMode::Cutout);
    LogToFile("createTexture: start");
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Alignment = 0;
    desc.Width = texWidth;
    desc.Height = texHeight;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = static_cast<UINT16>(1 + mips.size());
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;

    D3D12_HEAP_PROPERTIES heapProps = {};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
    heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    heapProps.CreationNodeMask = 1;
    heapProps.VisibleNodeMask = 1;

    ComPtr<ID3D12Resource> texture;
    HRESULT hr = device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &desc,
                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture));
    if (FAILED(hr)) {
        char msg[256];
        sprintf_s(msg, "ERROR: CreateCommittedResource for texture failed: 0x%08X", hr);
        LogToFile(msg);
        throw std::runtime_error("CreateCommittedResource for texture failed");
    }
    LogToFile("createTexture: texture resource created");

    // D3D12 aligns each subresource offset and row pitch independently.
    // The final row may have no trailing padding in the upload allocation.
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(desc.MipLevels);
    UINT64 uploadSize = 0;
    device->GetCopyableFootprints(&desc, 0, desc.MipLevels, 0, layouts.data(), nullptr, nullptr, &uploadSize);
    auto uploadBuffer = createDynamicBuffer(uploadSize);
    if (!uploadBuffer) throw std::runtime_error("Cannot allocate texture upload buffer");

    void* ptr = nullptr;
    D3D12_RANGE noRead{};
    if (FAILED(uploadBuffer->Map(0, &noRead, &ptr)))
        throw std::runtime_error("Cannot map texture upload buffer");
    for (UINT level = 0; level < desc.MipLevels; ++level) {
        const auto& layout = layouts[level];
        const auto& fp = layout.Footprint;
        const uint32_t* pixels = level ? mips[level-1].data.data() : data;
        auto* start = static_cast<BYTE*>(ptr) + layout.Offset;
        for (UINT y = 0; y < fp.Height; ++y)
            memcpy(start + size_t(y)*fp.RowPitch, pixels + size_t(y)*fp.Width, fp.Width*sizeof(uint32_t));
    }
    uploadBuffer->Unmap(0, nullptr);

    D3D12_TEXTURE_COPY_LOCATION src = {};
    src.pResource = uploadBuffer.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    D3D12_TEXTURE_COPY_LOCATION dst = {};
    dst.pResource = texture.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    for (UINT level = 0; level < desc.MipLevels; ++level) {
        src.PlacedFootprint = layouts[level];
        dst.SubresourceIndex = level;
        commandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = texture.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    commandList->ResourceBarrier(1, &barrier);

    uploadBuffers.push_back(uploadBuffer);

    return texture;
}

Material Renderer::createMaterial(ID3D12Resource* base, ID3D12Resource* normal,
                                  ID3D12Resource* metallicRoughness, ID3D12Resource* occlusion) {
    if (nextSrvIndex + 4 > srvHeap->GetDesc().NumDescriptors)
        throw std::runtime_error("Material descriptor heap exhausted");
    if (!whiteMap) {
        const uint32_t white = 0xffffffff;
        whiteMap = createTexture(&white, 1, 1);
    }
    Material material;
    material.textures = srvHeap->GetGPUDescriptorHandleForHeapStart();
    material.textures.ptr += nextSrvIndex * srvDescriptorSize;
    for (auto* resource : {base, normal, metallicRoughness, occlusion}) {
        auto slot = srvHeap->GetCPUDescriptorHandleForHeapStart();
        slot.ptr += nextSrvIndex++ * srvDescriptorSize;
        device->CreateShaderResourceView(resource ? resource : whiteMap.Get(), nullptr, slot);
    }
    material.surface = {normal ? 1.f : 0.f, metallicRoughness ? 1.f : 0.88f,
                        metallicRoughness ? 1.f : 0.f, occlusion ? 1.f : 0.f};
    return material;
}

static void recordDraw(ID3D12GraphicsCommandList* commandList, ID3D12Resource* vertexBuffer,
                       ID3D12Resource* indexBuffer, uint32_t indexCount, uint32_t vertexCount,
                       D3D12_GPU_DESCRIPTOR_HANDLE cbvHandle, const Material& material,
                       const XMMATRIX* model, UINT first = 0, UINT count = 1) {
    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = vertexBuffer->GetGPUVirtualAddress();
    vbv.SizeInBytes = vertexCount * sizeof(Vertex);
    vbv.StrideInBytes = sizeof(Vertex);

    D3D12_INDEX_BUFFER_VIEW ibv = {};
    ibv.BufferLocation = indexBuffer->GetGPUVirtualAddress();
    ibv.SizeInBytes = indexCount * sizeof(uint32_t);
    ibv.Format = DXGI_FORMAT_R32_UINT;

    commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    commandList->IASetVertexBuffers(0, 1, &vbv);
    commandList->IASetIndexBuffer(&ibv);

    commandList->SetGraphicsRootDescriptorTable(0, cbvHandle);
    commandList->SetGraphicsRootDescriptorTable(1, material.textures);
    commandList->SetGraphicsRoot32BitConstants(4, 4, &material.baseColor, 0);
    commandList->SetGraphicsRoot32BitConstants(4, 4, &material.surface, 4);
    if (model) {
        XMMATRIX modelT = XMMatrixTranspose(*model);
        commandList->SetGraphicsRoot32BitConstants(2, 16, &modelT, 0);
    }
    commandList->DrawIndexedInstanced(indexCount, count, 0, 0, first);
}

void Renderer::beginInstances(ID3D12Resource* transforms) {
    commandList->SetPipelineState(shadowPass ? shadowInstancePipeline.Get() : instancePipeline.Get());
    D3D12_VERTEX_BUFFER_VIEW stream{transforms->GetGPUVirtualAddress(),
        static_cast<UINT>(transforms->GetDesc().Width), sizeof(XMFLOAT4X4)};
    commandList->IASetVertexBuffers(1, 1, &stream);
}

void Renderer::drawInstances(const Mesh& mesh, uint32_t first, uint32_t count, WindMotion wind) {
    static_assert(sizeof(WindMotion) == 4*sizeof(float));
    commandList->SetGraphicsRoot32BitConstants(2, 4, &wind, 0);
    recordDraw(commandList.Get(), mesh.vertexBuffer, mesh.indexBuffer, mesh.indexCount, mesh.vertexCount,
               srvHeap->GetGPUDescriptorHandleForHeapStart(), mesh.material, nullptr, first, count);
}

void Renderer::endInstances() {
    commandList->SetPipelineState(shadowPass ? shadowPipeline.Get() : pipelineState.Get());
}

void Renderer::drawIndexed(ID3D12Resource* vertexBuffer, ID3D12Resource* indexBuffer,
                           uint32_t indexCount, uint32_t vertexCount, const Material& material,
                           const XMMATRIX& model) {
    D3D12_GPU_DESCRIPTOR_HANDLE cbvHandle = srvHeap->GetGPUDescriptorHandleForHeapStart();
    recordDraw(commandList.Get(), vertexBuffer, indexBuffer, indexCount, vertexCount, cbvHandle, material, &model);
}

void Renderer::drawIndexedWeapon(ID3D12Resource* vertexBuffer, ID3D12Resource* indexBuffer,
                                 uint32_t indexCount, uint32_t vertexCount, const Material& material) {
    D3D12_GPU_DESCRIPTOR_HANDLE cbvHandle = srvHeap->GetGPUDescriptorHandleForHeapStart();
    cbvHandle.ptr += srvDescriptorSize;
    const auto identity = XMMatrixIdentity();
    recordDraw(commandList.Get(), vertexBuffer, indexBuffer, indexCount, vertexCount, cbvHandle, material, &identity);
}

void Renderer::drawIndexedHud(ID3D12Resource* vertexBuffer, ID3D12Resource* indexBuffer,
                              uint32_t indexCount, uint32_t vertexCount, const Material& material) {
    D3D12_GPU_DESCRIPTOR_HANDLE cbvHandle = srvHeap->GetGPUDescriptorHandleForHeapStart();
    cbvHandle.ptr += 2 * srvDescriptorSize;
    const auto identity = XMMatrixIdentity();
    recordDraw(commandList.Get(), vertexBuffer, indexBuffer, indexCount, vertexCount, cbvHandle, material, &identity);
}
