#pragma once
#include <directxmath.h>
#include <array>
#include <vector>
#include <string>
#include <cstdint>

// ---------------------------------------------------------------------------
// Skinned (skeletal-animation) glTF-binary loading, built on cgltf (parsing)
// and stb_image (texture decode). glTF stores vertices in bind-pose mesh space
// plus, per vertex, up to four influencing joints and their weights. An
// animation drives node transforms; the CPU skinner below poses the skeleton
// and blends the vertices each frame. Matrices are column-major (glTF order).
// ---------------------------------------------------------------------------
using GltfMat = std::array<float, 16>;

struct SkinnedVertex {
    DirectX::XMFLOAT3 position;      // bind-pose, mesh space (glTF right-handed)
    DirectX::XMFLOAT3 normal;
    DirectX::XMFLOAT2 uv;            // TEXCOORD_0
    uint16_t joints[4] = {0, 0, 0, 0}; // indices into the mesh's skin.joints
    float weights[4] = {0, 0, 0, 0};
};

struct SkinnedMesh {
    std::vector<SkinnedVertex> vertices;
    std::vector<uint32_t> indices;
    DirectX::XMFLOAT3 color = {1, 1, 1}; // material base-color factor
    int skin = -1;
    int node = -1;                  // source node — its global transform places unskinned meshes
    float alpha = 1, roughness = 1, metallic = 1, normalScale = 1, occlusionStrength = 1;
    int normalImage = -1, metallicRoughnessImage = -1, occlusionImage = -1;
    int materialIndex = -1;
    std::string materialName;
    int imageIndex = -1;            // base-color texture, index into SkinnedModel::images
};

// A decoded RGBA texture (8 bits/channel, R,G,B,A byte order = R8G8B8A8_UNORM).
struct GltfImage {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
};

struct GltfNode {
    std::string name;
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
    std::vector<GltfImage> images; // decoded material textures
    std::vector<int> roots;        // top-level scene nodes

    int findNode(const std::string& name) const;
    int findAnimation(const std::string& name) const;
};

bool loadSkinnedGlb(const std::string& relativePath, SkinnedModel& out);

// Animation-only GLBs may order the same rig differently. Match tracks by node name.
bool appendAnimationClips(const std::string& relativePath, SkinnedModel& target);

struct GltfLocalPose {
    DirectX::XMFLOAT3 translation;
    DirectX::XMFLOAT4 rotation;
    DirectX::XMFLOAT3 scale;
};

// Sample local TRS so transitions can blend rotations without shearing bones.
// loop=false clamps to the first/last keyframe; index < 0 gives the bind pose.
void sampleAnimation(const SkinnedModel& model, int animIndex, float time,
                     std::vector<GltfLocalPose>& outPose, bool loop = true);
// Blend a same-skeleton snapshot into a sampled pose, in place (alpha 0..1).
void blendAnimationPose(const std::vector<GltfLocalPose>& from,
                        std::vector<GltfLocalPose>& to, float alpha);
void buildPoseGlobals(const SkinnedModel& model, const std::vector<GltfLocalPose>& pose,
                      std::vector<GltfMat>& outGlobals);

// Pose every node's global transform. Loops by default for locomotion clips.
void poseAnimation(const SkinnedModel& model, int animIndex, float time,
                   std::vector<GltfMat>& outGlobals, bool loop = true);

// Build the skinning matrices for one skin from posed node globals.
void buildJointMatrices(const SkinnedModel& model, int skinIndex,
                        const std::vector<GltfMat>& globals,
                        std::vector<GltfMat>& outJointMats);

// Blend each vertex by its joints, producing posed mesh-space positions/normals.
void skinMesh(const SkinnedMesh& mesh, const std::vector<GltfMat>& jointMats,
              std::vector<DirectX::XMFLOAT3>& outPositions,
              std::vector<DirectX::XMFLOAT3>& outNormals);
