#pragma once
#include <directxmath.h>
#include <vector>
#include <string>
#include <cstdint>

// Minimal glTF-binary (.glb) loader: extracts per-mesh geometry (positions,
// normals, indices) with node transforms baked in, plus each material's base
// color. Only what this project needs — no image/animation/skin support.
struct ModelMeshData {
    std::vector<DirectX::XMFLOAT3> positions;
    std::vector<DirectX::XMFLOAT3> normals;
    std::vector<uint32_t> indices;
    DirectX::XMFLOAT3 color = {0.8f, 0.8f, 0.8f};
};

struct ModelData {
    std::vector<ModelMeshData> meshes;
};

bool loadGlb(const std::string& relativePath, ModelData& out);
