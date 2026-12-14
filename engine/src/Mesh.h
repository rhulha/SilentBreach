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
    ID3D12Resource* normalMap = nullptr;
    ID3D12Resource* metallicRoughnessMap = nullptr;
    ID3D12Resource* occlusionMap = nullptr;
    Material material;
    uint32_t indexCount = 0;
    uint32_t vertexCount = 0;
};

struct SkinnedMesh;
struct SkinnedModel;

// Per-model cache. The receiving meshes own the shared resources.
struct ModelTextures {
    std::vector<ID3D12Resource*> images;
    void bind(Renderer& renderer, Mesh& mesh, const SkinnedModel& model,
              const SkinnedMesh& part, Renderer::MipMode mode = Renderer::MipMode::Color,
              const SurfaceMaps* fallback = nullptr);
};

// Record uploads before Renderer::finishInitialization.
Mesh createGeometry(Renderer& renderer, const std::vector<Vertex>& verts,
                    const std::vector<uint32_t>& indices);

Mesh createMesh(Renderer& renderer, const std::vector<Vertex>& verts,
                const std::vector<uint32_t>& indices, const Texture& texture,
                Renderer::MipMode mode = Renderer::MipMode::Color, const SurfaceMaps* maps = nullptr);
