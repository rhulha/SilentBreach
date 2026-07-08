#include "ModelLoader.h"
#include <windows.h>
#include <fstream>
#include <map>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdlib>

using namespace DirectX;

// ---------------------------------------------------------------------------
// Tiny JSON parser (enough for glTF: objects, arrays, strings, numbers, bools).
// ---------------------------------------------------------------------------
namespace {

struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    double num = 0;
    bool boolean = false;
    std::string str;
    std::vector<Json> arr;
    std::map<std::string, Json> obj;

    const Json* find(const char* key) const {
        if (type != Obj) return nullptr;
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }
    double asNum(double def = 0) const { return type == Num ? num : def; }
    int asInt(int def = 0) const { return type == Num ? (int)num : def; }
    size_t size() const { return type == Arr ? arr.size() : 0; }
};

struct JsonParser {
    const char* p;
    const char* end;

    void skipWs() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    }

    bool parse(Json& out) {
        skipWs();
        if (p >= end) return false;
        char c = *p;
        if (c == '{') return parseObj(out);
        if (c == '[') return parseArr(out);
        if (c == '"') { out.type = Json::Str; return parseStr(out.str); }
        if (c == 't' || c == 'f') return parseBool(out);
        if (c == 'n') { p += 4; out.type = Json::Null; return true; }
        return parseNum(out);
    }

    bool parseStr(std::string& s) {
        p++; // opening quote
        while (p < end && *p != '"') {
            if (*p == '\\') {
                p++;
                if (p >= end) return false;
                switch (*p) {
                    case 'n': s += '\n'; break;
                    case 't': s += '\t'; break;
                    case 'r': s += '\r'; break;
                    case 'b': s += '\b'; break;
                    case 'f': s += '\f'; break;
                    case '/': s += '/'; break;
                    case '\\': s += '\\'; break;
                    case '"': s += '"'; break;
                    case 'u': p += 4; s += '?'; break; // non-ASCII not needed
                    default: s += *p; break;
                }
                p++;
            } else {
                s += *p++;
            }
        }
        if (p < end) p++; // closing quote
        return true;
    }

    bool parseNum(Json& out) {
        char* np = nullptr;
        out.num = strtod(p, &np);
        if (np == p) return false;
        p = np;
        out.type = Json::Num;
        return true;
    }

    bool parseBool(Json& out) {
        out.type = Json::Bool;
        if (*p == 't') { out.boolean = true; p += 4; }
        else { out.boolean = false; p += 5; }
        return true;
    }

    bool parseArr(Json& out) {
        out.type = Json::Arr;
        p++; // [
        skipWs();
        if (p < end && *p == ']') { p++; return true; }
        while (p < end) {
            Json v;
            if (!parse(v)) return false;
            out.arr.push_back(std::move(v));
            skipWs();
            if (p < end && *p == ',') { p++; skipWs(); continue; }
            break;
        }
        if (p < end && *p == ']') p++;
        return true;
    }

    bool parseObj(Json& out) {
        out.type = Json::Obj;
        p++; // {
        skipWs();
        if (p < end && *p == '}') { p++; return true; }
        while (p < end) {
            skipWs();
            if (*p != '"') return false;
            std::string key;
            parseStr(key);
            skipWs();
            if (p >= end || *p != ':') return false;
            p++;
            Json v;
            if (!parse(v)) return false;
            out.obj.emplace(std::move(key), std::move(v));
            skipWs();
            if (p < end && *p == ',') { p++; continue; }
            break;
        }
        if (p < end && *p == '}') p++;
        return true;
    }
};

// ---------------------------------------------------------------------------
// Column-major 4x4 matrix helpers (glTF convention).
// ---------------------------------------------------------------------------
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

Mat4 nodeLocalMatrix(const Json& node) {
    if (const Json* m = node.find("matrix")) {
        Mat4 r{};
        for (int i = 0; i < 16 && i < (int)m->size(); i++) r[i] = (float)m->arr[i].asNum();
        return r;
    }

    Mat4 T = identity(), R = identity(), S = identity();
    if (const Json* t = node.find("translation")) {
        T[12] = (float)t->arr[0].asNum();
        T[13] = (float)t->arr[1].asNum();
        T[14] = (float)t->arr[2].asNum();
    }
    if (const Json* q = node.find("rotation")) {
        float x = (float)q->arr[0].asNum(), y = (float)q->arr[1].asNum();
        float z = (float)q->arr[2].asNum(), w = (float)q->arr[3].asNum();
        R[0] = 1 - 2 * (y * y + z * z); R[1] = 2 * (x * y + w * z);     R[2] = 2 * (x * z - w * y);
        R[4] = 2 * (x * y - w * z);     R[5] = 1 - 2 * (x * x + z * z); R[6] = 2 * (y * z + w * x);
        R[8] = 2 * (x * z + w * y);     R[9] = 2 * (y * z - w * x);     R[10] = 1 - 2 * (x * x + y * y);
    }
    if (const Json* s = node.find("scale")) {
        S[0] = (float)s->arr[0].asNum();
        S[5] = (float)s->arr[1].asNum();
        S[10] = (float)s->arr[2].asNum();
    }
    return multiply(T, multiply(R, S));
}

// ---------------------------------------------------------------------------
// Accessor reading against the GLB binary chunk.
// ---------------------------------------------------------------------------
int componentSize(int type) {
    switch (type) {
        case 5120: case 5121: return 1;
        case 5122: case 5123: return 2;
        case 5125: case 5126: return 4;
    }
    return 0;
}

int typeComponents(const std::string& t) {
    if (t == "SCALAR") return 1;
    if (t == "VEC2") return 2;
    if (t == "VEC3") return 3;
    if (t == "VEC4") return 4;
    if (t == "MAT4") return 16;
    return 0;
}

struct GltfContext {
    const Json* root = nullptr;
    const uint8_t* bin = nullptr;
    size_t binLen = 0;

    const uint8_t* accessorBase(const Json& accessor, int& stride, int& compType, int& count) const {
        int bvIndex = accessor.find("bufferView")->asInt();
        const Json& bv = root->find("bufferViews")->arr[bvIndex];
        int bvOffset = bv.find("byteOffset") ? bv.find("byteOffset")->asInt() : 0;
        int accOffset = accessor.find("byteOffset") ? accessor.find("byteOffset")->asInt() : 0;
        compType = accessor.find("componentType")->asInt();
        count = accessor.find("count")->asInt();
        int comps = typeComponents(accessor.find("type")->str);
        int elemSize = comps * componentSize(compType);
        stride = bv.find("byteStride") ? bv.find("byteStride")->asInt() : elemSize;
        return bin + bvOffset + accOffset;
    }
};

void readVec3(const GltfContext& ctx, const Json& accessor, std::vector<XMFLOAT3>& out) {
    int stride = 0, compType = 0, count = 0;
    const uint8_t* base = ctx.accessorBase(accessor, stride, compType, count);
    out.resize(count);
    for (int i = 0; i < count; i++) {
        const float* f = reinterpret_cast<const float*>(base + (size_t)i * stride);
        out[i] = {f[0], f[1], f[2]};
    }
}

void readIndices(const GltfContext& ctx, const Json& accessor, std::vector<uint32_t>& out) {
    int stride = 0, compType = 0, count = 0;
    const uint8_t* base = ctx.accessorBase(accessor, stride, compType, count);
    out.resize(count);
    for (int i = 0; i < count; i++) {
        const uint8_t* e = base + (size_t)i * stride;
        if (compType == 5121) out[i] = *e;
        else if (compType == 5123) out[i] = *reinterpret_cast<const uint16_t*>(e);
        else out[i] = *reinterpret_cast<const uint32_t*>(e);
    }
}

// Read one scalar component as float, honoring glTF's integer/normalized types.
float compAsFloat(const uint8_t* p, int compType) {
    switch (compType) {
        case 5126: return *reinterpret_cast<const float*>(p);
        case 5120: return fmaxf(*reinterpret_cast<const int8_t*>(p) / 127.0f, -1.0f);
        case 5121: return *reinterpret_cast<const uint8_t*>(p) / 255.0f;
        case 5122: return fmaxf(*reinterpret_cast<const int16_t*>(p) / 32767.0f, -1.0f);
        case 5123: return *reinterpret_cast<const uint16_t*>(p) / 65535.0f;
        case 5125: return (float)*reinterpret_cast<const uint32_t*>(p);
    }
    return 0.0f;
}

// Flatten an accessor into floats; returns component count (1/2/3/4) per element.
int readFloats(const GltfContext& ctx, const Json& accessor, std::vector<float>& out) {
    int stride = 0, compType = 0, count = 0;
    const uint8_t* base = ctx.accessorBase(accessor, stride, compType, count);
    int comps = typeComponents(accessor.find("type")->str);
    int csz = componentSize(compType);
    out.resize((size_t)count * comps);
    for (int i = 0; i < count; i++) {
        const uint8_t* e = base + (size_t)i * stride;
        for (int c = 0; c < comps; c++) out[(size_t)i * comps + c] = compAsFloat(e + c * csz, compType);
    }
    return comps;
}

void readMat4(const GltfContext& ctx, const Json& accessor, std::vector<Mat4>& out) {
    int stride = 0, compType = 0, count = 0;
    const uint8_t* base = ctx.accessorBase(accessor, stride, compType, count);
    out.resize(count);
    for (int i = 0; i < count; i++) {
        const float* f = reinterpret_cast<const float*>(base + (size_t)i * stride);
        for (int k = 0; k < 16; k++) out[i][k] = f[k];
    }
}

void readJoints(const GltfContext& ctx, const Json& accessor, std::vector<std::array<uint16_t, 4>>& out) {
    int stride = 0, compType = 0, count = 0;
    const uint8_t* base = ctx.accessorBase(accessor, stride, compType, count);
    int csz = componentSize(compType);
    out.resize(count);
    for (int i = 0; i < count; i++) {
        const uint8_t* e = base + (size_t)i * stride;
        for (int c = 0; c < 4; c++) {
            const uint8_t* q = e + c * csz;
            out[i][c] = (compType == 5123) ? *reinterpret_cast<const uint16_t*>(q) : *q;
        }
    }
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

void collectChildren(const Json& nodes, std::vector<bool>& isChild) {
    for (size_t i = 0; i < nodes.size(); i++) {
        if (const Json* ch = nodes.arr[i].find("children"))
            for (const Json& c : ch->arr) isChild[c.asInt()] = true;
    }
}

void processNode(const GltfContext& ctx, int nodeIndex, const Mat4& parent, ModelData& out) {
    const Json& nodes = *ctx.root->find("nodes");
    const Json& node = nodes.arr[nodeIndex];
    Mat4 world = multiply(parent, nodeLocalMatrix(node));

    if (const Json* meshRef = node.find("mesh")) {
        const Json& mesh = ctx.root->find("meshes")->arr[meshRef->asInt()];
        for (const Json& prim : mesh.find("primitives")->arr) {
            const Json* attribs = prim.find("attributes");
            const Json* posRef = attribs ? attribs->find("POSITION") : nullptr;
            if (!posRef) continue;

            ModelMeshData md;
            const Json& accessors = *ctx.root->find("accessors");
            readVec3(ctx, accessors.arr[posRef->asInt()], md.positions);
            for (auto& p : md.positions) p = transformPoint(world, p);

            if (const Json* nRef = attribs->find("NORMAL")) {
                readVec3(ctx, accessors.arr[nRef->asInt()], md.normals);
                for (auto& n : md.normals) n = transformVector(world, n);
            }
            if (const Json* iRef = prim.find("indices"))
                readIndices(ctx, accessors.arr[iRef->asInt()], md.indices);

            if (const Json* matRef = prim.find("material")) {
                const Json& mat = ctx.root->find("materials")->arr[matRef->asInt()];
                if (const Json* pbr = mat.find("pbrMetallicRoughness"))
                    if (const Json* bcf = pbr->find("baseColorFactor"))
                        md.color = {(float)bcf->arr[0].asNum(1), (float)bcf->arr[1].asNum(1),
                                    (float)bcf->arr[2].asNum(1)};
            }
            out.meshes.push_back(std::move(md));
        }
    }

    if (const Json* children = node.find("children"))
        for (const Json& c : children->arr) processNode(ctx, c.asInt(), world, out);
}

std::string resolveFromExe(const std::string& relativePath) {
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir(exe);
    size_t slash = dir.find_last_of("\\/");
    dir = (slash == std::string::npos) ? "." : dir.substr(0, slash);
    return dir + "\\" + relativePath;
}

} // namespace

bool loadGlb(const std::string& relativePath, ModelData& out) {
    std::ifstream file(resolveFromExe(relativePath), std::ios::binary);
    if (!file) return false;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "glTF", 4) != 0) return false;

    // Walk the GLB chunks: first JSON, then BIN.
    std::string jsonText;
    const uint8_t* bin = nullptr;
    size_t binLen = 0;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        uint32_t chunkLen = *reinterpret_cast<const uint32_t*>(&bytes[pos]);
        uint32_t chunkType = *reinterpret_cast<const uint32_t*>(&bytes[pos + 4]);
        const uint8_t* data = &bytes[pos + 8];
        if (pos + 8 + chunkLen > bytes.size()) break;
        if (chunkType == 0x4E4F534A) jsonText.assign((const char*)data, chunkLen); // "JSON"
        else if (chunkType == 0x004E4942) { bin = data; binLen = chunkLen; }        // "BIN\0"
        pos += 8 + chunkLen;
    }
    if (jsonText.empty() || !bin) return false;

    Json root;
    JsonParser parser{jsonText.data(), jsonText.data() + jsonText.size()};
    if (!parser.parse(root) || root.type != Json::Obj) return false;

    GltfContext ctx;
    ctx.root = &root;
    ctx.bin = bin;
    ctx.binLen = binLen;

    const Json* nodes = root.find("nodes");
    if (!nodes) return false;

    std::vector<bool> isChild(nodes->size(), false);
    collectChildren(*nodes, isChild);
    Mat4 id = identity();
    for (size_t i = 0; i < nodes->size(); i++)
        if (!isChild[i]) processNode(ctx, (int)i, id, out);

    return !out.meshes.empty();
}

// ---------------------------------------------------------------------------
// Skinned loading + CPU skinning runtime.
// ---------------------------------------------------------------------------
int SkinnedModel::findAnimation(const std::string& name) const {
    for (size_t i = 0; i < animations.size(); i++)
        if (animations[i].name == name) return (int)i;
    return -1;
}

bool loadSkinnedGlb(const std::string& relativePath, SkinnedModel& out) {
    std::ifstream file(resolveFromExe(relativePath), std::ios::binary);
    if (!file) return false;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "glTF", 4) != 0) return false;

    std::string jsonText;
    const uint8_t* bin = nullptr;
    size_t binLen = 0, pos = 12;
    while (pos + 8 <= bytes.size()) {
        uint32_t chunkLen = *reinterpret_cast<const uint32_t*>(&bytes[pos]);
        uint32_t chunkType = *reinterpret_cast<const uint32_t*>(&bytes[pos + 4]);
        const uint8_t* data = &bytes[pos + 8];
        if (pos + 8 + chunkLen > bytes.size()) break;
        if (chunkType == 0x4E4F534A) jsonText.assign((const char*)data, chunkLen);
        else if (chunkType == 0x004E4942) { bin = data; binLen = chunkLen; }
        pos += 8 + chunkLen;
    }
    if (jsonText.empty() || !bin) return false;

    Json root;
    JsonParser parser{jsonText.data(), jsonText.data() + jsonText.size()};
    if (!parser.parse(root) || root.type != Json::Obj) return false;

    GltfContext ctx;
    ctx.root = &root;
    ctx.bin = bin;
    ctx.binLen = binLen;

    const Json* nodes = root.find("nodes");
    if (!nodes) return false;
    const Json& accessors = *root.find("accessors");

    // Node hierarchy (transforms + children), decomposing any matrix nodes.
    out.nodes.resize(nodes->size());
    for (size_t i = 0; i < nodes->size(); i++) {
        const Json& node = nodes->arr[i];
        GltfNode& gn = out.nodes[i];
        if (node.find("matrix")) {
            decomposeMatrix(nodeLocalMatrix(node), gn.translation, gn.rotation, gn.scale);
        } else {
            if (const Json* t = node.find("translation"))
                gn.translation = {(float)t->arr[0].asNum(), (float)t->arr[1].asNum(), (float)t->arr[2].asNum()};
            if (const Json* q = node.find("rotation"))
                gn.rotation = {(float)q->arr[0].asNum(), (float)q->arr[1].asNum(),
                               (float)q->arr[2].asNum(), (float)q->arr[3].asNum(1)};
            if (const Json* s = node.find("scale"))
                gn.scale = {(float)s->arr[0].asNum(1), (float)s->arr[1].asNum(1), (float)s->arr[2].asNum(1)};
        }
        if (const Json* ch = node.find("children"))
            for (const Json& c : ch->arr) gn.children.push_back(c.asInt());
    }

    std::vector<bool> isChild(nodes->size(), false);
    collectChildren(*nodes, isChild);
    for (size_t i = 0; i < nodes->size(); i++)
        if (!isChild[i]) out.roots.push_back((int)i);

    // Skins: joint node list + inverse bind matrices.
    if (const Json* skins = root.find("skins")) {
        out.skins.resize(skins->size());
        for (size_t i = 0; i < skins->size(); i++) {
            const Json& sk = skins->arr[i];
            GltfSkin& gs = out.skins[i];
            for (const Json& j : sk.find("joints")->arr) gs.joints.push_back(j.asInt());
            if (const Json* ibm = sk.find("inverseBindMatrices"))
                readMat4(ctx, accessors.arr[ibm->asInt()], gs.inverseBind);
            else
                gs.inverseBind.assign(gs.joints.size(), identity());
        }
    }

    // Animations: samplers (keyframes) + channels (which node/property they drive).
    if (const Json* anims = root.find("animations")) {
        for (const Json& a : anims->arr) {
            GltfAnimation ga;
            if (const Json* nm = a.find("name")) ga.name = nm->str;
            for (const Json& s : a.find("samplers")->arr) {
                AnimSampler as;
                readFloats(ctx, accessors.arr[s.find("input")->asInt()], as.input);
                as.components = readFloats(ctx, accessors.arr[s.find("output")->asInt()], as.output);
                ga.samplers.push_back(std::move(as));
            }
            for (const Json& c : a.find("channels")->arr) {
                const Json* tgt = c.find("target");
                if (!tgt || !tgt->find("node")) continue;
                std::string path = tgt->find("path")->str;
                if (path == "weights") continue; // morph targets unsupported
                AnimChannel ac;
                ac.sampler = c.find("sampler")->asInt();
                ac.node = tgt->find("node")->asInt();
                ac.path = (path == "rotation") ? 1 : (path == "scale") ? 2 : 0;
                ga.channels.push_back(ac);
            }
            for (const AnimSampler& s : ga.samplers)
                if (!s.input.empty()) ga.duration = fmaxf(ga.duration, s.input.back());
            out.animations.push_back(std::move(ga));
        }
    }

    // Skinned meshes: geometry stays in bind-pose mesh space (not baked by the
    // node transform — the joints place it), plus per-vertex joints/weights.
    for (size_t i = 0; i < nodes->size(); i++) {
        const Json& node = nodes->arr[i];
        const Json* meshRef = node.find("mesh");
        if (!meshRef) continue;
        int skinIdx = node.find("skin") ? node.find("skin")->asInt() : -1;
        const Json& mesh = root.find("meshes")->arr[meshRef->asInt()];
        for (const Json& prim : mesh.find("primitives")->arr) {
            const Json* attribs = prim.find("attributes");
            const Json* posRef = attribs ? attribs->find("POSITION") : nullptr;
            if (!posRef) continue;

            SkinnedMesh sm;
            sm.skin = skinIdx;
            std::vector<XMFLOAT3> positions, normals;
            readVec3(ctx, accessors.arr[posRef->asInt()], positions);
            if (const Json* nRef = attribs->find("NORMAL"))
                readVec3(ctx, accessors.arr[nRef->asInt()], normals);

            std::vector<std::array<uint16_t, 4>> joints;
            std::vector<float> weights;
            if (const Json* jRef = attribs->find("JOINTS_0"))
                readJoints(ctx, accessors.arr[jRef->asInt()], joints);
            if (const Json* wRef = attribs->find("WEIGHTS_0"))
                readFloats(ctx, accessors.arr[wRef->asInt()], weights);

            sm.vertices.resize(positions.size());
            for (size_t v = 0; v < positions.size(); v++) {
                SkinnedVertex& sv = sm.vertices[v];
                sv.position = positions[v];
                sv.normal = v < normals.size() ? normals[v] : XMFLOAT3(0, 1, 0);
                if (v < joints.size())
                    for (int k = 0; k < 4; k++) sv.joints[k] = joints[v][k];
                if (v * 4 + 3 < weights.size())
                    for (int k = 0; k < 4; k++) sv.weights[k] = weights[v * 4 + k];
            }

            if (const Json* iRef = prim.find("indices"))
                readIndices(ctx, accessors.arr[iRef->asInt()], sm.indices);
            if (const Json* matRef = prim.find("material")) {
                const Json& mat = root.find("materials")->arr[matRef->asInt()];
                if (const Json* pbr = mat.find("pbrMetallicRoughness"))
                    if (const Json* bcf = pbr->find("baseColorFactor"))
                        sm.color = {(float)bcf->arr[0].asNum(1), (float)bcf->arr[1].asNum(1),
                                    (float)bcf->arr[2].asNum(1)};
            }
            out.meshes.push_back(std::move(sm));
        }
    }

    return !out.meshes.empty();
}

void poseAnimation(const SkinnedModel& model, int animIndex, float time,
                   std::vector<GltfMat>& outGlobals) {
    size_t n = model.nodes.size();
    std::vector<XMFLOAT3> T(n), S(n);
    std::vector<XMFLOAT4> R(n);
    for (size_t i = 0; i < n; i++) {
        T[i] = model.nodes[i].translation;
        R[i] = model.nodes[i].rotation;
        S[i] = model.nodes[i].scale;
    }

    if (animIndex >= 0 && animIndex < (int)model.animations.size()) {
        const GltfAnimation& anim = model.animations[animIndex];
        float dur = anim.duration > 0.0f ? anim.duration : 1.0f;
        float t = fmodf(time, dur);
        if (t < 0.0f) t += dur;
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
                R[ch.node] = quatSlerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, f);
            } else {
                const float* a = &s.output[(size_t)i0 * 3];
                const float* b = &s.output[(size_t)i1 * 3];
                XMFLOAT3 v = {a[0] + f * (b[0] - a[0]), a[1] + f * (b[1] - a[1]), a[2] + f * (b[2] - a[2])};
                if (ch.path == 2) S[ch.node] = v; else T[ch.node] = v;
            }
        }
    }

    std::vector<Mat4> local(n);
    for (size_t i = 0; i < n; i++) local[i] = trsMatrix(T[i], R[i], S[i]);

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
