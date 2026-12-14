#include "GameTextures.h"
#include <cmath>
#include <algorithm>

using TextureGen::rgba;
using TextureGen::lerp;
using TextureGen::hash2;
using TextureGen::valueNoise;
using TextureGen::fbm;

namespace GameTextures {

// Central differences wrap at the tile boundaries. The same relief drives
// cavity shading and surface wear, so highlights follow the raised details.
static SurfaceMaps relief(const std::vector<float>& h, int w, int height,
                          float strength, float roughness, float metal) {
    SurfaceMaps out{{{},w,height}, {{},w,height}};
    out.normal.data.reserve(h.size());
    out.orm.data.reserve(h.size());
    auto at = [&](int x, int y) { return h[((y+height)%height)*w + (x+w)%w]; };
    for (int y=0; y<height; ++y) for (int x=0; x<w; ++x) {
        float dx = (at(x-1,y) - at(x+1,y)) * strength;
        float dy = (at(x,y-1) - at(x,y+1)) * strength;
        float scale = 127.5f / sqrtf(1 + dx*dx + dy*dy);
        out.normal.data.push_back(rgba(int(128+dx*scale), int(128+dy*scale), int(128+scale)));
        float wear = at(x,y)-0.5f;
        out.orm.data.push_back(rgba(int(255+85*wear), int(255*(roughness-0.26f*wear)),
                                    int(255*metal*(0.92f+0.25f*wear))));
    }
    return out;
}

SurfaceMaps barkMaps(const std::vector<uint32_t>& pixels, int width, int height) {
    std::vector<float> h;
    h.reserve(pixels.size());
    for (uint32_t p : pixels)
        h.push_back(((p & 255) + 2*((p>>8)&255) + ((p>>16)&255)) / 1020.f);
    return relief(h, width, height, 3.2f, 0.79f, 0);
}

// Periodic value noise, with independent frequencies along the grain.
static float tileNoise(float u, float v, int nx, int ny) {
    float x = u*nx, y = v*ny;
    int ix = int(x), iy = int(y);
    auto sample = [&](int a, int b) { return hash2(a%nx, b%ny); };
    auto smooth = [](float t) { return t*t*(3-2*t); };
    float fx = smooth(x-ix), fy = smooth(y-iy);
    return lerp(lerp(sample(ix,iy),sample(ix+1,iy),fx),
                lerp(sample(ix,iy+1),sample(ix+1,iy+1),fx),fy);
}

SurfaceMaps surfaceMaps(Surface kind, Texture& color) {
    const int w = color.width, height = color.height;
    std::vector<float> h(color.data.size());
    struct Finish { float strength, roughness, metal; };
    const Finish finishes[] = {
        {0.94f, 0.83f, 0},     // earth
        {0.86f, 0.83f, 0},     // gravel
        {1.15f, 0.83f, 0},     // concrete
        {1.15f, 0.68f, 0},     // timber
        {0.25f, 0.38f, 0.95f}, // steel
        {1.85f, 0.51f, 0.65f}, // roof
        {2.20f, 0.83f, 0}      // stone
    };
    const auto [strength, roughness, metal] = finishes[static_cast<size_t>(kind)];
    for (int y=0; y<height; ++y) for (int x=0; x<w; ++x) {
        const float u = float(x)/w, v = float(y)/height;
        const float grain = hash2(x+72,y+19);
        const float coarse = tileNoise(u,v,8,8);
        const float fine = tileNoise(u,v,48,48);
        float value = 0.3f*coarse + 0.4f*fine + 0.3f*grain;
        switch (kind) {
        case Surface::Earth:
        case Surface::Steel:
            break;
        case Surface::Gravel:
            value = 0.7f*tileNoise(u,v,82,82) + 0.3f*grain;
            break;
        case Surface::Timber:
            value = 0.7f*tileNoise(u,v+0.018f*coarse,6,96) + 0.3f*grain;
            break;
        case Surface::Roof:
            value = 0.35f*value + 0.325f*(1+cosf(75.398224f*u));
            break;
        case Surface::Stone:
            value = 0.42f*coarse + 0.34f*fine + 0.24f*grain;
            break;
        case Surface::Concrete:
            if (grain < 0.04f) value *= 0.4f;
            break;
        }
        const int i = y*w+x;
        h[i] = value;
        const float tint = 1 + (value-0.5f)*(kind == Surface::Stone ? 0.9f : 0.44f);
        uint32_t c = color.data[i];
        color.data[i] = rgba(int((c&255)*tint),int(((c>>8)&255)*tint),int(((c>>16)&255)*tint));
    }
    return relief(h,w,height,strength,roughness,metal);
}

Texture generateGrass(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float fx = (float)x / size, fy = (float)y / size;
            float blotch = fbm(fx * 6.0f, fy * 6.0f);
            float blade = hash2(x * 3 + 7, y * 5 + 11);

            int r = (int)lerp(48, 86, blotch);
            int g = (int)lerp(104, 158, blotch);
            int b = (int)lerp(40, 66, blotch);

            if (blade > 0.82f) { r += 22; g += 30; b += 14; }
            else if (blade < 0.12f) { r -= 16; g -= 22; b -= 10; }

            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

// Alpha-cutout card of a few upright blades: opaque inside a blade, fully
// transparent outside, so the shared alpha-test PSO draws it as a cutout the
// way the tree leaf cards work. Row 0 holds the tips, so the ground quads map
// v=0 to their top edge. Colors stay inside generateGrass's range so the
// blades read as an extension of the terrain rather than a separate layer.
Texture generateGrassBlade(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.assign((size_t)size * size, 0u);

    struct Blade { float root, bend, width, height, tone; };
    const Blade blades[8] = {
        {0.09f,  0.075f, 0.030f, 0.72f, 0.20f},
        {0.20f, -0.055f, 0.026f, 0.94f, 0.65f},
        {0.31f,  0.090f, 0.033f, 0.60f, 0.40f},
        {0.43f, -0.035f, 0.024f, 1.00f, 0.90f},
        {0.55f,  0.065f, 0.030f, 0.80f, 0.30f},
        {0.67f, -0.080f, 0.027f, 0.68f, 0.75f},
        {0.79f,  0.045f, 0.031f, 0.88f, 0.50f},
        {0.90f, -0.050f, 0.025f, 0.56f, 0.15f},
    };

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = ((float)x + 0.5f) / size;
            float v = ((float)y + 0.5f) / size;
            for (const Blade& b : blades) {
                float t = (1.0f - v) / b.height; // 0 at the root, 1 at the tip
                if (t < 0.0f || t > 1.0f) continue;
                float cx = b.root + b.bend * t * t;
                float halfW = b.width * (1.0f - 0.45f * t);
                if (fabsf(u - cx) > halfW) continue;
                float shade = (0.45f + 0.55f * t) * (0.78f + 0.22f * b.tone);
                tex.data[(size_t)y * size + x] = rgba((int)lerp(38, 96, shade),
                                                      (int)lerp(84, 172, shade),
                                                      (int)lerp(32, 68, shade));
                break;
            }
        }
    }

    // Bleed the blade colors outward into the transparent texels. The sampler
    // is bilinear, so it blends the RGB of texels the alpha test will throw
    // away: leaving them black would fringe every blade edge dark. Alpha stays
    // 0 here, only the color channels are filled.
    std::vector<uint8_t> filled((size_t)size * size);
    size_t empty = 0;
    for (size_t i = 0; i < filled.size(); i++) {
        filled[i] = (tex.data[i] >> 24) ? 1 : 0;
        if (!filled[i]) empty++;
    }
    while (empty > 0) {
        std::vector<uint32_t> src = tex.data;
        std::vector<uint8_t> was = filled;
        for (int y = 0; y < size; y++) {
            for (int x = 0; x < size; x++) {
                size_t i = (size_t)y * size + x;
                if (was[i]) continue;
                int r = 0, g = 0, b = 0, n = 0;
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        int sx = x + dx, sy = y + dy;
                        if (sx < 0 || sy < 0 || sx >= size || sy >= size) continue;
                        size_t j = (size_t)sy * size + sx;
                        if (!was[j]) continue;
                        uint32_t c = src[j];
                        r += c & 0xFF;
                        g += (c >> 8) & 0xFF;
                        b += (c >> 16) & 0xFF;
                        n++;
                    }
                }
                if (n == 0) continue;
                tex.data[i] = rgba(r / n, g / n, b / n, 0);
                filled[i] = 1;
                empty--;
            }
        }
    }
    return tex;
}

Texture generateBark(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float fx = (float)x / size, fy = (float)y / size;
            float streak = fbm(fx * 10.0f, fy * 2.0f);
            int r = (int)lerp(78, 120, streak);
            int g = (int)lerp(52, 82, streak);
            int b = (int)lerp(32, 50, streak);
            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

Texture generateLeaves(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float fx = (float)x / size, fy = (float)y / size;
            float clump = fbm(fx * 7.0f, fy * 7.0f);
            float speck = hash2(x * 9 + 3, y * 7 + 1);

            int r = (int)lerp(28, 72, clump);
            int g = (int)lerp(78, 138, clump);
            int b = (int)lerp(26, 58, clump);
            if (speck > 0.88f) { r += 18; g += 26; b += 12; }

            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

Texture generateSky(int size, bool hasSun) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    const float sunU = 0.5f, sunV = 0.30f;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = (float)x / size;
            float v = (float)y / size;

            // Vertical gradient: deep blue at the top (zenith) to pale near the horizon.
            float t = std::clamp(v, 0.0f, 1.0f);
            float r = lerp(58, 186, t);
            float g = lerp(116, 214, t);
            float b = lerp(206, 240, t);

            // Soft clouds in a mid-sky band, leaving the zenith clear so the
            // skybox faces meet seamlessly at the top.
            float cloud = fbm(u * 4.0f, v * 4.0f + 3.1f);
            float coverage = std::clamp((cloud - 0.55f) * 3.2f, 0.0f, 1.0f);
            coverage *= std::clamp(1.0f - fabsf(v - 0.42f) / 0.32f, 0.0f, 1.0f);
            // Fade clouds away from every face edge so the skybox faces stay
            // clear blue where they meet, hiding the cube seams.
            coverage *= std::clamp(std::min(u, 1.0f - u) / 0.18f, 0.0f, 1.0f);
            r = lerp(r, 248, coverage);
            g = lerp(g, 250, coverage);
            b = lerp(b, 252, coverage);

            // Sun: bright core with a warm glow (only on the sun-bearing face).
            if (hasSun) {
                float du = u - sunU, dv = v - sunV;
                float d = sqrtf(du * du + dv * dv);
                float core = std::clamp(1.0f - d / 0.05f, 0.0f, 1.0f);
                float glow = std::clamp(1.0f - d / 0.28f, 0.0f, 1.0f);
                glow *= glow;
                r = lerp(r, 255, glow * 0.7f + core);
                g = lerp(g, 246, glow * 0.7f + core);
                b = lerp(b, 200, glow * 0.7f + core);
            }

            tex.data[y * size + x] = rgba((int)r, (int)g, (int)b);
        }
    }
    return tex;
}

// Vertical gradient from light (top) to dark (bottom). The weapon maps its
// faces to different rows of this to fake shading without real lighting.
Texture generateGunmetal(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float t = (float)y / size;
            float n = valueNoise((float)x * 0.5f, (float)y * 0.5f) * 0.10f - 0.05f;
            int shade = (int)(lerp(92, 30, t) + n * 160);
            tex.data[y * size + x] = rgba(shade, shade, shade + 5);
        }
    }
    return tex;
}

Texture generateMuzzleFlash(int size) {
    Texture tex;
    tex.width = tex.height = size;
    tex.data.resize(size * size);

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = (float)x / size - 0.5f;
            float v = (float)y / size - 0.5f;
            float d = sqrtf(u * u + v * v) * 2.0f;
            float glow = std::clamp(1.0f - d, 0.0f, 1.0f);
            int r = (int)lerp(240, 255, glow);
            int g = (int)lerp(140, 245, glow);
            int b = (int)lerp(20, 180, glow);
            tex.data[y * size + x] = rgba(r, g, b);
        }
    }
    return tex;
}

}
