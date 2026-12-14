#include "Mesh.h"
#include "ModelLoader.h"
#include <cmath>

Mesh createGeometry(Renderer& renderer, const std::vector<Vertex>& verts,
                    const std::vector<uint32_t>& indices) {
    Mesh mesh;
    mesh.vertexBuffer = renderer.createVertexBuffer(verts.data(), verts.size() * sizeof(Vertex)).Detach();
    mesh.indexBuffer = renderer.createIndexBuffer(indices.data(), indices.size() * sizeof(uint32_t)).Detach();
    mesh.vertexCount = (uint32_t)verts.size();
    mesh.indexCount = (uint32_t)indices.size();
    return mesh;
}

static void bindMaps(Renderer& renderer, Mesh& mesh, const SurfaceMaps* fallback) {
    auto upload = [&](const Texture& t) {
        return renderer.createTexture(t.data.data(), t.width, t.height).Detach();
    };
    if (fallback) {
        if (!mesh.normalMap) mesh.normalMap = upload(fallback->normal);
        if (!mesh.metallicRoughnessMap) {
            mesh.metallicRoughnessMap = upload(fallback->orm);
            if (!mesh.occlusionMap) mesh.occlusionMap = mesh.metallicRoughnessMap;
        }
    }
    mesh.material = renderer.createMaterial(mesh.texture, mesh.normalMap,
                                          mesh.metallicRoughnessMap, mesh.occlusionMap);
}

Mesh createMesh(Renderer& renderer, const std::vector<Vertex>& verts,
                const std::vector<uint32_t>& indices, const Texture& texture,
                Renderer::MipMode mode, const SurfaceMaps* maps) {
    Mesh mesh = createGeometry(renderer, verts, indices);
    mesh.texture = renderer.createTexture(texture.data.data(), texture.width, texture.height, mode).Detach();
    bindMaps(renderer, mesh, maps);
    return mesh;
}

void ModelTextures::bind(Renderer& renderer, Mesh& mesh, const SkinnedModel& model,
                         const SkinnedMesh& part, Renderer::MipMode mode, const SurfaceMaps* fallback) {
    images.resize(model.images.size());
    auto image = [&](int index, Renderer::MipMode mip = Renderer::MipMode::Color) -> ID3D12Resource* {
        if (index < 0 || size_t(index) >= images.size()) return nullptr;
        const auto& im = model.images[index];
        if (im.pixels.empty()) return nullptr;
        if (!images[index])
            images[index] = renderer.createTexture(im.pixels.data(), im.width, im.height, mip).Detach();
        return images[index];
    };
    mesh.texture = image(part.imageIndex, mode);
    mesh.normalMap = image(part.normalImage);
    mesh.metallicRoughnessMap = image(part.metallicRoughnessImage);
    mesh.occlusionMap = image(part.occlusionImage);
    const bool hasNormal = mesh.normalMap != nullptr, hasAO = mesh.occlusionMap != nullptr;
    bindMaps(renderer, mesh, fallback);
    // Convert linear base factors for the renderer's display-encoded color path.
    auto encode = [](float x) {
        return x <= 0.0031308f ? 12.92f*x : 1.055f*std::pow(x, 1.f/2.4f)-0.055f;
    };
    auto& material = mesh.material;
    material.baseColor = {encode(part.color.x), encode(part.color.y), encode(part.color.z), part.alpha};
    if (hasNormal) material.surface.x = part.normalScale;
    if (hasAO) material.surface.w = part.occlusionStrength;
    material.surface.y = part.roughness;
    material.surface.z = part.metallic;
}
