// Procedural textures, generated at start-up (no asset files). All are tileable and mip-mapped.
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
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

void upload(int id, int n, const std::function<RGBA(float, float, int, int)>& fn) {
    std::vector<float> img((size_t)n * n * 4);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            RGBA c = fn((x + 0.5f) / n, (y + 0.5f) / n, x, y);
            float* p = &img[((size_t)y * n + x) * 4];
            p[0] = clamp01(c.r); p[1] = clamp01(c.g); p[2] = clamp01(c.b); p[3] = clamp01(c.a);
        }
    glGenTextures(1, &g_tex[id]);
    glBindTexture(GL_TEXTURE_2D, g_tex[id]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    int level = 0;
    std::vector<float> cur = img;
    int sz = n;
    while (true) {
        std::vector<uint8_t> px((size_t)sz * sz * 4);
        for (size_t i = 0; i < px.size(); i++) px[i] = (uint8_t)std::lround(cur[i] * 255.0f);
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
    upload(TX_GRASS, 256, [](float u, float v, int, int) {
        float big = fbm(u, v, 4, 1), mid = fbm(u, v, 16, 2), fine = vnoise(u, v, 128, 3);
        RGBA a{0.30f, 0.40f, 0.17f, 1}, dry{0.47f, 0.46f, 0.25f, 1}, dark{0.20f, 0.29f, 0.12f, 1};
        RGBA c = mix(a, dry, clamp01((big - 0.5f) * 2.2f + 0.3f) * 0.6f);
        c = mix(c, dark, clamp01((mid - 0.55f) * 3));
        c = mul(c, 0.82f + 0.36f * fine);
        // blades
        float bl = vnoise(u * 3, v, 96, 9);
        if (bl > 0.78f) c = mul(c, 1.18f);
        if (hash3((int)(u * 256), (int)(v * 256), 5) > 0.992f) c = RGBA{0.85f, 0.80f, 0.45f, 1}; // flowers
        return c;
    });
    upload(TX_YARD, 256, [](float u, float v, int px, int py) {
        float big = fbm(u, v, 4, 11), mid = fbm(u, v, 24, 12), fine = vnoise(u, v, 128, 13);
        RGBA c{0.46f, 0.42f, 0.35f, 1};
        c = mix(c, RGBA{0.36f, 0.32f, 0.26f, 1}, clamp01((big - 0.45f) * 2));
        c = mul(c, 0.86f + 0.22f * mid + 0.14f * fine);
        if (hash3(px / 2, py / 2, 14) > 0.93f) c = mul(c, 1.25f);                                     // pebbles
        float tuft = fbm(u, v, 8, 15);
        if (tuft > 0.64f && vnoise(u, v, 96, 16) > 0.45f) c = mix(c, RGBA{0.33f, 0.40f, 0.19f, 1}, 0.7f); // sparse grass
        return c;
    });
    upload(TX_MUD, 256, [](float u, float v, int, int) {
        float big = fbm(u, v, 4, 21), fine = fbm(u, v, 32, 22);
        RGBA c{0.31f, 0.25f, 0.18f, 1};
        c = mul(c, 0.8f + 0.4f * fine);
        if (big > 0.6f) c = mix(c, RGBA{0.22f, 0.19f, 0.16f, 1}, clamp01((big - 0.6f) * 6)); // puddles
        float rut = std::fabs(std::sin((u + fbm(u, v, 4, 23) * 0.15f) * 2 * PI_F * 4));
        if (rut < 0.12f) c = mul(c, 0.82f);
        return c;
    });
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
