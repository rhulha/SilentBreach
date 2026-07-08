#pragma once
#include <directxmath.h>
#include <array>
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

// ---------------------------------------------------------------------------
// Skinned (skeletal-animation) loading. glTF stores vertices in bind-pose mesh
// space plus, per vertex, up to four influencing joints and their weights. An
// animation drives node transforms; the CPU skinner below poses the skeleton
// and blends the vertices each frame. Matrices are column-major (glTF order).
// ---------------------------------------------------------------------------
using GltfMat = std::array<float, 16>;

struct SkinnedVertex {
    DirectX::XMFLOAT3 position;      // bind-pose, mesh space (glTF right-handed)
    DirectX::XMFLOAT3 normal;
    uint16_t joints[4] = {0, 0, 0, 0}; // indices into the mesh's skin.joints
    float weights[4] = {0, 0, 0, 0};
};

struct SkinnedMesh {
    std::vector<SkinnedVertex> vertices;
    std::vector<uint32_t> indices;
    DirectX::XMFLOAT3 color = {0.8f, 0.8f, 0.8f};
    int skin = -1;
};

struct GltfNode {
    DirectX::XMFLOAT3 translation = {0, 0, 0};
    DirectX::XMFLOAT4 rotation = {0, 0, 0, 1}; // quaternion xyzw
    DirectX::XMFLOAT3 scale = {1, 1, 1};
    std::vector<int> children;
};

struct GltfSkin {
    std::vector<int> joints;          // node index per joint
    std::vector<GltfMat> inverseBind; // one per joint, aligned with joints
};

struct AnimSampler {
    std::vector<float> input;   // keyframe times (seconds)
    std::vector<float> output;  // flattened values, `components` per keyframe
    int components = 0;         // 3 (translation/scale) or 4 (rotation)
};

struct AnimChannel {
    int node = -1;
    int path = 0; // 0 = translation, 1 = rotation, 2 = scale
    int sampler = -1;
};

struct GltfAnimation {
    std::string name;
    std::vector<AnimSampler> samplers;
    std::vector<AnimChannel> channels;
    float duration = 0.0f;
};

struct SkinnedModel {
    std::vector<SkinnedMesh> meshes;
    std::vector<GltfNode> nodes;
    std::vector<GltfSkin> skins;
    std::vector<GltfAnimation> animations;
    std::vector<int> roots; // top-level scene nodes

    int findAnimation(const std::string& name) const;
};

bool loadSkinnedGlb(const std::string& relativePath, SkinnedModel& out);

// Pose every node's global transform for `animIndex` at `time` (seconds, looped
// over the clip). Pass animIndex < 0 for the static bind pose.
void poseAnimation(const SkinnedModel& model, int animIndex, float time,
                   std::vector<GltfMat>& outGlobals);

// Build the skinning matrices for one skin from posed node globals.
void buildJointMatrices(const SkinnedModel& model, int skinIndex,
                        const std::vector<GltfMat>& globals,
                        std::vector<GltfMat>& outJointMats);

// Blend each vertex by its joints, producing posed mesh-space positions/normals.
void skinMesh(const SkinnedMesh& mesh, const std::vector<GltfMat>& jointMats,
              std::vector<DirectX::XMFLOAT3>& outPositions,
              std::vector<DirectX::XMFLOAT3>& outNormals);
