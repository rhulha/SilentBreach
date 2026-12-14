#pragma once
#include "Renderer.h"
#include "TextureGen.h"
#include <vector>

struct Mesh {
    ComPtr<ID3D12Resource> vertexBuffer, indexBuffer;
    Material material;
    uint32_t indexCount = 0;
    uint32_t vertexCount = 0;
};

struct SkinnedMesh;
struct SkinnedModel;

// Scoped to one import. Parts sharing a glTF image reuse the upload.
class ModelTextures {
public:
    ModelTextures(Renderer& renderer, const SkinnedModel& model);
    Material load(const SkinnedMesh& part, Renderer::MipMode mode = Renderer::MipMode::Color,
                  const SurfaceMaps* fallback = nullptr);
private:
    Renderer& renderer;
    const SkinnedModel& model;
    std::vector<ComPtr<ID3D12Resource>> images;
};

// Record uploads before Renderer::finishInitialization.
Mesh createGeometry(Renderer& renderer, const std::vector<Vertex>& verts,
                    const std::vector<uint32_t>& indices);

Mesh createMesh(Renderer& renderer, const std::vector<Vertex>& verts,
                const std::vector<uint32_t>& indices, const Texture& texture,
                Renderer::MipMode mode = Renderer::MipMode::Color, const SurfaceMaps* maps = nullptr);
