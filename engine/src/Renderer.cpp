#include "Renderer.h"
#include "Mesh.h"
#include <d3dcompiler.h>
#include <stdexcept>
#include <cstring>
#include <windows.h>
#include <fstream>
#include <algorithm>
#include <utility>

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
    srvHeapDesc.NumDescriptors = ViewCount + 3 + 256*4; // view CBVs, shadows, clouds, 256 materials
    srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&srvHeap));
    if (FAILED(hr)) {
        LogToFile("ERROR: CreateDescriptorHeap for SRV failed");
        throw std::runtime_error("CreateDescriptorHeap for SRV failed");
    }
    LogToFile("createCommandList: SRV heap created");

    srvDescriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    LogToFile("createCommandList: SRV descriptor size obtained");

    // The view slots are the first descriptors. Drawing and updating use
    // the same slot numbers, followed by shadow and material descriptors.
    constexpr UINT alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
    constexpr UINT bytes = (sizeof(ConstantBuffer) + alignment - 1) & ~(alignment - 1);
    for (auto& buffer : viewBuffers) {
        buffer = createDynamicBuffer(bytes);
        D3D12_CONSTANT_BUFFER_VIEW_DESC view{buffer->GetGPUVirtualAddress(), bytes};
        auto handle = srvHeap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += nextSrvIndex++ * srvDescriptorSize;
        device->CreateConstantBufferView(&view, handle);
    }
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
    cloudSlot = nextSrvIndex++;
}

void Renderer::setCloudMap(ID3D12Resource* texture) {
    auto handle = srvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += cloudSlot * srvDescriptorSize;
    device->CreateShaderResourceView(texture, nullptr, handle);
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
    ranges[2].NumDescriptors = 3;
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
    float4 roomMin, roomMax, fixtureGrid;
    float4 weather;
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
    // Nearby undergrowth yields at the tips, while its roots stay planted.
    if (bend > 0 && lift < 0.4) {
        float2 delta = world[3].xz - weather.xz;
        float proximity = saturate(1 - length(delta)/1.15);
        float tip = saturate(1-input.uv.y);
        pos.xz += delta * (1.3*proximity*tip*tip);
        pos.y -= proximity*tip*0.18;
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
Texture2D cloudMap : register(t6);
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

static const float3 SUN_COLOR = float3(1.28f, 0.96f, 0.64f);
static const float3 SKY_AMBIENT = float3(0.49f, 0.56f, 0.68f);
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

bool insideRoom(float3 p) {
    return fixtureGrid.z > 0 && all(p >= roomMin.xyz) && all(p <= roomMax.xyz);
}

// Diffuse area-light approximation. Bound the work to the four surrounding
// fixtures and clip illumination at the room walls to prevent outdoor leaks.
float3 ceilingLight(float3 p, float3 n) {
    [branch] if (!insideRoom(p) || roomMin.w <= 0) return 0;
    float2 cell = floor((p.xz - fixtureGrid.xy) / fixtureGrid.zw);
    float flux = 0.095;
    [unroll] for (int i=0; i<4; ++i) {
        float2 xz = fixtureGrid.xy + (cell + float2(i%2,i/2)) * fixtureGrid.zw;
        if (all(xz >= roomMin.xz) && all(xz <= roomMax.xz)) {
            float3 delta = float3(xz.x, roomMax.w, xz.y) - p;
            float d2 = dot(delta,delta);
            float facing = saturate(dot(n, delta) * rsqrt(max(d2, 0.01)));
            flux += facing * saturate(1 - d2/35) / (1.4 + 0.30*d2);
        }
    }
    return roomMin.w * flux * float3(0.94,1.0,0.96);
}

float2 cloudUV(float3 ray) {
    return 0.135 * ray.xz / sqrt(ray.y*ray.y + 0.025) - weather.w * float2(4,3);
}

// GGX distribution, Smith visibility and Schlick Fresnel for the directional sun.
float3 shadeSurface(VS_OUTPUT input, float3 n, float3 color) {
    float slope = 1 - n.y;
    if (surface.x != 0) n = mappedNormal(input, n);
    float2 rm = saturate(mrTex.Sample(mainSampler, input.uv).gb * surface.yz);
    float ao = 1;
    if (surface.w > 0) ao = lerp(1, occlusionTex.Sample(mainSampler, input.uv).r, surface.w);
    [branch] if (surface.w == -2) {
        float2 uv = input.worldPos.xz * float2(1,-1)/240 + 0.5;
        float3 mask = occlusionTex.Sample(mainSampler,clamp(uv,0.002,0.998)).rgb;
        float grain = 0.50 + color.g;
        color = lerp(color,grain*float3(0.55,0.35,0.21),mask.r);
        color = lerp(color,grain*float3(0.43,0.45,0.47),mask.b);
        color = lerp(color,float3(0.11,0.44,0.65),mask.g);
        rm.x = lerp(rm.x,0.21,mask.g);
        n = normalize(lerp(n,float3(0,1,0),0.84*mask.g));
    } else if (surface.w < 0) {
        float2 p = input.worldPos.xz;
        float2 uv = (p + float2(36,16))/72;
        float3 mask = occlusionTex.Sample(mainSampler, uv).rgb;
        if (any(uv < 0) || any(uv > 1)) mask = 0;
        float variation = cloudMap.Sample(mainSampler,p*0.017).r;
        float grain = saturate(color.g * 1.65 + variation - 0.87);
        float rock = smoothstep(0.012,0.065,slope + 0.004*input.worldPos.y + 0.02*(variation-0.5));
        float bare = smoothstep(0.48,0.68,variation - input.worldPos.y*0.018);
        float3 soil = lerp(float3(0.30,0.19,0.115),float3(0.76,0.56,0.35),grain);
        color = lerp(color*float3(1.13,0.88,0.89),soil,bare);
        color = lerp(color,float3(0.36,0.34,0.30)*(0.65+grain),rock);
        float wet = mask.r*smoothstep(0.58,0.82,mask.b+0.21*mask.g+0.1*grain);
        color = lerp(color,soil*(1.08-0.39*mask.g-0.27*wet),mask.r);
        rm.x = lerp(rm.x,0.38,wet);
        n = normalize(lerp(n,float3(0,1,0),wet*0.55));
    }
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
    if (sunDirection.w == 0) {
        float2 uv = cloudUV(light) + (input.worldPos.xz - input.worldPos.y*light.xz/light.y)*0.003;
        sun *= 1 - 0.36*smoothstep(0.49,0.67,cloudMap.SampleLevel(mainSampler,uv,3).r);
    }
    float3 indirect = albedo * (ambient * ambient + ceilingLight(input.worldPos,n)) * ao;
    float3 hdr = indirect + SUN_COLOR * sun * (diffuse + specular);
    // Soft shoulder above middle grey, before encoding to the SDR swapchain.
    float3 excess = max(hdr - 0.42, 0);
    return sqrt(min(hdr,0.42) + excess/(1+excess/0.58));
}

// The cloud plane curves down towards the horizon to limit distant repetition.
float4 sky(VS_OUTPUT input) : SV_TARGET {
    float3 ray = normalize(-input.toEye);
    float elevation = saturate(ray.y);
    float3 blue = lerp(FOG_COLOR, float3(0.16,0.40,0.76), sqrt(elevation));
    float d = length(ray - sunDirection.xyz);
    float glow = exp(-6*d);
    blue = lerp(blue, float3(1,0.94,0.78), glow);
    float disk = 1 - smoothstep(0.018,0.026,d);

    float2 uv = cloudUV(ray);
    float density = mainTex.Sample(mainSampler, uv).r;
    float detail = mainTex.Sample(mainSampler, uv.yx * 3 + 0.37).r;
    density += (detail - 0.5) * 0.32;
    float cover = smoothstep(0.48,0.62,density) * smoothstep(0.015,0.19,elevation);

    // Probe towards the sun for bright edges and blue-grey shaded interiors.
    float ahead = mainTex.Sample(mainSampler, uv + sunDirection.xz * 0.022).r;
    float light = saturate(0.52 + 2.5*(density-ahead) - 2.0*(density-0.58));
    float3 cloud = lerp(float3(0.64,0.73,0.83),float3(1,0.99,0.96), light);
    cloud += glow * float3(0.19,0.12,0.05);
    return float4(lerp(lerp(blue, cloud, cover), float3(1,1,0.94), disk), 1);
}

float4 main(VS_OUTPUT input) : SV_TARGET {
    float4 color = sampleCutout(input.uv);
    float3 lit = color.rgb;
    float nlen = length(input.normal);
    if (nlen > 0.001 && dot(sunDirection.xyz,sunDirection.xyz) > 0)
        lit = shadeSurface(input, input.normal / nlen, color.rgb);
    else if (insideRoom(input.worldPos))
        lit *= lerp(0.22, 1, saturate(roomMin.w));

    [branch] if (sunDirection.w == 0 && nlen > 0.001 && !insideRoom(input.worldPos)) {
        float dist = input.viewDist;
        float height = lerp(weather.y, input.worldPos.y, 0.65);
        float mist = saturate(0.72-height*0.13);
        float fog = 1-exp2(-max(0,dist-3)*(0.003+0.006*mist));
        lit = lerp(lit, FOG_COLOR, fog);
        // Integrate light scattering along the sightline through the canopy.
        [branch] if (dist > 4 && mist > 0) {
            float3 eyeLight = mul(float4(weather.xyz,1), lightViewProjection).xyz;
            float scatter = 0;
            [unroll] for (int i=0; i<6; ++i) {
                float3 p = lerp(eyeLight,input.lightPos.xyz,(i+0.5)/6);
                float2 uv = p.xy*float2(0.5,-0.5)+0.5;
                scatter += min(staticDepth.SampleCmpLevelZero(depthSampler,uv,p.z),
                               dynamicDepth.SampleCmpLevelZero(depthSampler,uv,p.z));
            }
            float forward = saturate(dot(normalize(-input.toEye),sunDirection.xyz));
            lit += SUN_COLOR * (scatter/6)*mist*saturate((dist-4)/28)*(0.026+0.09*forward*forward);
        }
    }

    return float4(lit, color.a);
}
)";

    auto compile = [&](const std::string& code, const char* entry, const char* target, ComPtr<ID3DBlob>& blob) {
        if (FAILED(D3DCompile(code.data(), code.size(), nullptr, nullptr, nullptr, entry, target, 0, 0, &blob, &errorBlob)))
            throw std::runtime_error(errorBlob ? static_cast<const char*>(errorBlob->GetBufferPointer()) : "Shader compilation failed");
    };
    compile(vsCode, "main", "vs_5_0", vsBlob);
    compile(psCode, "main", "ps_5_0", psBlob);
    compile(psCode, "sky", "ps_5_0", skyPS);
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

    auto skyDesc = psoDesc;
    skyDesc.PS = {skyPS->GetBufferPointer(), skyPS->GetBufferSize()};
    skyDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(device->CreateGraphicsPipelineState(&skyDesc, IID_PPV_ARGS(&skyPipeline))))
        throw std::runtime_error("Cannot create sky pipeline");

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

void Renderer::submitCommands() {
    if (FAILED(commandList->Close())) throw std::runtime_error("Cannot close DX12 command list");
    ID3D12CommandList* lists[] = {commandList.Get()};
    commandQueue->ExecuteCommandLists(1, lists);
}

void Renderer::waitForGpu() {
    const uint64_t target = fenceValue++;
    if (FAILED(commandQueue->Signal(fence.Get(), target)))
        throw std::runtime_error("Cannot signal DX12 fence");
    // A null event blocks this thread until completion. Both upload teardown
    // and reuse of the single frame allocator require a synchronous wait.
    if (fence->GetCompletedValue() < target && FAILED(fence->SetEventOnCompletion(target, nullptr)))
        throw std::runtime_error("Cannot wait for DX12 fence");
}

void Renderer::finishInitialization() {
    submitCommands();
    waitForGpu();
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
                                    const XMMATRIX& lightViewProjection, const XMVECTOR& sunDirection,
                                    const CeilingLights& lights, XMFLOAT4 weather) {
    ConstantBuffer cb = {XMMatrixTranspose(view), XMMatrixTranspose(projection), XMMatrixTranspose(lightViewProjection)};
    XMStoreFloat4(&cb.sunDirection, sunDirection);
    cb.lights = lights;
    cb.weather = weather;
    updateDynamicBuffer(viewBuffers[WorldView].Get(), &cb, sizeof(cb));
}

void Renderer::updateWeaponConstantBuffer(const XMMATRIX& view, const XMMATRIX& projection) {
    ConstantBuffer cb = {XMMatrixTranspose(view), XMMatrixTranspose(projection)};
    // View-space models use a fixed key light and no world shadow coordinates.
    cb.sunDirection = {-0.48f, 0.8f, -0.36f, 1};
    updateDynamicBuffer(viewBuffers[WeaponView].Get(), &cb, sizeof(cb));
}

void Renderer::updateHudConstantBuffer(float scaleX, float scaleY) {
    ConstantBuffer cb = {XMMatrixIdentity(), XMMatrixScaling(scaleX, scaleY, 1.0f)};
    updateDynamicBuffer(viewBuffers[HudView].Get(), &cb, sizeof(cb));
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

    submitCommands();
    const HRESULT present = swapChain->Present(vsync ? 1 : 0, 0);
    waitForGpu();
    if (FAILED(present)) throw std::runtime_error("Cannot present DX12 frame");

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

    auto uploadBuffer = createDynamicBuffer(size);
    updateDynamicBuffer(uploadBuffer.Get(), data, size);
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
    if (FAILED(device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer))))
        throw std::runtime_error("Cannot allocate upload buffer");
    return buffer;
}

void Renderer::updateDynamicBuffer(ID3D12Resource* buffer, const void* data, size_t size) {
    if (!size) return;
    if (!buffer || !data || size > buffer->GetDesc().Width)
        throw std::invalid_argument("Invalid upload buffer write");
    void* ptr = nullptr;
    D3D12_RANGE noRead{};
    if (FAILED(buffer->Map(0, &noRead, &ptr))) throw std::runtime_error("Cannot map upload buffer");
    memcpy(ptr, data, size);
    D3D12_RANGE written{0, size};
    buffer->Unmap(0, &written);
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

Material Renderer::createMaterial(MaterialMaps maps) {
    if (nextSrvIndex + 4 > srvHeap->GetDesc().NumDescriptors)
        throw std::runtime_error("Material descriptor heap exhausted");
    if (!whiteMap) {
        const uint32_t white = 0xffffffff;
        whiteMap = createTexture(&white, 1, 1);
    }
    Material material;
    material.textures = srvHeap->GetGPUDescriptorHandleForHeapStart();
    material.textures.ptr += nextSrvIndex * srvDescriptorSize;
    for (auto* resource : {maps.baseColor.Get(), maps.normal.Get(), maps.metallicRoughness.Get(), maps.occlusion.Get()}) {
        auto slot = srvHeap->GetCPUDescriptorHandleForHeapStart();
        slot.ptr += nextSrvIndex++ * srvDescriptorSize;
        device->CreateShaderResourceView(resource ? resource : whiteMap.Get(), nullptr, slot);
    }
    material.surface = {maps.normal ? 1.f : 0.f, maps.metallicRoughness ? 1.f : 0.88f,
                        maps.metallicRoughness ? 1.f : 0.f, maps.occlusion ? 1.f : 0.f};
    material.maps = std::move(maps);
    return material;
}

void Renderer::recordDraw(const Mesh& mesh, ViewSlot view, const XMMATRIX* model,
                          ID3D12Resource* posedVertices, UINT first, UINT count) {
    auto cbvHandle = srvHeap->GetGPUDescriptorHandleForHeapStart();
    cbvHandle.ptr += view * srvDescriptorSize;
    const auto& material = mesh.material;
    auto* vertexBuffer = posedVertices ? posedVertices : mesh.vertexBuffer.Get();
    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = vertexBuffer->GetGPUVirtualAddress();
    vbv.SizeInBytes = mesh.vertexCount * sizeof(Vertex);
    vbv.StrideInBytes = sizeof(Vertex);

    D3D12_INDEX_BUFFER_VIEW ibv = {};
    ibv.BufferLocation = mesh.indexBuffer->GetGPUVirtualAddress();
    ibv.SizeInBytes = mesh.indexCount * sizeof(uint32_t);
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
    commandList->DrawIndexedInstanced(mesh.indexCount, count, 0, 0, first);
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
    recordDraw(mesh, WorldView, nullptr, nullptr, first, count);
}

void Renderer::endInstances() {
    commandList->SetPipelineState(shadowPass ? shadowPipeline.Get() : pipelineState.Get());
}

void Renderer::drawSky(const Mesh& mesh, XMVECTOR eye) {
    commandList->SetPipelineState(skyPipeline.Get());
    const auto model = XMMatrixTranslationFromVector(eye);
    recordDraw(mesh, WorldView, &model);
    commandList->SetPipelineState(pipelineState.Get());
}

void Renderer::drawIndexed(const Mesh& mesh, const XMMATRIX& model, ID3D12Resource* posedVertices) {
    recordDraw(mesh, WorldView, &model, posedVertices);
}

void Renderer::drawIndexedWeapon(const Mesh& mesh, const XMMATRIX& model) {
    recordDraw(mesh, WeaponView, &model);
}

void Renderer::drawIndexedHud(const Mesh& mesh) {
    const auto identity = XMMatrixIdentity();
    recordDraw(mesh, HudView, &identity);
}
