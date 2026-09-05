#include "Mesh.h"

Mesh createMesh(Renderer& renderer, const std::vector<Vertex>& verts,
                const std::vector<uint32_t>& indices, const Texture& texture) {
    Mesh mesh;
    mesh.vertexBuffer = renderer.createVertexBuffer(verts.data(), verts.size() * sizeof(Vertex)).Detach();
    mesh.indexBuffer = renderer.createIndexBuffer(indices.data(), indices.size() * sizeof(uint32_t)).Detach();
    mesh.vertexCount = (uint32_t)verts.size();
    mesh.indexCount = (uint32_t)indices.size();
    mesh.texture = renderer.createTexture(texture.data.data(), texture.width, texture.height).Detach();
    mesh.textureSRV = renderer.createTextureSRV(mesh.texture);
    return mesh;
}
