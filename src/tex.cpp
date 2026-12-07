// Procedural textures, generated at start-up (no asset files). All are tileable and mip-mapped.
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <random>
#include <thread>
#include <vector>

#include "render.h"

GLuint g_tex[TX_COUNT];

namespace {

struct RGBA {
    float r, g, b, a;
};

float hash3(int x, int y, int s) {
    unsigned h = (unsigned)(x * 374761393 + y * 668265263 + s * 1442695041);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xffffff) / 16777215.0f;
}
int wrap(int a, int p) { return ((a % p) + p) % p; }
float smooth(float t) { return t * t * (3 - 2 * t); }
// tileable value noise: lattice of `p` cells over [0,1)
float vnoise(float u, float v, int p, int seed) {
    float x = u * p, y = v * p;
    int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
    float fx = smooth(x - x0), fy = smooth(y - y0);
    float a = hash3(wrap(x0, p), wrap(y0, p), seed), b = hash3(wrap(x0 + 1, p), wrap(y0, p), seed);
    float c = hash3(wrap(x0, p), wrap(y0 + 1, p), seed), d = hash3(wrap(x0 + 1, p), wrap(y0 + 1, p), seed);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}
float fbm(float u, float v, int p, int seed, int oct = 4) {
    float s = 0, amp = 0.5f, tot = 0;
    for (int i = 0; i < oct; i++) {
        s += vnoise(u, v, p << i, seed + i * 17) * amp;
        tot += amp;
        amp *= 0.5f;
    }
    return s / tot;
}
float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }
RGBA mix(RGBA a, RGBA b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }
RGBA mul(RGBA a, float k) { return {a.r * k, a.g * k, a.b * k, a.a}; }

using Img = std::vector<float>; // n*n RGBA

// fill an image from a per-pixel function on every core (the functions are pure)
void fillImg(Img& img, int n, const std::function<RGBA(float, float, int, int)>& fn) {
    img.assign((size_t)n * n * 4, 0.0f);
    unsigned nt = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    if (n < 256) nt = 1;
    auto rows = [&](unsigned t) {
        for (int y = (int)t; y < n; y += (int)nt)
            for (int x = 0; x < n; x++) {
                RGBA c = fn((x + 0.5f) / n, (y + 0.5f) / n, x, y);
                float* p = &img[((size_t)y * n + x) * 4];
                p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = c.a;
            }
    };
    std::vector<std::thread> th;
    for (unsigned t = 1; t < nt; t++) th.emplace_back(rows, t);
    rows(0);
    for (auto& t : th) t.join();
}

// anisotropic filtering keeps the ground sharp when it is seen at a low angle (where the GPU has it)
float anisotropy() {
    static float a = -1;
    if (a < 0) {
        a = 0;
        const char* ext = (const char*)glGetString(GL_EXTENSIONS);
        if (ext && std::strstr(ext, "GL_EXT_texture_filter_anisotropic")) {
            float mx = 0;
            glGetFloatv(0x84FF /* GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT */, &mx);
            a = std::min(8.0f, mx);
        }
    }
    return a;
}

void uploadImg(int id, int n, const Img& img) {
    glGenTextures(1, &g_tex[id]);
    glBindTexture(GL_TEXTURE_2D, g_tex[id]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    if (anisotropy() > 1) glTexParameterf(GL_TEXTURE_2D, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY_EXT */, anisotropy());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    int level = 0;
    std::vector<float> cur = img;
    int sz = n;
    while (true) {
        std::vector<uint8_t> px((size_t)sz * sz * 4);
        for (size_t i = 0; i < px.size(); i++) px[i] = (uint8_t)std::lround(clamp01(cur[i]) * 255.0f);
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, sz, sz, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        if (sz == 1) break;
        int ns = sz / 2;
        std::vector<float> nx((size_t)ns * ns * 4);
        for (int y = 0; y < ns; y++)
            for (int x = 0; x < ns; x++)
                for (int k = 0; k < 4; k++) {
                    auto at = [&](int xx, int yy) { return cur[((size_t)yy * sz + xx) * 4 + k]; };
                    nx[((size_t)y * ns + x) * 4 + k] = 0.25f * (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1));
                }
        cur.swap(nx);
        sz = ns;
        level++;
    }
}

void upload(int id, int n, const std::function<RGBA(float, float, int, int)>& fn) {
    Img img;
    fillImg(img, n, fn);
    uploadImg(id, n, img);
}

// ---- painting into an image (tileable: everything wraps round the edges)
void blendPx(Img& img, int n, int x, int y, RGBA c, float a) {
    x = wrap(x, n); y = wrap(y, n);
    float* p = &img[((size_t)y * n + x) * 4];
    p[0] += (c.r - p[0]) * a; p[1] += (c.g - p[1]) * a; p[2] += (c.b - p[2]) * a;
}
// a soft round dab of radius r (pixels)
void dab(Img& img, int n, float cx, float cy, float rx, float ry, RGBA c, float a) {
    int x0 = (int)std::floor(cx - rx - 1), x1 = (int)std::ceil(cx + rx + 1), y0 = (int)std::floor(cy - ry - 1), y1 = (int)std::ceil(cy + ry + 1);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float dx = (x + 0.5f - cx) / std::max(0.3f, rx), dy = (y + 0.5f - cy) / std::max(0.3f, ry);
            float d = std::sqrt(dx * dx + dy * dy);
            float cov = clamp01((1 - d) * std::max(rx, ry) + 0.5f);
            if (cov > 0) blendPx(img, n, x, y, c, a * cov);
        }
}
// a tapering stroke (a grass blade seen from above): width w0 at the root, w1 at the tip, colour c0 -> c1
void stroke(Img& img, int n, float x0, float y0, float x1, float y1, float w0, float w1, RGBA c0, RGBA c1, float a) {
    float dx = x1 - x0, dy = y1 - y0, l2 = std::max(1e-4f, dx * dx + dy * dy);
    float m = std::max(w0, w1) * 0.5f + 1;
    int bx0 = (int)std::floor(std::min(x0, x1) - m), bx1 = (int)std::ceil(std::max(x0, x1) + m);
    int by0 = (int)std::floor(std::min(y0, y1) - m), by1 = (int)std::ceil(std::max(y0, y1) + m);
    for (int y = by0; y <= by1; y++)
        for (int x = bx0; x <= bx1; x++) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = std::clamp((px * dx + py * dy) / l2, 0.0f, 1.0f);
            float qx = px - dx * t, qy = py - dy * t;
            float d = std::sqrt(qx * qx + qy * qy);
            float w = (w0 + (w1 - w0) * t) * 0.5f;
            float cov = clamp01(w - d + 0.5f);
            if (cov > 0) blendPx(img, n, x, y, mix(c0, c1, t), a * cov);
        }
}
// scale the colours so the average matches what the old texture had (the lighting was tuned on it)
void matchMean(Img& img, RGBA target) {
    double s[3] = {0, 0, 0};
    size_t np = img.size() / 4;
    for (size_t i = 0; i < np; i++) for (int k = 0; k < 3; k++) s[k] += img[i * 4 + k];
    float t[3] = {target.r, target.g, target.b};
    for (int k = 0; k < 3; k++) {
        float f = s[k] > 0 ? (float)(t[k] / (s[k] / np)) : 1.0f;
        for (size_t i = 0; i < np; i++) img[i * 4 + k] *= f;
    }
}

// rows of staggered blocks (bricks, sandbags, tiles): returns cell id and local coords in the block
struct Cell {
    int id;
    float lx, ly; // 0..1 inside the block
};
Cell blocks(float u, float v, int cols, int rows) {
    float y = v * rows;
    int row = (int)std::floor(y);
    float x = u * cols + (row % 2 ? 0.5f : 0.0f);
    int col = (int)std::floor(x);
    return {wrap(col, cols) + row * 131, x - col, y - row};
}

} // namespace

void initTextures() {
    upload(TX_WHITE, 4, [](float, float, int, int) { return RGBA{1, 1, 1, 1}; });

    // ---------------------------------------------------------------- ground
    // 1024 px over 4 tiles: about 2 cm a pixel, single blades of grass and pebbles show close up
    const int GN = 1024;
    {   // grass: a dark turf underneath, then tens of thousands of blade strokes, clover and a few flowers
        Img img;
        fillImg(img, GN, [](float u, float v, int, int) {
            float big = fbm(u, v, 4, 1, 5), mid = fbm(u, v, 16, 2, 4), fine = vnoise(u, v, 256, 3);
            RGBA lush{0.16f, 0.23f, 0.08f, 1}, dry{0.29f, 0.28f, 0.14f, 1};
            RGBA c = mix(lush, dry, clamp01((big - 0.5f) * 2.2f + 0.3f) * 0.7f);
            c = mul(c, 0.8f + 0.35f * mid + 0.15f * fine);
            float bare = fbm(u, v, 12, 4, 4);
            if (bare > 0.70f) { // bare soil showing through, here and there
                RGBA soil{0.27f, 0.25f, 0.16f, 1};
                c = mix(c, mul(soil, 0.85f + 0.3f * vnoise(u, v, 512, 5)), clamp01((bare - 0.70f) * 5) * 0.8f);
            }
            return c;
        });
        std::mt19937 r(101);
        std::uniform_real_distribution<float> U(0, 1);
        int strokes = 110000;
        for (int i = 0; i < strokes; i++) {
            float x = U(r) * GN, y = U(r) * GN, u = x / GN, v = y / GN;
            float bare = fbm(u, v, 12, 4, 4);
            if (bare > 0.70f && U(r) < (bare - 0.70f) * 5) continue;
            float big = fbm(u, v, 4, 1, 3);
            float dryK = clamp01((big - 0.5f) * 2.2f + 0.3f) * 0.75f;
            // clumps lean the same way; a breeze combs the whole field a little
            float ang = 0.6f + (vnoise(u, v, 24, 7) - 0.5f) * 5.0f + (U(r) - 0.5f) * 1.6f;
            float len = 4 + 11 * U(r) * U(r) + 3 * U(r);
            float w = 1.3f + 1.1f * U(r);
            RGBA g1{0.30f, 0.44f, 0.15f, 1}, g2{0.40f, 0.55f, 0.20f, 1}, d1{0.50f, 0.48f, 0.26f, 1}, dk{0.18f, 0.28f, 0.10f, 1};
            RGBA tip = mix(mix(g1, g2, U(r)), d1, dryK * (0.5f + 0.5f * U(r)));
            if (U(r) < 0.18f) tip = mix(tip, dk, 0.7f);
            tip = mul(tip, 0.82f + 0.36f * U(r));
            RGBA root = mul(tip, 0.62f);
            stroke(img, GN, x, y, x + std::cos(ang) * len, y + std::sin(ang) * len, w, 0.35f, root, tip, 0.92f);
        }
        for (int i = 0; i < 900; i++) { // clover
            float cx = U(r) * GN, cy = U(r) * GN;
            RGBA cl{0.22f, 0.36f, 0.14f, 1};
            for (int k = 0; k < 3; k++) {
                float a = k * 2.1f + U(r);
                dab(img, GN, cx + std::cos(a) * 2.2f, cy + std::sin(a) * 2.2f, 2.0f, 2.0f, mul(cl, 0.9f + 0.3f * U(r)), 0.9f);
            }
        }
        for (int i = 0; i < 320; i++) { // little flowers in clusters
            float cx = U(r) * GN, cy = U(r) * GN;
            float q = U(r);
            RGBA fc = q < 0.45f ? RGBA{0.92f, 0.92f, 0.86f, 1} : (q < 0.8f ? RGBA{0.95f, 0.82f, 0.28f, 1} : RGBA{0.58f, 0.52f, 0.85f, 1});
            int nf = 1 + (int)(U(r) * 4);
            for (int k = 0; k < nf; k++) {
                float fx = cx + (U(r) - 0.5f) * 10, fy = cy + (U(r) - 0.5f) * 10;
                dab(img, GN, fx, fy, 1.3f, 1.3f, fc, 0.95f);
                dab(img, GN, fx, fy, 0.5f, 0.5f, RGBA{0.9f, 0.75f, 0.2f, 1}, 0.8f);
            }
        }
        matchMean(img, RGBA{0.32f, 0.40f, 0.18f, 1});
        uploadImg(TX_GRASS, GN, img);
    }
    {   // the factory yard: trodden dirt, gravel and pebbles, dry cracks, a few tufts of grass
        Img img;
        fillImg(img, GN, [](float u, float v, int, int) {
            float big = fbm(u, v, 4, 11, 5), mid = fbm(u, v, 24, 12, 4), fine = vnoise(u, v, 512, 13);
            RGBA c{0.47f, 0.43f, 0.36f, 1};
            c = mix(c, RGBA{0.35f, 0.31f, 0.25f, 1}, clamp01((big - 0.45f) * 2));
            c = mul(c, 0.84f + 0.24f * mid + 0.12f * fine);
            float damp = fbm(u, v, 8, 14, 3);
            if (damp > 0.62f) c = mul(c, 1 - 0.18f * clamp01((damp - 0.62f) * 6));
            return c;
        });
        std::mt19937 r(202);
        std::uniform_real_distribution<float> U(0, 1);
        for (int i = 0; i < 160; i++) { // hairline cracks in the dry dirt
            float x = U(r) * GN, y = U(r) * GN, a = U(r) * 6.28f;
            int segs = 3 + (int)(U(r) * 6);
            for (int k = 0; k < segs; k++) {
                float l = 6 + 12 * U(r), nx = x + std::cos(a) * l, ny = y + std::sin(a) * l;
                stroke(img, GN, x, y, nx, ny, 1.1f, 0.6f, RGBA{0.25f, 0.22f, 0.18f, 1}, RGBA{0.28f, 0.25f, 0.2f, 1}, 0.5f);
                x = nx; y = ny; a += (U(r) - 0.5f) * 1.4f;
            }
        }
        for (int i = 0; i < 5500; i++) { // pebbles: a shadow, the stone, a faint highlight
            float x = U(r) * GN, y = U(r) * GN, rr = 1.0f + 2.8f * U(r) * U(r);
            float g = 0.36f + 0.2f * U(r);
            RGBA st{g, g * 0.95f, g * (0.84f + 0.1f * U(r)), 1};
            dab(img, GN, x + rr * 0.35f, y + rr * 0.35f, rr * 1.1f, rr, RGBA{0.22f, 0.20f, 0.16f, 1}, 0.45f);
            dab(img, GN, x, y, rr, rr * (0.7f + 0.3f * U(r)), st, 0.9f);
            dab(img, GN, x - rr * 0.3f, y - rr * 0.3f, rr * 0.4f, rr * 0.35f, mul(st, 1.12f), 0.45f);
        }
        for (int i = 0; i < 1400; i++) { // tufts of grass, more where the ground is left alone
            float cx = U(r) * GN, cy = U(r) * GN, u = cx / GN, v = cy / GN;
            if (fbm(u, v, 8, 15, 3) < 0.5f + 0.15f * U(r)) continue;
            int nb = 6 + (int)(U(r) * 16);
            RGBA g = U(r) < 0.3f ? RGBA{0.50f, 0.48f, 0.27f, 1} : RGBA{0.33f, 0.42f, 0.18f, 1};
            for (int k = 0; k < nb; k++) {
                float a = U(r) * 6.28f, l = 3 + 8 * U(r);
                RGBA tip = mul(g, 0.85f + 0.35f * U(r));
                stroke(img, GN, cx, cy, cx + std::cos(a) * l, cy + std::sin(a) * l, 1.6f, 0.4f, mul(tip, 0.6f), tip, 0.9f);
            }
        }
        matchMean(img, RGBA{0.44f, 0.40f, 0.33f, 1});
        uploadImg(TX_YARD, GN, img);
    }
    {   // road mud: wet churned soil, puddles, clods, stones and boot prints
        Img img;
        fillImg(img, GN, [](float u, float v, int, int) {
            float big = fbm(u, v, 4, 21, 5), fine = fbm(u, v, 32, 22, 4), grain = vnoise(u, v, 512, 24);
            RGBA c{0.31f, 0.25f, 0.18f, 1};
            c = mul(c, 0.78f + 0.36f * fine + 0.1f * grain);
            float wet = clamp01((big - 0.56f) * 7);
            c = mix(c, RGBA{0.21f, 0.18f, 0.15f, 1}, wet * 0.85f);                       // puddles
            if (big > 0.6f && big < 0.63f) c = mix(c, RGBA{0.42f, 0.40f, 0.38f, 1}, 0.35f); // sky glinting at the edge
            float rut = std::fabs(std::sin((u + fbm(u, v, 4, 23, 3) * 0.15f) * 2 * PI_F * 4));
            if (rut < 0.1f) c = mul(c, 0.84f + 0.6f * rut);
            return c;
        });
        std::mt19937 r(303);
        std::uniform_real_distribution<float> U(0, 1);
        for (int i = 0; i < 7000; i++) { // clods: lit on top, shadowed below
            float x = U(r) * GN, y = U(r) * GN, rr = 1.2f + 3.0f * U(r) * U(r);
            RGBA cl = mul(RGBA{0.34f, 0.27f, 0.19f, 1}, 0.85f + 0.3f * U(r));
            dab(img, GN, x + rr * 0.4f, y + rr * 0.4f, rr, rr * 0.8f, RGBA{0.16f, 0.13f, 0.1f, 1}, 0.5f);
            dab(img, GN, x, y, rr, rr * 0.8f, cl, 0.9f);
            dab(img, GN, x - rr * 0.3f, y - rr * 0.3f, rr * 0.45f, rr * 0.35f, mul(cl, 1.3f), 0.5f);
        }
        for (int i = 0; i < 2500; i++) { // stones pressed into the mud
            float x = U(r) * GN, y = U(r) * GN, rr = 0.8f + 1.6f * U(r);
            float g = 0.38f + 0.25f * U(r);
            dab(img, GN, x, y, rr, rr * 0.8f, RGBA{g, g * 0.95f, g * 0.88f, 1}, 0.85f);
        }
        for (int i = 0; i < 260; i++) { // boot prints, in pairs
            float x = U(r) * GN, y = U(r) * GN, a = U(r) * 6.28f, ca = std::cos(a), sa = std::sin(a);
            for (int k = 0; k < 2; k++) {
                float px = x + ca * k * 14 - sa * (k ? 5.0f : -5.0f), py = y + sa * k * 14 + ca * (k ? 5.0f : -5.0f);
                stroke(img, GN, px - ca * 5, py - sa * 5, px + ca * 5, py + sa * 5, 5.5f, 4.0f, RGBA{0.19f, 0.15f, 0.11f, 1}, RGBA{0.21f, 0.17f, 0.12f, 1}, 0.55f);
            }
        }
        matchMean(img, RGBA{0.30f, 0.245f, 0.18f, 1});
        uploadImg(TX_MUD, GN, img);
    }
    upload(TX_CONCRETE, 256, [](float u, float v, int px, int py) {
        float n = fbm(u, v, 8, 31), fine = vnoise(u, v, 128, 32);
        RGBA c{0.60f, 0.60f, 0.57f, 1};
        c = mul(c, 0.84f + 0.2f * n + 0.08f * fine);
        if (px % 64 < 2 || py % 64 < 2) c = mul(c, 0.68f); // slab joints
        float stain = fbm(u, v, 4, 33);
        if (stain > 0.62f) c = mul(c, 0.86f);
        return c;
    });
    upload(TX_GRAVEL, 128, [](float u, float v, int px, int py) {
        // little stones: random grey per 4px cell, dark between
        int cx = px / 4, cy = py / 4;
        float h = hash3(cx, cy, 41);
        float lx = (px % 4) / 3.0f - 0.5f, ly = (py % 4) / 3.0f - 0.5f;
        float edge = std::sqrt(lx * lx + ly * ly);
        float g = 0.38f + 0.3f * h;
        RGBA c{g, g * 0.97f, g * 0.92f, 1};
        if (edge > 0.55f) c = mul(c, 0.6f);
        return mul(c, 0.9f + 0.2f * vnoise(u, v, 8, 42));
    });

    // ---------------------------------------------------------------- buildings
    auto brick = [](float u, float v, int px, int py) {
        Cell c = blocks(u, v, 4, 12);
        float h = hash3(c.id, 0, 51);
        RGBA b{0.58f + 0.12f * h, 0.29f + 0.06f * h, 0.20f, 1};
        b = mul(b, 0.85f + 0.25f * vnoise(u, v, 64, 52));
        float soot = fbm(u, v, 4, 53);
        b = mul(b, 1.0f - 0.25f * clamp01((soot - 0.5f) * 3));
        if (c.lx < 0.04f || c.ly < 0.12f) b = RGBA{0.66f, 0.63f, 0.56f, 1}; // mortar
        (void)px; (void)py;
        return b;
    };
    upload(TX_BRICK, 128, brick);
    upload(TX_BRICKWIN, 128, [brick](float u, float v, int px, int py) {
        RGBA c = brick(u, v, px, py);
        if (u > 0.2f && u < 0.8f && v > 0.22f && v < 0.72f) {
            // steel-framed factory window: small panes
            float fx = std::fmod((u - 0.2f) / 0.6f * 5, 1.0f), fy = std::fmod((v - 0.22f) / 0.5f * 6, 1.0f);
            bool frame = fx < 0.12f || fy < 0.12f;
            float refl = vnoise(u, v, 4, 54);
            c = frame ? RGBA{0.25f, 0.26f, 0.26f, 1} : RGBA{0.20f + 0.25f * refl, 0.26f + 0.25f * refl, 0.32f + 0.25f * refl, 1};
            if (!frame && hash3((int)(u * 25), (int)(v * 36), 55) > 0.9f) c = RGBA{0.10f, 0.10f, 0.11f, 1}; // broken pane
        }
        if (u > 0.18f && u < 0.82f && v > 0.72f && v < 0.76f) c = RGBA{0.62f, 0.60f, 0.55f, 1}; // sill
        return c;
    });
    upload(TX_CORRUGATED, 128, [](float u, float v, int, int) {
        float rib = 0.5f + 0.5f * std::sin(u * 2 * PI_F * 16);
        float g = 0.72f + 0.26f * rib;
        float rust = fbm(u * 1.0f, v * 0.25f, 8, 61);
        RGBA c{g, g, g * 1.02f, 1};
        if (rust > 0.58f) c = mix(c, RGBA{0.62f, 0.40f, 0.26f, 1}, clamp01((rust - 0.58f) * 4) * 0.6f);
        return mul(c, 0.9f + 0.1f * vnoise(u, v, 32, 62));
    });
    upload(TX_ROOF, 128, [](float u, float v, int, int py) {
        float n = fbm(u, v, 16, 71);
        float g = 0.78f + 0.2f * n;
        if (py % 32 < 2) g *= 0.75f;
        return RGBA{g, g, g, 1};
    });
    upload(TX_TILES, 128, [](float u, float v, int, int) {
        Cell c = blocks(u, v, 8, 8);
        float h = hash3(c.id, 1, 81);
        float shade = 0.75f + 0.25f * std::sin(c.lx * PI_F) * (1 - c.ly * 0.5f);
        RGBA t{0.62f + 0.1f * h, 0.30f + 0.05f * h, 0.20f, 1};
        if (c.ly > 0.9f) shade *= 0.6f;
        return mul(t, shade * (0.9f + 0.15f * vnoise(u, v, 32, 82)));
    });
    upload(TX_PLANKS, 128, [](float u, float v, int, int py) {
        int plank = py / 16;
        float grain = fbm(u * 0.25f + plank * 0.37f, v * 4, 16, 91 + plank);
        RGBA c{0.55f, 0.40f, 0.25f, 1};
        c = mul(c, 0.75f + 0.45f * grain);
        c = mul(c, 0.9f + 0.2f * hash3(plank, 0, 92));
        if (py % 16 < 2) c = mul(c, 0.45f);
        float knot = vnoise(u, v, 12, 93);
        if (knot > 0.86f) c = mul(c, 0.7f);
        return c;
    });
    upload(TX_GLASS, 64, [](float u, float v, int, int) {
        float fx = std::fmod(u * 4, 1.0f), fy = std::fmod(v * 3, 1.0f);
        if (fx < 0.1f || fy < 0.1f) return RGBA{0.3f, 0.31f, 0.3f, 1};
        float r = vnoise(u, v, 4, 101);
        return RGBA{0.32f + 0.3f * r, 0.42f + 0.3f * r, 0.50f + 0.3f * r, 1};
    });

    // ---------------------------------------------------------------- vehicles
    upload(TX_STEEL, 128, [](float u, float v, int, int) {
        float n = fbm(u, v, 8, 111), fine = vnoise(u, v, 64, 112);
        float g = 0.86f + 0.1f * n + 0.06f * fine;
        float grime = fbm(u, v, 4, 113);
        g *= 1.0f - 0.18f * clamp01((grime - 0.55f) * 3);
        return RGBA{g, g, g, 1};
    });
    upload(TX_CAMO_DE, 256, [](float u, float v, int, int) {
        // Dunkelgelb with olive and red-brown stripes (ambush-style blotches)
        RGBA yel{0.78f, 0.68f, 0.44f, 1}, grn{0.36f, 0.41f, 0.25f, 1}, brn{0.50f, 0.32f, 0.22f, 1};
        float a = fbm(u * 1.0f, v * 1.0f + u * 0.3f, 4, 121), b = fbm(u + 0.3f, v * 1.0f - u * 0.2f, 4, 122);
        RGBA c = yel;
        if (a > 0.58f) c = grn;
        else if (b > 0.60f) c = brn;
        float fine = vnoise(u, v, 64, 123), grime = fbm(u, v, 8, 124);
        return mul(c, (0.88f + 0.14f * fine) * (1.0f - 0.15f * clamp01((grime - 0.55f) * 3)));
    });
    upload(TX_GREEN_SU, 128, [](float u, float v, int, int) {
        RGBA c{0.33f, 0.40f, 0.22f, 1};
        float n = fbm(u, v, 8, 131), fine = vnoise(u, v, 64, 132), grime = fbm(u, v, 4, 133);
        c = mul(c, 0.88f + 0.2f * n + 0.06f * fine);
        if (grime > 0.6f) c = mix(c, RGBA{0.40f, 0.36f, 0.26f, 1}, clamp01((grime - 0.6f) * 4) * 0.5f); // mud
        return c;
    });
    upload(TX_GREY_DE, 128, [](float u, float v, int, int) {
        RGBA c{0.38f, 0.40f, 0.42f, 1};
        float n = fbm(u, v, 8, 141), fine = vnoise(u, v, 64, 142), dust = fbm(u, v, 4, 143);
        c = mul(c, 0.9f + 0.16f * n + 0.06f * fine);
        if (dust > 0.58f) c = mix(c, RGBA{0.52f, 0.48f, 0.40f, 1}, clamp01((dust - 0.58f) * 4) * 0.5f);
        return c;
    });
    upload(TX_TRACK, 64, [](float u, float, int px, int py) {
        int link = px / 8;
        float lx = (px % 8) / 8.0f;
        RGBA c{0.26f, 0.25f, 0.24f, 1};
        if (lx < 0.18f) c = RGBA{0.10f, 0.10f, 0.10f, 1};              // gap between links
        else if (lx > 0.4f && lx < 0.62f) c = RGBA{0.38f, 0.36f, 0.33f, 1}; // grouser
        if (py % 32 < 2) c = mul(c, 0.7f);                              // centre guide
        c = mul(c, 0.85f + 0.3f * hash3(link, py / 8, 151));
        (void)u;
        return c;
    });
    upload(TX_RUBBER, 64, [](float u, float v, int, int) {
        float g = 0.16f + 0.05f * vnoise(u, v, 16, 161);
        if (std::fmod(u * 8, 1.0f) < 0.2f) g *= 0.7f;
        return RGBA{g, g, g, 1};
    });
    upload(TX_CANVAS, 128, [](float u, float v, int px, int py) {
        float weave = ((px + py) % 2) ? 0.97f : 0.92f;
        float n = fbm(u, v, 8, 171);
        float g = weave * (0.84f + 0.18f * n);
        return RGBA{g, g, g * 0.95f, 1};
    });
    upload(TX_CLOTH, 64, [](float u, float v, int px, int py) {
        float g = ((px / 2 + py / 2) % 2 ? 0.96f : 0.9f) * (0.9f + 0.12f * vnoise(u, v, 16, 181));
        return RGBA{g, g, g, 1};
    });

    // ---------------------------------------------------------------- props
    upload(TX_SANDBAG, 128, [](float u, float v, int, int) {
        Cell c = blocks(u, v, 4, 8);
        float dx = c.lx - 0.5f, dy = c.ly - 0.5f;
        float bulge = 1.0f - (dx * dx * 2.2f + dy * dy * 3.0f);
        float h = hash3(c.id, 2, 191);
        RGBA b{0.64f + 0.08f * h, 0.57f + 0.06f * h, 0.42f, 1};
        b = mul(b, 0.55f + 0.5f * clamp01(bulge));
        return mul(b, 0.9f + 0.15f * vnoise(u, v, 64, 192));
    });
    upload(TX_LEAVES, 128, [](float u, float v, int, int) {
        float a = fbm(u, v, 16, 201), b = vnoise(u, v, 48, 202);
        RGBA c{0.26f, 0.38f, 0.16f, 1};
        c = mix(c, RGBA{0.38f, 0.48f, 0.20f, 1}, clamp01((a - 0.5f) * 3));
        if (b < 0.25f) c = mul(c, 0.55f);
        return c;
    });
    upload(TX_PINE, 128, [](float u, float v, int, int) {
        float a = fbm(u * 2, v, 16, 211);
        float needle = std::fabs(std::sin((u * 24 + v * 10) * PI_F));
        RGBA c{0.14f, 0.27f, 0.15f, 1};
        c = mul(c, 0.75f + 0.45f * a + 0.15f * needle);
        return c;
    });
    upload(TX_PUFF, 64, [](float u, float v, int, int) {
        float dx = u - 0.5f, dy = v - 0.5f;
        float r = std::sqrt(dx * dx + dy * dy) * 2;
        float n = fbm(u, v, 4, 221);
        float a = clamp01(1.0f - r) * (0.55f + 0.6f * n);
        a = clamp01(a * 1.6f);
        float g = 0.85f + 0.15f * n;
        return RGBA{g, g, g, a * a};
    });
    upload(TX_BELT, 64, [](float u, float v, int px, int) {
        float g = 0.19f + 0.04f * vnoise(u, v, 16, 231);
        if (px % 16 < 3) g = 0.30f; // cross ribs
        return RGBA{g, g, g * 1.05f, 1};
    });
    upload(TX_PILE, 128, [](float u, float v, int px, int py) {
        int cx = px / 6, cy = py / 6;
        float h = hash3(cx, cy, 241);
        float lx = (px % 6) / 5.0f - 0.5f, ly = (py % 6) / 5.0f - 0.5f;
        float g = 0.7f + 0.35f * h - 0.5f * (lx * lx + ly * ly);
        return RGBA{g, g, g, 1};
        (void)u; (void)v;
    });
}
