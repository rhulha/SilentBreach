#include "ModelLoader.h"
#include <windows.h>
#include <fstream>
#include <map>
#include <array>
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
