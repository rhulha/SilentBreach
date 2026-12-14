#include "Mesh.h"
#include "ModelLoader.h"
#include <cmath>
#include <utility>

Mesh createGeometry(Renderer& renderer, const std::vector<Vertex>& verts,
                    const std::vector<uint32_t>& indices) {
    Mesh mesh;
    mesh.vertexBuffer = renderer.createVertexBuffer(verts.data(), verts.size() * sizeof(Vertex));
    mesh.indexBuffer = renderer.createIndexBuffer(indices.data(), indices.size() * sizeof(uint32_t));
    mesh.vertexCount = (uint32_t)verts.size();
    mesh.indexCount = (uint32_t)indices.size();
    return mesh;
}

static Material bindMaps(Renderer& renderer, MaterialMaps maps, const SurfaceMaps* fallback) {
    auto upload = [&](const Texture& t) {
        return renderer.createTexture(t.data.data(), t.width, t.height);
    };
    if (fallback) {
        if (!maps.normal) maps.normal = upload(fallback->normal);
        if (!maps.metallicRoughness) {
            maps.metallicRoughness = upload(fallback->orm);
            if (!maps.occlusion) maps.occlusion = maps.metallicRoughness;
        }
    }
    return renderer.createMaterial(std::move(maps));
}

Mesh createMesh(Renderer& renderer, const std::vector<Vertex>& verts,
                const std::vector<uint32_t>& indices, const Texture& texture,
                Renderer::MipMode mode, const SurfaceMaps* detail) {
    Mesh mesh = createGeometry(renderer, verts, indices);
    MaterialMaps maps;
    maps.baseColor = renderer.createTexture(texture.data.data(), texture.width, texture.height, mode);
    mesh.material = bindMaps(renderer, std::move(maps), detail);
    return mesh;
}

ModelTextures::ModelTextures(Renderer& renderer, const SkinnedModel& model)
    : renderer(renderer), model(model), images(model.images.size()) {}

Material ModelTextures::load(const SkinnedMesh& part, Renderer::MipMode mode, const SurfaceMaps* fallback) {
    MaterialMaps maps;
    auto image = [&](int index, Renderer::MipMode mip = Renderer::MipMode::Color) -> ComPtr<ID3D12Resource> {
        if (index < 0 || size_t(index) >= images.size()) return nullptr;
        const auto& im = model.images[index];
        if (im.pixels.empty()) return nullptr;
        if (!images[index])
            images[index] = renderer.createTexture(im.pixels.data(), im.width, im.height, mip);
        return images[index];
    };
    maps.baseColor = image(part.imageIndex, mode);
    maps.normal = image(part.normalImage);
    maps.metallicRoughness = image(part.metallicRoughnessImage);
    maps.occlusion = image(part.occlusionImage);
    const bool hasNormal = maps.normal != nullptr, hasAO = maps.occlusion != nullptr;
    Material material = bindMaps(renderer, std::move(maps), fallback);
    // Convert linear base factors for the renderer's display-encoded color path.
    auto encode = [](float x) {
        return x <= 0.0031308f ? 12.92f*x : 1.055f*std::pow(x, 1.f/2.4f)-0.055f;
    };
    material.baseColor = {encode(part.color.x), encode(part.color.y), encode(part.color.z), part.alpha};
    if (hasNormal) material.surface.x = part.normalScale;
    if (hasAO) material.surface.w = part.occlusionStrength;
    material.surface.y = part.roughness;
    material.surface.z = part.metallic;
    return material;
}
