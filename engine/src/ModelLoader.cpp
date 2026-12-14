// cgltf/stb_image use classic CRT string/file calls; silence MSVC /sdl's
// escalation of their C4996 deprecation warnings to errors for this TU.
#define _CRT_SECURE_NO_WARNINGS
#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "ModelLoader.h"
#include <windows.h>
#include <cmath>

using namespace DirectX;

// ---------------------------------------------------------------------------
// Column-major 4x4 matrix helpers (glTF convention) used by the CPU skinner.
// ---------------------------------------------------------------------------
namespace {

using Mat4 = std::array<float, 16>;

Mat4 identity() {
    Mat4 m{};
    m[0] = m[5] = m[10] = m[15] = 1.0f;
    return m;
}

Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int col = 0; col < 4; col++)
        for (int row = 0; row < 4; row++) {
            float sum = 0;
            for (int k = 0; k < 4; k++) sum += a[k * 4 + row] * b[col * 4 + k];
            r[col * 4 + row] = sum;
        }
    return r;
}

XMFLOAT3 transformPoint(const Mat4& m, const XMFLOAT3& v) {
    return {
        m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12],
        m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13],
        m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14],
    };
}

XMFLOAT3 transformVector(const Mat4& m, const XMFLOAT3& v) {
    return {
        m[0] * v.x + m[4] * v.y + m[8] * v.z,
        m[1] * v.x + m[5] * v.y + m[9] * v.z,
        m[2] * v.x + m[6] * v.y + m[10] * v.z,
    };
}

XMFLOAT4 quatSlerp(const XMFLOAT4& a, XMFLOAT4 b, float t) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0.0f) { b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w; d = -d; }
    if (d > 0.9995f) {
        XMFLOAT4 r = {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y),
                      a.z + t * (b.z - a.z), a.w + t * (b.w - a.w)};
        float len = sqrtf(r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w);
        if (len < 1e-8f) return a;
        return {r.x / len, r.y / len, r.z / len, r.w / len};
    }
    float th = acosf(d), s = sinf(th);
    float wa = sinf((1.0f - t) * th) / s, wb = sinf(t * th) / s;
    return {wa * a.x + wb * b.x, wa * a.y + wb * b.y, wa * a.z + wb * b.z, wa * a.w + wb * b.w};
}

Mat4 trsMatrix(const XMFLOAT3& t, const XMFLOAT4& q, const XMFLOAT3& s) {
    Mat4 m = identity();
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    // Rotation (column-major) scaled by S, translation in the last column.
    m[0] = (1 - 2 * (yy + zz)) * s.x; m[1] = (2 * (xy + wz)) * s.x;     m[2] = (2 * (xz - wy)) * s.x;
    m[4] = (2 * (xy - wz)) * s.y;     m[5] = (1 - 2 * (xx + zz)) * s.y; m[6] = (2 * (yz + wx)) * s.y;
    m[8] = (2 * (xz + wy)) * s.z;     m[9] = (2 * (yz - wx)) * s.z;     m[10] = (1 - 2 * (xx + yy)) * s.z;
    m[12] = t.x; m[13] = t.y; m[14] = t.z;
    return m;
}

// Decompose a column-major matrix into translation/rotation/scale so animated
// hierarchies that author nodes with a full "matrix" still pose correctly.
void decomposeMatrix(const Mat4& m, XMFLOAT3& t, XMFLOAT4& q, XMFLOAT3& s) {
    t = {m[12], m[13], m[14]};
    XMFLOAT3 c0 = {m[0], m[1], m[2]}, c1 = {m[4], m[5], m[6]}, c2 = {m[8], m[9], m[10]};
    s.x = sqrtf(c0.x * c0.x + c0.y * c0.y + c0.z * c0.z);
    s.y = sqrtf(c1.x * c1.x + c1.y * c1.y + c1.z * c1.z);
    s.z = sqrtf(c2.x * c2.x + c2.y * c2.y + c2.z * c2.z);
    float r0[3] = {c0.x / s.x, c0.y / s.x, c0.z / s.x};
    float r1[3] = {c1.x / s.y, c1.y / s.y, c1.z / s.y};
    float r2[3] = {c2.x / s.z, c2.y / s.z, c2.z / s.z};
    float tr = r0[0] + r1[1] + r2[2];
    if (tr > 0.0f) {
        float sq = sqrtf(tr + 1.0f) * 2.0f;
        q.w = 0.25f * sq; q.x = (r1[2] - r2[1]) / sq; q.y = (r2[0] - r0[2]) / sq; q.z = (r0[1] - r1[0]) / sq;
    } else if (r0[0] > r1[1] && r0[0] > r2[2]) {
        float sq = sqrtf(1.0f + r0[0] - r1[1] - r2[2]) * 2.0f;
        q.w = (r1[2] - r2[1]) / sq; q.x = 0.25f * sq; q.y = (r1[0] + r0[1]) / sq; q.z = (r2[0] + r0[2]) / sq;
    } else if (r1[1] > r2[2]) {
        float sq = sqrtf(1.0f + r1[1] - r0[0] - r2[2]) * 2.0f;
        q.w = (r2[0] - r0[2]) / sq; q.x = (r1[0] + r0[1]) / sq; q.y = 0.25f * sq; q.z = (r2[1] + r1[2]) / sq;
    } else {
        float sq = sqrtf(1.0f + r2[2] - r0[0] - r1[1]) * 2.0f;
        q.w = (r0[1] - r1[0]) / sq; q.x = (r2[0] + r0[2]) / sq; q.y = (r2[1] + r1[2]) / sq; q.z = 0.25f * sq;
    }
}

std::string resolveFromExe(const std::string& relativePath) {
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir(exe);
    size_t slash = dir.find_last_of("\\/");
    dir = (slash == std::string::npos) ? "." : dir.substr(0, slash);
    return dir + "\\" + relativePath;
}

// Bulk-read an accessor into a flat float vector; returns component count.
int unpackFloats(const cgltf_accessor* acc, std::vector<float>& out) {
    cgltf_size n = cgltf_accessor_unpack_floats(acc, nullptr, 0);
    out.resize(n);
    if (n) cgltf_accessor_unpack_floats(acc, out.data(), n);
    return acc->count ? (int)(n / acc->count) : 0;
}

const cgltf_accessor* findAttribute(const cgltf_primitive& prim, cgltf_attribute_type type, int set) {
    for (cgltf_size i = 0; i < prim.attributes_count; i++)
        if (prim.attributes[i].type == type && prim.attributes[i].index == set)
            return prim.attributes[i].data;
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// Loading (cgltf) + CPU skinning runtime.
// ---------------------------------------------------------------------------
int SkinnedModel::findAnimation(const std::string& name) const {
    for (size_t i = 0; i < animations.size(); i++)
        if (animations[i].name == name) return (int)i;
    return -1;
}

int SkinnedModel::findNode(const std::string& name) const {
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].name == name) return static_cast<int>(i);
    return -1;
}

static bool readGlb(const std::string& relativePath, SkinnedModel& out) {
    std::string full = resolveFromExe(relativePath);
    cgltf_options options = {};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&options, full.c_str(), &data) != cgltf_result_success) return false;
    if (cgltf_load_buffers(&options, data, full.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }

    // Node hierarchy (transforms + children + roots). cgltf hands us TRS or a
    // matrix per node; decompose matrices so posing is uniform.
    out.nodes.resize(data->nodes_count);
    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        const cgltf_node& n = data->nodes[i];
        GltfNode& gn = out.nodes[i];
        if (n.name) gn.name = n.name;
        if (n.has_matrix) {
            Mat4 m;
            for (int k = 0; k < 16; k++) m[k] = n.matrix[k];
            decomposeMatrix(m, gn.translation, gn.rotation, gn.scale);
        } else {
            if (n.has_translation) gn.translation = {n.translation[0], n.translation[1], n.translation[2]};
            if (n.has_rotation) gn.rotation = {n.rotation[0], n.rotation[1], n.rotation[2], n.rotation[3]};
            if (n.has_scale) gn.scale = {n.scale[0], n.scale[1], n.scale[2]};
        }
        for (cgltf_size c = 0; c < n.children_count; c++)
            gn.children.push_back((int)(n.children[c] - data->nodes));
        if (!n.parent) out.roots.push_back((int)i);
    }

    // Skins: joint node list + inverse bind matrices.
    out.skins.resize(data->skins_count);
    for (cgltf_size i = 0; i < data->skins_count; i++) {
        const cgltf_skin& sk = data->skins[i];
        GltfSkin& gs = out.skins[i];
        for (cgltf_size j = 0; j < sk.joints_count; j++)
            gs.joints.push_back((int)(sk.joints[j] - data->nodes));
        gs.inverseBind.resize(sk.joints_count, identity());
        if (sk.inverse_bind_matrices)
            for (cgltf_size j = 0; j < sk.joints_count; j++)
                cgltf_accessor_read_float(sk.inverse_bind_matrices, j, gs.inverseBind[j].data(), 16);
    }

    // Animations: samplers (keyframes) + channels (which node/property they drive).
    for (cgltf_size a = 0; a < data->animations_count; a++) {
        const cgltf_animation& an = data->animations[a];
        GltfAnimation ga;
        if (an.name) ga.name = an.name;
        ga.samplers.resize(an.samplers_count);
        for (cgltf_size si = 0; si < an.samplers_count; si++) {
            unpackFloats(an.samplers[si].input, ga.samplers[si].input);
            ga.samplers[si].components = unpackFloats(an.samplers[si].output, ga.samplers[si].output);
        }
        for (cgltf_size ci = 0; ci < an.channels_count; ci++) {
            const cgltf_animation_channel& c = an.channels[ci];
            if (!c.target_node || c.target_path == cgltf_animation_path_type_weights) continue;
            AnimChannel ac;
            ac.node = (int)(c.target_node - data->nodes);
            ac.sampler = (int)(c.sampler - an.samplers);
            ac.path = (c.target_path == cgltf_animation_path_type_rotation) ? 1
                    : (c.target_path == cgltf_animation_path_type_scale) ? 2 : 0;
            ga.channels.push_back(ac);
        }
        for (const AnimSampler& s : ga.samplers)
            if (!s.input.empty()) ga.duration = fmaxf(ga.duration, s.input.back());
        out.animations.push_back(std::move(ga));
    }

    // Decode embedded material textures with stb_image (RGBA).
    out.images.resize(data->images_count);
    for (cgltf_size i = 0; i < data->images_count; i++) {
        const cgltf_image& img = data->images[i];
        if (!img.buffer_view) continue; // external URIs unsupported (this GLB embeds all)
        const uint8_t* bytes = (const uint8_t*)img.buffer_view->buffer->data + img.buffer_view->offset;
        int w = 0, h = 0, comp = 0;
        stbi_uc* px = stbi_load_from_memory(bytes, (int)img.buffer_view->size, &w, &h, &comp, 4);
        if (px) {
            out.images[i].width = w;
            out.images[i].height = h;
            out.images[i].pixels.assign((const uint32_t*)px, (const uint32_t*)px + (size_t)w * h);
            stbi_image_free(px);
        }
    }

    // Skinned meshes: geometry stays in bind-pose mesh space (the joints place
    // it), plus per-vertex UVs, joints, and weights.
    for (cgltf_size ni = 0; ni < data->nodes_count; ni++) {
        const cgltf_node& node = data->nodes[ni];
        if (!node.mesh) continue;
        int skinIdx = node.skin ? (int)(node.skin - data->skins) : -1;
        for (cgltf_size p = 0; p < node.mesh->primitives_count; p++) {
            const cgltf_primitive& prim = node.mesh->primitives[p];
            const cgltf_accessor* pos = findAttribute(prim, cgltf_attribute_type_position, 0);
            if (!pos) continue;
            const cgltf_accessor* nrm = findAttribute(prim, cgltf_attribute_type_normal, 0);
            const cgltf_accessor* uv = findAttribute(prim, cgltf_attribute_type_texcoord, 0);
            const cgltf_accessor* joints = findAttribute(prim, cgltf_attribute_type_joints, 0);
            const cgltf_accessor* weights = findAttribute(prim, cgltf_attribute_type_weights, 0);

            SkinnedMesh sm;
            sm.skin = skinIdx;
            sm.node = (int)ni;
            sm.vertices.resize(pos->count);
            for (cgltf_size v = 0; v < pos->count; v++) {
                SkinnedVertex& sv = sm.vertices[v];
                float t[4] = {0, 0, 0, 0};
                cgltf_accessor_read_float(pos, v, t, 3);
                sv.position = {t[0], t[1], t[2]};
                if (nrm) { cgltf_accessor_read_float(nrm, v, t, 3); sv.normal = {t[0], t[1], t[2]}; }
                else sv.normal = {0, 1, 0};
                if (uv) { cgltf_accessor_read_float(uv, v, t, 2); sv.uv = {t[0], t[1]}; }
                else sv.uv = {0, 0};
                if (joints) {
                    cgltf_uint ju[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(joints, v, ju, 4);
                    for (int k = 0; k < 4; k++) sv.joints[k] = (uint16_t)ju[k];
                }
                if (weights) {
                    cgltf_accessor_read_float(weights, v, t, 4);
                    for (int k = 0; k < 4; k++) sv.weights[k] = t[k];
                }
            }

            if (prim.indices) {
                sm.indices.resize(prim.indices->count);
                for (cgltf_size i = 0; i < prim.indices->count; i++)
                    sm.indices[i] = (uint32_t)cgltf_accessor_read_index(prim.indices, i);
            }

            if (prim.material) {
                sm.materialIndex = static_cast<int>(prim.material - data->materials);
                if (prim.material->name) sm.materialName = prim.material->name;
                auto image = [&](const cgltf_texture_view& view) {
                    if (view.texcoord != 0 || !view.texture || !view.texture->image) return -1;
                    return int(view.texture->image - data->images);
                };
                sm.normalImage = image(prim.material->normal_texture);
                sm.normalScale = prim.material->normal_texture.scale;
                sm.occlusionImage = image(prim.material->occlusion_texture);
                sm.occlusionStrength = prim.material->occlusion_texture.scale;
                const cgltf_pbr_metallic_roughness& pbr = prim.material->pbr_metallic_roughness;
                sm.color = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2]};
                sm.alpha = pbr.base_color_factor[3];
                sm.imageIndex = image(pbr.base_color_texture);
                sm.metallicRoughnessImage = image(pbr.metallic_roughness_texture);
                sm.metallic = pbr.metallic_factor;
                sm.roughness = pbr.roughness_factor;
            }
            out.meshes.push_back(std::move(sm));
        }
    }

    cgltf_free(data);
    return true;
}

bool loadSkinnedGlb(const std::string& relativePath, SkinnedModel& out) {
    return readGlb(relativePath, out) && !out.meshes.empty();
}

bool appendAnimationClips(const std::string& path, SkinnedModel& target) {
    SkinnedModel source;
    if (!readGlb(path, source) || source.animations.empty()) return false;
    for (auto& clip : source.animations) {
        for (auto& channel : clip.channels) {
            const auto& name = source.nodes[channel.node].name;
            channel.node = target.findNode(name);
            if (name.empty() || channel.node < 0) return false;
        }
    }
    for (auto& clip : source.animations) target.animations.push_back(std::move(clip));
    return true;
}

void sampleAnimation(const SkinnedModel& model, int animIndex, float time,
                     std::vector<GltfLocalPose>& outPose, bool loop) {
    size_t n = model.nodes.size();
    outPose.resize(n);
    for (size_t i = 0; i < n; i++) {
        outPose[i] = {model.nodes[i].translation, model.nodes[i].rotation, model.nodes[i].scale};
    }

    if (animIndex >= 0 && animIndex < (int)model.animations.size()) {
        const GltfAnimation& anim = model.animations[animIndex];
        float dur = anim.duration > 0.0f ? anim.duration : 1.0f;
        float t = loop ? fmodf(time, dur) : fmaxf(0.0f, fminf(time, anim.duration));
        if (loop && t < 0.0f) t += dur;
        for (const AnimChannel& ch : anim.channels) {
            const AnimSampler& s = anim.samplers[ch.sampler];
            if (s.input.empty() || ch.node < 0 || ch.node >= (int)n) continue;

            int i0, i1;
            float f;
            if (t <= s.input.front()) { i0 = i1 = 0; f = 0.0f; }
            else if (t >= s.input.back()) { i0 = i1 = (int)s.input.size() - 1; f = 0.0f; }
            else {
                int i = 0;
                while (i + 1 < (int)s.input.size() && s.input[i + 1] < t) i++;
                i0 = i; i1 = i + 1;
                f = (t - s.input[i0]) / (s.input[i1] - s.input[i0]);
            }

            if (ch.path == 1) { // rotation (quaternion)
                const float* a = &s.output[(size_t)i0 * 4];
                const float* b = &s.output[(size_t)i1 * 4];
                outPose[ch.node].rotation = quatSlerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, f);
            } else {
                const float* a = &s.output[(size_t)i0 * 3];
                const float* b = &s.output[(size_t)i1 * 3];
                XMFLOAT3 v = {a[0] + f * (b[0] - a[0]), a[1] + f * (b[1] - a[1]), a[2] + f * (b[2] - a[2])};
                if (ch.path == 2) outPose[ch.node].scale = v; else outPose[ch.node].translation = v;
            }
        }
    }

}

void blendAnimationPose(const std::vector<GltfLocalPose>& from,
                        std::vector<GltfLocalPose>& to, float alpha) {
    if (from.size() != to.size()) return;
    alpha = fmaxf(0.0f, fminf(alpha, 1.0f));
    if (alpha == 0.0f) { to = from; return; }
    if (alpha == 1.0f) return;
    auto lerp = [alpha](const XMFLOAT3& a, const XMFLOAT3& b) {
        return XMFLOAT3{a.x + (b.x-a.x)*alpha, a.y + (b.y-a.y)*alpha, a.z + (b.z-a.z)*alpha};
    };
    for (size_t i = 0; i < to.size(); ++i) {
        to[i].translation = lerp(from[i].translation, to[i].translation);
        to[i].rotation = quatSlerp(from[i].rotation, to[i].rotation, alpha);
        to[i].scale = lerp(from[i].scale, to[i].scale);
    }
}

void buildPoseGlobals(const SkinnedModel& model, const std::vector<GltfLocalPose>& pose,
                      std::vector<GltfMat>& outGlobals) {
    size_t n = model.nodes.size();
    std::vector<Mat4> local(n);
    for (size_t i = 0; i < n; i++) local[i] = trsMatrix(pose[i].translation, pose[i].rotation, pose[i].scale);

    outGlobals.assign(n, identity());
    struct Item { int node; Mat4 parent; };
    std::vector<Item> stack;
    for (int r : model.roots) stack.push_back({r, identity()});
    while (!stack.empty()) {
        Item it = stack.back();
        stack.pop_back();
        Mat4 g = multiply(it.parent, local[it.node]);
        outGlobals[it.node] = g;
        for (int c : model.nodes[it.node].children) stack.push_back({c, g});
    }
}

void poseAnimation(const SkinnedModel& model, int animIndex, float time,
                   std::vector<GltfMat>& outGlobals, bool loop) {
    std::vector<GltfLocalPose> pose;
    sampleAnimation(model, animIndex, time, pose, loop);
    buildPoseGlobals(model, pose, outGlobals);
}

void buildJointMatrices(const SkinnedModel& model, int skinIndex,
                        const std::vector<GltfMat>& globals,
                        std::vector<GltfMat>& outJointMats) {
    if (skinIndex < 0 || skinIndex >= (int)model.skins.size()) { outJointMats.clear(); return; }
    const GltfSkin& skin = model.skins[skinIndex];
    outJointMats.resize(skin.joints.size());
    for (size_t j = 0; j < skin.joints.size(); j++)
        outJointMats[j] = multiply(globals[skin.joints[j]], skin.inverseBind[j]);
}

void skinMesh(const SkinnedMesh& mesh, const std::vector<GltfMat>& jointMats,
              std::vector<XMFLOAT3>& outPositions, std::vector<XMFLOAT3>& outNormals) {
    outPositions.resize(mesh.vertices.size());
    outNormals.resize(mesh.vertices.size());
    for (size_t v = 0; v < mesh.vertices.size(); v++) {
        const SkinnedVertex& sv = mesh.vertices[v];
        Mat4 acc{};
        float wsum = 0.0f;
        for (int i = 0; i < 4; i++) {
            float w = sv.weights[i];
            if (w <= 0.0f) continue;
            int j = sv.joints[i];
            if (j < 0 || j >= (int)jointMats.size()) continue;
            const Mat4& jm = jointMats[j];
            for (int k = 0; k < 16; k++) acc[k] += w * jm[k];
            wsum += w;
        }
        if (wsum < 1e-6f) acc = identity();
        else if (fabsf(wsum - 1.0f) > 1e-4f)
            for (int k = 0; k < 16; k++) acc[k] /= wsum;
        outPositions[v] = transformPoint(acc, sv.position);
        outNormals[v] = transformVector(acc, sv.normal);
    }
}
