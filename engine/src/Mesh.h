#pragma once
#include "Renderer.h"
#include "TextureGen.h"
#include <vector>

// GPU-side mesh: raw resource pointers obtained via ComPtr::Detach(). The
// owner releases them; nothing here manages lifetime.
struct Mesh {
    ID3D12Resource* vertexBuffer = nullptr;
    ID3D12Resource* indexBuffer = nullptr;
    ID3D12Resource* texture = nullptr;
    D3D12_GPU_DESCRIPTOR_HANDLE textureSRV{};
    uint32_t indexCount = 0;
    uint32_t vertexCount = 0;
};

// Uploads static vertex/index data plus a texture. Must be called before
// Renderer::finishInitialization, which executes the recorded uploads.
Mesh createMesh(Renderer& renderer, const std::vector<Vertex>& verts,
                const std::vector<uint32_t>& indices, const Texture& texture,
                Renderer::MipMode mode = Renderer::MipMode::Color);
