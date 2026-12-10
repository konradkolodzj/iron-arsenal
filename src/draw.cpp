// World rendering: textured ground and buildings, 3D models, effects. Uses the depth buffer, so draw
// order only matters inside the translucent pass.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app.h"
#include "imgui.h"
#include "lang.h"
#include "models.h"

Color factionColor(Faction f, bool infantry) {
    if (f == F_GERMANY) return infantry ? Color(0.42f, 0.46f, 0.40f) : Color(0.44f, 0.47f, 0.50f);
    return infantry ? Color(0.56f, 0.52f, 0.34f) : Color(0.34f, 0.42f, 0.22f);
}

static float hash2(int x, int y) {
    unsigned h = (unsigned)(x * 374761393 + y * 668265263);
    h = (h ^ (h >> 13)) * 1274126177u;
    return (h & 0xffff) / 65535.0f;
}
// smooth value noise over the map (for low-frequency ground tint)
static float vnoise(float x, float y) {
    int ix = (int)std::floor(x), iy = (int)std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = hash2(ix, iy), b = hash2(ix + 1, iy), c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

// culling: m is a margin in pixels at the isometric zoom; in perspective it grows for things near the camera
static bool onScreen(const Camera& c, V2 p, float m = 120) {
    if (p.w <= 0) return false;
    if (c.persp) m *= std::max(1.0f, c.zoomAt(p) / std::max(0.05f, c.zoom));
    return p.x > -m && p.y > -m && p.x < c.sw + m && p.y < c.sh + m;
}

// flat textured quad lying on the ground, uv 0..1 (decals, blob shadows)
static void groundDecal(Iso& iso, int tex, float cx, float cy, float rx, float ry, float ang, float z, Color c) {
    float ca = std::cos(ang), sa = std::sin(ang);
    auto P = [&](float lx, float ly) { return iso.cam.toScreen(cx + lx * ca - ly * sa, cy + lx * sa + ly * ca, z); };
    float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    iso.b.quadT(tex, P(-rx, -ry), P(rx, -ry), P(rx, ry), P(-rx, ry), uv, c);
}

// ------------------------------------------------------------------ ground
static Color groundTint(float x, float y, bool grass) {
    float n = vnoise(x * 0.17f, y * 0.17f) * 0.6f + vnoise(x * 0.45f + 31, y * 0.45f) * 0.4f;
    float k = 0.86f + 0.26f * n;
    if (grass) {
        float dry = vnoise(x * 0.09f + 7, y * 0.09f + 3);
        return Color(k * (0.92f + 0.22f * dry), k, k * (0.9f - 0.1f * dry));
    }
    return Color(k, k, k * 0.98f);
}

static const int CS_R = 128, CS_CELL = 4, CS_FIELD = 16;
// versus: a map column as its owner sees it (side 1's half is side 0's turned round), and where the road runs
static int localX(const Game& g, int x) { return g.versus && x >= MAP_W / 2 ? MAP_W - 1 - x : x; }
static float roadEnd(const App& a) {
    if (a.g.versus) return MAP_W - FRONT_X + 1.5f; // from one front line to the other
    return a.cam.persp ? MAP_W + (float)CS_R : (float)MAP_W; // out to the horizon in the east
}
static bool nearRoad(const App& a, float x, float y, float d) {
    return x > FRONT_X - 2 && x < roadEnd(a) + 0.5f && std::fabs(y - a.g.roadY(x)) < d;
}
// every side's train (versus: side 1's runs on its own railway, its model turned round the middle of the map)
static void drawTrains(const Game& g, Iso& iso) {
    for (int s = 0; s < (g.versus ? 2 : 1); s++) {
        iso.turn = s == 1;
        iso.turnX = MAP_W * 0.5f;
        iso.turnY = MAP_H * 0.5f;
        drawTrainModel(iso, g.sd[s].train);
    }
    iso.turn = false;
}

static void drawGround(App& a, Iso& iso) {
    Game& g = a.g;
    float m = 90 * a.cam.zoom + 40;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            V2 c = a.cam.toScreen(x + 0.5f, y + 0.5f);
            if (!onScreen(a.cam, c, m)) continue;
            int bi = g.at(x, y);
            if (bi >= 0 && g.buildings[bi].type == B_TRENCH) continue; // the trench pit replaces the ground
            int lx = localX(g, x);
            int tex = lx < 2 ? TX_GRAVEL : (lx < FRONT_X ? TX_YARD : TX_GRASS);
            bool grass = tex == TX_GRASS;
            float s = tex == TX_GRAVEL ? 0.5f : 0.25f;
            float x0 = (float)x, y0 = (float)y, x1 = x + 1.0f, y1 = y + 1.0f;
            float uv[8] = {x0 * s, y0 * s, x1 * s, y0 * s, x1 * s, y1 * s, x0 * s, y1 * s};
            iso.b.quadT4(tex, a.cam.toScreen(x0, y0), a.cam.toScreen(x1, y0), a.cam.toScreen(x1, y1), a.cam.toScreen(x0, y1), uv,
                         groundTint(x0, y0, grass), groundTint(x1, y0, grass), groundTint(x1, y1, grass), groundTint(x0, y1, grass));
        }
    // railway: ballast bed, sleepers, rails (extends off the map both ways)
    V2 top = a.cam.toGrid(0, 0), bot = a.cam.toGrid((float)a.cam.sw, (float)a.cam.sh);
    V2 l = a.cam.toGrid(0, (float)a.cam.sh), r = a.cam.toGrid((float)a.cam.sw, 0);
    float yMin = std::min(std::min(top.y, bot.y), std::min(l.y, r.y)) - 3, yMax = std::max(std::max(top.y, bot.y), std::max(l.y, r.y)) + 3;
    yMin = std::max(yMin, -30.0f);
    yMax = std::min(yMax, MAP_H + 30.0f);
    for (int s = 0; s < (g.versus ? 2 : 1) && yMax > yMin; s++) {
        Xf w0(0, 0, 0, 0);
        iso.turn = s == 1; // side 1's railway: side 0's turned round the middle of the map
        iso.turnX = MAP_W * 0.5f;
        iso.turnY = MAP_H * 0.5f;
        float ya = s ? MAP_H - yMax : yMin, yb = s ? MAP_H - yMin : yMax;
        for (float y = std::floor(ya / 4) * 4; y < yb; y += 4) {
            iso.boxT(0.12f, y, 1.88f, y + 4, 0, 0.06f, Color(0.8f, 0.78f, 0.75f), TX_GRAVEL, Color(0.85f, 0.83f, 0.8f), TX_GRAVEL);
            for (int k = 0; k < 8; k++) {
                float sy = y + k * 0.5f + 0.16f;
                iso.boxL(w0, 0.3f, 1.7f, sy, sy + 0.18f, 0.06f, 0.095f, Color(0.42f, 0.32f, 0.24f), TX_PLANKS);
            }
            for (int k = 0; k < 2; k++) {
                float rx = k ? 1.33f : 0.62f;
                iso.boxL(w0, rx, rx + 0.05f, y, y + 4, 0.095f, 0.135f, Color(0.5f, 0.48f, 0.46f), TX_STEEL);
                iso.boxL(w0, rx + 0.01f, rx + 0.04f, y, y + 4, 0.135f, 0.14f, Color(0.85f, 0.85f, 0.88f));
            }
        }
    }
    iso.turn = false;
}

// soft decals over the ground (translucent pass): the mud strip along the front, craters and scorch
static void drawGroundDecals(App& a, Iso& iso) {
    Game& g = a.g;
    float m = 90 * a.cam.zoom + 40;
    // mud churned up along the front line, fading out both ways
    std::vector<int> mudX; // the columns either side of the front line (versus: both front lines)
    for (int x = FRONT_X - 3; x < FRONT_X + 4; x++) {
        mudX.push_back(x);
        if (g.versus) mudX.push_back(MAP_W - 1 - x);
    }
    for (int y = 0; y < MAP_H; y++)
        for (int x : mudX) {
            if (!onScreen(a.cam, a.cam.toScreen(x + 0.5f, y + 0.5f), m)) continue;
            int bi = g.at(x, y);
            if (bi >= 0 && g.buildings[bi].type == B_TRENCH) continue;
            float front = x < MAP_W / 2 ? (float)FRONT_X : (float)(MAP_W - FRONT_X);
            auto alpha = [&](float gx, float gy) {
                float d = std::fabs(gx - front) / 3.5f;
                float n = vnoise(gx * 0.6f, gy * 0.6f);
                return std::clamp((1 - d) * (0.55f + 0.6f * n), 0.0f, 0.9f);
            };
            float x0 = (float)x, y0 = (float)y, x1 = x + 1.0f, y1 = y + 1.0f, s = 0.25f;
            float uv[8] = {x0 * s, y0 * s, x1 * s, y0 * s, x1 * s, y1 * s, x0 * s, y1 * s};
            Color c(0.95f, 0.92f, 0.88f);
            iso.b.quadT4(TX_MUD, a.cam.toScreen(x0, y0, 0.002f), a.cam.toScreen(x1, y0, 0.002f), a.cam.toScreen(x1, y1, 0.002f),
                         a.cam.toScreen(x0, y1, 0.002f), uv, c.withA(alpha(x0, y0)), c.withA(alpha(x1, y0)), c.withA(alpha(x1, y1)),
                         c.withA(alpha(x0, y1)));
        }
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            uint8_t d = g.decor[y * MAP_W + x];
            if (d != 1 && d != 3) continue;
            if (!onScreen(a.cam, a.cam.toScreen(x + 0.5f, y + 0.5f), m)) continue;
            float cx = x + 0.3f + 0.4f * hash2(x, y + 5), cy = y + 0.3f + 0.4f * hash2(x + 9, y);
            float r = 0.35f + 0.25f * hash2(x + 3, y + 1);
            if (d == 1) { // shell crater: churned rim and a dark hollow
                groundDecal(iso, TX_PUFF, cx, cy, r * 1.5f, r * 1.4f, hash2(x, y) * 3, 0.003f, Color(0.42f, 0.34f, 0.24f, 0.8f));
                groundDecal(iso, TX_PUFF, cx, cy, r * 0.8f, r * 0.75f, 0, 0.004f, Color(0.12f, 0.1f, 0.07f, 0.85f));
            } else {
                groundDecal(iso, TX_PUFF, cx, cy, r * 1.6f, r * 1.4f, hash2(x, y) * 3, 0.003f, Color(0.05f, 0.05f, 0.05f, 0.75f));
            }
        }
    // fresh shell holes: thrown-up earth, the scorched pit, blackened at first
    for (auto& c : g.craters) {
        if (!onScreen(a.cam, a.cam.toScreen(c.x, c.y), m)) continue;
        float fresh = std::max(0.0f, 1.0f - c.t / 40.0f);
        float rot = c.x * 7.3f + c.y * 3.1f;
        groundDecal(iso, TX_PUFF, c.x, c.y, c.r * 2.6f, c.r * 2.3f, rot, 0.0032f, Color(0.36f, 0.29f, 0.2f, 0.75f));
        groundDecal(iso, TX_PUFF, c.x, c.y, c.r * 1.5f, c.r * 1.4f, rot + 1, 0.0036f, Color(0.2f, 0.16f, 0.11f, 0.85f));
        groundDecal(iso, TX_PUFF, c.x, c.y, c.r * 0.85f, c.r * 0.8f, 0, 0.004f, Color(0.07f, 0.06f, 0.05f, 0.9f));
        if (fresh > 0) groundDecal(iso, TX_PUFF, c.x, c.y, c.r * 3.2f, c.r * 3.0f, rot, 0.0034f, Color(0.04f, 0.035f, 0.03f, 0.45f * fresh));
    }
}

// ------------------------------------------------------------------ trees (map and countryside)
static void drawBush(Iso& iso, int x, int y, float cx, float cy, Color tint) {
    Xf w0(0, 0, 0, 0);
    for (int k = 0; k < 3; k++) {
        float ox = (hash2(x + k, y) - 0.5f) * 0.35f, oy = (hash2(x, y + k) - 0.5f) * 0.35f;
        float r = 0.16f + 0.08f * hash2(x + k, y + k);
        iso.dome(w0, cx + ox, cy + oy, 0, r, r, r * 1.1f, 8, tint, TX_LEAVES);
    }
}
static void drawLeafTree(Iso& iso, int x, int y, float cx, float cy, float h, Color tint, bool cheap = false) {
    Xf w0(0, 0, 0, 0);
    float th = 0.8f + 0.5f * h;
    iso.cyl(w0, {cx, cy, 0}, {cx, cy, th}, 0.05f, 0.035f, cheap ? 4 : 6, Color(0.36f, 0.27f, 0.2f), TX_PLANKS);
    for (int k = 0; k < (cheap ? 2 : 3); k++) {
        float ox = (hash2(x + k, y + 3) - 0.5f) * 0.3f, oy = (hash2(x + 3, y + k) - 0.5f) * 0.3f;
        float r = 0.3f + 0.12f * hash2(x + k, y + 2 * k);
        float z = th - 0.25f + 0.15f * k;
        if (!cheap) iso.cyl(w0, {cx + ox, cy + oy, z - r * 0.4f}, {cx + ox, cy + oy, z}, r * 0.7f, r, 8, tint, TX_LEAVES, true);
        iso.dome(w0, cx + ox, cy + oy, cheap ? z - r * 0.4f : z, r, r, r * (cheap ? 1.2f : 0.8f), cheap ? 6 : 8, tint, TX_LEAVES);
    }
}
static void drawPine(Iso& iso, float cx, float cy, float h, Color tint, bool cheap = false) {
    Xf w0(0, 0, 0, 0);
    float th = 1.4f + 0.8f * h;
    iso.cyl(w0, {cx, cy, 0}, {cx, cy, th * 0.3f}, 0.05f, 0.04f, cheap ? 4 : 6, Color(0.35f, 0.25f, 0.18f), TX_PLANKS);
    int segs = cheap ? 6 : 8;
    for (int k = 0; k < 3; k++) {
        float z0 = th * (0.18f + 0.24f * k), z1 = z0 + th * (0.42f - 0.06f * k);
        float r = (0.42f - 0.1f * k) * (0.8f + 0.4f * h);
        float fp[16];
        for (int i = 0; i < segs; i++) {
            float t = (i + 0.5f) * 2 * PI_F / segs;
            fp[i * 2] = cx + std::cos(t) * r;
            fp[i * 2 + 1] = cy + std::sin(t) * r;
        }
        iso.frustum(w0, fp, segs, z0, z1, 0.06f, tint, TX_PINE);
    }
}

static void drawVegetation(App& a, Iso& iso) {
    Game& g = a.g;
    float m = 160 * a.cam.zoom + 40;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            uint8_t d = g.decor[y * MAP_W + x];
            if (d != 2 && d != 4 && d != 5) continue;
            if (g.at(x, y) >= 0) continue;
            if (!onScreen(a.cam, a.cam.toScreen(x + 0.5f, y + 0.5f), m)) continue;
            float cx = x + 0.3f + 0.4f * hash2(x, y + 5), cy = y + 0.3f + 0.4f * hash2(x + 9, y);
            float h = hash2(x + 2, y + 7);
            Color tint(0.85f + 0.3f * h, 0.9f + 0.2f * h, 0.8f);
            if (d == 2) drawBush(iso, x, y, cx, cy, tint);
            else if (d == 4) drawLeafTree(iso, x, y, cx, cy, h, tint);
            else drawPine(iso, cx, cy, h, tint);
        }
    // rocks, shell-shattered trees and hedgerows on the battlefield
    Xf w0(0, 0, 0, 0);
    for (int y = 0; y < MAP_H; y++)
        for (int x = FRONT_X; x < MAP_W; x++) {
            uint8_t d = g.decor[y * MAP_W + x];
            if (d != DC_ROCK && d != DC_STUMP && d != DC_HEDGE) continue;
            if (g.at(x, y) >= 0) continue;
            if (!onScreen(a.cam, a.cam.toScreen(x + 0.5f, y + 0.5f), m)) continue;
            float cx = x + 0.3f + 0.4f * hash2(x, y + 5), cy = y + 0.3f + 0.4f * hash2(x + 9, y);
            float h = hash2(x + 2, y + 7);
            if (d == DC_ROCK) {
                Color stone(0.62f + 0.1f * h, 0.6f + 0.1f * h, 0.56f + 0.08f * h);
                iso.dome(w0, cx, cy, -0.03f, 0.22f + 0.12f * h, 0.16f + 0.1f * h, 0.16f + 0.1f * h, 7, stone, TX_CONCRETE);
                iso.dome(w0, cx + 0.22f, cy + 0.12f, -0.02f, 0.11f, 0.09f, 0.08f, 6, stone * 0.9f, TX_CONCRETE);
            } else if (d == DC_STUMP) { // a tree snapped by shellfire, its crown lying beside it
                Color bark(0.32f, 0.25f, 0.19f), wood(0.62f, 0.5f, 0.36f);
                float th = 0.25f + 0.35f * h;
                iso.cyl(w0, {cx, cy, 0}, {cx, cy, th}, 0.07f, 0.055f, 6, bark, TX_PLANKS);
                for (int k = 0; k < 3; k++) {
                    float an = k * 2.1f + h * 5;
                    iso.rod(w0, {cx + std::cos(an) * 0.03f, cy + std::sin(an) * 0.03f, th - 0.02f},
                            {cx + std::cos(an) * 0.06f, cy + std::sin(an) * 0.06f, th + 0.12f + 0.1f * hash2(x + k, y)}, 0.025f, wood);
                }
                if (h > 0.4f) {
                    float an = h * 9, l = 0.7f + 0.4f * h;
                    P3 b0{cx + std::cos(an) * 0.15f, cy + std::sin(an) * 0.15f, 0.05f}, b1{cx + std::cos(an) * l, cy + std::sin(an) * l, 0.07f};
                    iso.cyl(w0, b0, b1, 0.06f, 0.035f, 6, bark, TX_PLANKS);
                    iso.rod(w0, b1 * 0.6f + b0 * 0.4f, b1 * 0.6f + b0 * 0.4f + P3{-std::sin(an) * 0.25f, std::cos(an) * 0.25f, 0.12f}, 0.02f, bark);
                }
            } else { // hedgerow: a dense row of shrubs with the odd tree
                Color tint(0.78f + 0.2f * h, 0.86f + 0.15f * h, 0.74f);
                for (int k = 0; k < 3; k++) {
                    float oy = y + 0.17f + k * 0.33f, ox = x + 0.5f + (hash2(x + k, y + 3) - 0.5f) * 0.3f;
                    float r = 0.24f + 0.1f * hash2(x + k, y + k);
                    iso.dome(w0, ox, oy, 0, r, r * 0.9f, r * 1.25f, 7, tint, TX_LEAVES);
                }
                if (h < 0.12f) drawLeafTree(iso, x, y, cx, cy, h + 0.5f, tint);
            }
        }
}

// a few single blades of grass standing up out of the turf, swaying in the wind (only when the camera is close)
static void drawGrassBlades(App& a, Iso& iso) {
    Game& g = a.g;
    float t = a.realTime;
    // a blade is thin and lets light through, so it is not shaded like a solid face: it is drawn with its
    // own colours, dark at the root (in the turf's shade) and bright at the tip (in the sun)
    static const float uv[6] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    auto tri = [&](P3 p0, P3 p1, P3 p2, Color c0, Color c1, Color c2) {
        iso.b.triT(TX_WHITE, a.cam.toScreen(p0.x, p0.y, p0.z), a.cam.toScreen(p1.x, p1.y, p1.z), a.cam.toScreen(p2.x, p2.y, p2.z), uv, c0, c1, c2);
    };
    for (int y = 0; y < MAP_H; y++)
        for (int x = 2; x < MAP_W; x++) {
            V2 c = a.cam.toScreen(x + 0.5f, y + 0.5f);
            if (!onScreen(a.cam, c, 40)) continue;
            float z = a.cam.zoomAt(c);
            float lod = std::clamp((z - 1.2f) / 1.6f, 0.0f, 1.0f); // fade in as the camera comes closer
            if (lod <= 0) continue;
            uint8_t d = g.decor[y * MAP_W + x];
            if (d == 1 || d == 3 || d == DC_ROAD || d == DC_RUIN || d == DC_HEDGE) continue;
            if (g.at(x, y) >= 0) continue;
            bool field = localX(g, x) >= FRONT_X;
            float hn = hash2(x * 3 + 1, y * 5 + 2);
            int n = field ? 2 + (int)(hn * 3.99f) : (hn < 0.3f ? 1 : 0); // tufts on this tile (the factory yard is mostly bare)
            n = (int)std::ceil(n * lod - 0.01f);
            if (n <= 0) continue;
            Color tint = groundTint(x + 0.5f, y + 0.5f, true);
            for (int k = 0; k < n; k++) {
                float tx = x + 0.08f + 0.84f * hash2(x * 7 + k * 13, y * 3 + 1), ty = y + 0.08f + 0.84f * hash2(x * 5 + 2, y * 11 + k * 7);
                float th = hash2(x + k * 31, y * 7 + k);
                int nb = 3 + (int)(th * 5);
                float hgt = 0.06f + 0.075f * hash2(x * 13 + k, y + 3 * k);  // 25-60 cm
                bool dry = hash2(x * 2 + k, y * 9) < 0.25f;
                auto tinted = [&](Color c, float f) { return Color(c.r * tint.r * f, c.g * tint.g * f, c.b * tint.b * f); };
                float wind = std::sin(t * 1.6f + tx * 0.9f + ty * 0.6f) * 0.5f + std::sin(t * 2.7f + tx * 2.1f) * 0.25f;
                for (int b = 0; b < nb; b++) {
                    float an = hash2(x * 17 + b, y * 19 + k * 5 + b) * 2 * PI_F;
                    float rr = 0.014f * hash2(x + b * 3, y + k * 11);
                    float bx = tx + std::cos(an) * rr, by = ty + std::sin(an) * rr;
                    float bh = hgt * (0.65f + 0.45f * hash2(x * 3 + b, y * 23 + k));
                    float lean = bh * (0.12f + 0.35f * hash2(x + b * 7, y * 5 + k * 3)); // leaning out of the tuft
                    float lx = std::cos(an) * lean, ly = std::sin(an) * lean;
                    float sway = bh * 0.18f * wind;
                    float wx = -std::sin(an) * 0.007f, wy = std::cos(an) * 0.007f; // half width at the root
                    float br = 0.85f + 0.3f * hash2(x * 29 + b, y * 31 + k);         // each blade a little different
                    Color low = tinted(dry ? Color(0.40f, 0.37f, 0.21f) : Color(0.22f, 0.31f, 0.12f), br);
                    Color mid = tinted(dry ? Color(0.58f, 0.54f, 0.32f) : Color(0.36f, 0.48f, 0.19f), br);
                    Color tip = tinted(dry ? Color(0.74f, 0.69f, 0.44f) : Color(0.56f, 0.68f, 0.30f), br);
                    P3 r0{bx - wx, by - wy, 0}, r1{bx + wx, by + wy, 0};
                    float mx = bx + lx * 0.4f + sway * 0.3f, my = by + ly * 0.4f + sway * 0.2f, mz = bh * 0.55f;
                    P3 m0{mx - wx * 0.7f, my - wy * 0.7f, mz}, m1{mx + wx * 0.7f, my + wy * 0.7f, mz};
                    P3 tp{bx + lx + sway, by + ly + sway * 0.6f, bh};
                    tri(r0, r1, m1, low, low, mid);
                    tri(r0, m1, m0, low, mid, mid);
                    tri(m0, m1, tp, mid, mid, tip);
                }
            }
        }
}

// ------------------------------------------------------------------ sky and the countryside around the map
static const Color HAZE(0.70f, 0.74f, 0.72f);
static int s_fieldSeed = 0; // from the battlefield seed: the farms around the map change with it

// distance (tiles) from the map rectangle
static float outsideMap(float x, float y) {
    float dx = std::max(std::max(-x, x - MAP_W), 0.0f), dy = std::max(std::max(-y, y - MAP_H), 0.0f);
    return std::sqrt(dx * dx + dy * dy);
}
// field type of the countryside cell holding (x, y): 0 meadow, 1 wheat, 2 ploughed, 3 pasture, 4 woods
static int fieldType(float x, float y) {
    int fx = (int)std::floor(x / CS_FIELD), fy = (int)std::floor(y / CS_FIELD);
    float h = hash2(fx * 7 + 3 + s_fieldSeed, fy * 13 + 1 + s_fieldSeed * 3);
    if (outsideMap(x, y) < 6) return h < 0.3f ? 4 : 0;
    return h < 0.3f ? 0 : h < 0.45f ? 1 : h < 0.6f ? 2 : h < 0.75f ? 3 : 4;
}

static void drawSky(App& a, Batch& b) {
    const Camera& c = a.cam;
    float W = (float)c.sw, H = (float)c.sh;
    float hl = std::sqrt(c.fx * c.fx + c.fy * c.fy);
    float hy = -1e9f;
    if (hl > 1e-3f) {
        V2 p = c.toScreen(c.ex + c.fx / hl * 500, c.ey + c.fy / hl * 500, c.ez);
        if (p.w > 0) hy = p.y;
    }
    float uv[8] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    Color top(0.38f, 0.52f, 0.68f), mid(0.58f, 0.68f, 0.76f);
    if (hy > 0) {
        float y0 = std::min(0.0f, hy - H * 0.9f), ym = hy - H * 0.12f;
        auto band = [&](float ya, float yb, Color ca, Color cb) {
            b.quadT4(TX_WHITE, {0, ya}, {W, ya}, {W, yb}, {0, yb}, uv, ca, ca, cb, cb);
        };
        band(y0, ym, top, mid);
        band(ym, hy, mid, HAZE);
    }
    float g0 = std::max(0.0f, hy);
    if (g0 < H) b.quadT4(TX_WHITE, {0, g0}, {W, g0}, {W, H}, {0, H}, uv, HAZE, HAZE, HAZE, HAZE);
}

static Color fieldColor(int t, float x, float y) {
    float n = 0.9f + 0.2f * vnoise(x * 0.13f, y * 0.13f);
    switch (t) {
    case 1: return Color(1.28f * n, 1.12f * n, 0.55f * n);   // ripe wheat
    case 2: return Color(0.78f * n, 0.72f * n, 0.66f * n);   // ploughed (mud texture)
    case 3: return Color(0.82f * n, 0.95f * n, 0.72f * n);   // lush pasture
    case 4: return Color(0.72f * n, 0.80f * n, 0.62f * n);   // woodland floor
    default: return groundTint(x, y, true);
    }
}

static void drawCountryside(App& a, Iso& iso) {
    if (!a.cam.persp) return;
    float m = 140 * a.cam.zoom + 60;
    for (int y = -CS_R; y < MAP_H + CS_R; y += CS_CELL)
        for (int x = -CS_R; x < MAP_W + CS_R; x += CS_CELL) {
            if (x >= 0 && y >= 0 && x < MAP_W && y < MAP_H) continue;
            if (!onScreen(a.cam, a.cam.toScreen(x + 2.0f, y + 2.0f), m)) continue;
            int t = fieldType(x + 2.0f, y + 2.0f);
            int tex = t == 2 ? TX_MUD : TX_GRASS;
            float x0 = (float)x, y0 = (float)y, x1 = x0 + CS_CELL, y1 = y0 + CS_CELL, s = 0.25f;
            float uv[8] = {x0 * s, y0 * s, x1 * s, y0 * s, x1 * s, y1 * s, x0 * s, y1 * s};
            if (t == 1) { // wheat rows run across the field
                for (int i = 0; i < 8; i += 2) std::swap(uv[i], uv[i + 1]);
            }
            iso.b.quadT4(tex, a.cam.toScreen(x0, y0), a.cam.toScreen(x1, y0), a.cam.toScreen(x1, y1), a.cam.toScreen(x0, y1), uv,
                         fieldColor(t, x0, y0), fieldColor(t, x1, y0), fieldColor(t, x1, y1), fieldColor(t, x0, y1));
        }
}

// hedgerows along field edges and woods near the map
static void drawCountryTrees(App& a, Iso& iso) {
    if (!a.cam.persp || !a.scenery) return;
    float tm = 160 * a.cam.zoom + 40;
    for (int y = -40; y < MAP_H + 40; y += 2)
        for (int x = -40; x < MAP_W + 40; x += 2) {
            float cx = x + 0.4f + 1.2f * hash2(x + 11, y), cy = y + 0.4f + 1.2f * hash2(x, y + 17);
            float out = outsideMap(cx, cy);
            if (out < 1.5f) continue;
            if (cx > -3.5f && cx < 5.5f) continue; // keep the railway clear
            if (a.g.versus && cx > MAP_W - 5.5f && cx < MAP_W + 3.5f) continue; // (both railways)
            if (nearRoad(a, cx, cy, 2.2f)) continue; // and the road
            int t = fieldType(cx, cy);
            bool edgeX = std::fmod(cx + 4096.0f, (float)CS_FIELD) < 1.2f, edgeY = std::fmod(cy + 4096.0f, (float)CS_FIELD) < 1.2f;
            float h = hash2(x + 2, y + 7);
            bool wood = t == 4 && hash2(x + 5, y + 3) < 0.8f;
            bool hedge = !wood && (edgeX || edgeY) && hash2(x + 1, y + 9) < 0.55f && out < 34;
            if (!wood && !hedge) continue;
            if (!onScreen(a.cam, a.cam.toScreen(cx, cy), tm)) continue;
            Color tint(0.8f + 0.3f * h, 0.88f + 0.2f * h, 0.78f);
            bool cheap = a.cam.zoomAt(a.cam.toScreen(cx, cy)) < 0.35f;
            if (wood) {
                if (hash2(x + 3, y + 4) < 0.6f) drawPine(iso, cx, cy, h, tint, cheap);
                else drawLeafTree(iso, x, y, cx, cy, h, tint, cheap);
            } else if (h < 0.35f) drawLeafTree(iso, x, y, cx, cy, h, tint, cheap);
            else {
                drawBush(iso, x, y, cx, cy, tint);
                drawBush(iso, x + 1, y, cx + (edgeX ? 0 : 0.9f), cy + (edgeX ? 0.9f : 0), tint);
            }
        }
}

// the dirt road: a soft-edged mud strip with darker wheel ruts, out to the horizon in the east
static void drawRoad(App& a, Iso& iso) {
    float x0 = FRONT_X - 1.5f, x1 = roadEnd(a);
    float m = 80 * a.cam.zoom + 40;
    auto band = [&](float xa, float xb, float o0, float o1, float al0, float al1, Color c, int tex) {
        auto P = [&](float x, float o, float& ux, float& uy) {
            float yc = a.g.roadY(x), d = (a.g.roadY(x + 0.05f) - a.g.roadY(x - 0.05f)) / 0.1f;
            float l = std::sqrt(1 + d * d), nx = -d / l, ny = 1 / l;
            ux = x + nx * o; uy = yc + ny * o;
        };
        float ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;
        P(xa, o0, ax0, ay0); P(xa, o1, ax1, ay1); P(xb, o0, bx0, by0); P(xb, o1, bx1, by1);
        float s = 0.3f;
        float uv[8] = {ax0 * s, ay0 * s, bx0 * s, by0 * s, bx1 * s, by1 * s, ax1 * s, ay1 * s};
        float fa = std::clamp(std::min(xa - x0, x1 - xa) / 2.5f, 0.0f, 1.0f), fb = std::clamp(std::min(xb - x0, x1 - xb) / 2.5f, 0.0f, 1.0f);
        iso.b.quadT4(tex, a.cam.toScreen(ax0, ay0, 0.003f), a.cam.toScreen(bx0, by0, 0.003f), a.cam.toScreen(bx1, by1, 0.003f), a.cam.toScreen(ax1, ay1, 0.003f), uv,
                     c.withA(al0 * fa), c.withA(al0 * fb), c.withA(al1 * fb), c.withA(al1 * fa));
    };
    for (float x = x0; x < x1; x += 0.5f) {
        float st = x > MAP_W + 8 ? 2.0f : 0.5f;
        if (st > 0.5f && std::fmod(x - x0, 2.0f) > 0.01f) continue;
        if (!onScreen(a.cam, a.cam.toScreen(x, a.g.roadY(x)), m)) continue;
        float xb = x + st;
        Color road(0.86f, 0.78f, 0.66f), rut(0.42f, 0.36f, 0.3f);
        band(x, xb, -1.15f, -0.75f, 0, 0.85f, road, TX_MUD);
        band(x, xb, -0.75f, 0.75f, 0.85f, 0.85f, road, TX_MUD);
        band(x, xb, 0.75f, 1.15f, 0.85f, 0, road, TX_MUD);
        if (x < MAP_W + 8)
            for (int r = -1; r <= 1; r += 2) {
                band(x, xb, r * 0.42f - 0.07f, r * 0.42f, 0, 0.55f, rut, TX_WHITE);
                band(x, xb, r * 0.42f, r * 0.42f + 0.07f, 0.55f, 0, rut, TX_WHITE);
            }
    }
}

// farm lanes off the road: two worn wheel tracks with grass between (the lane's polyline, soft edges)
static void drawLanes(App& a, Iso& iso) {
    float m = 80 * a.cam.zoom + 40;
    for (auto& L : a.g.lanes) {
        size_t n = L.size();
        if (n < 2) continue;
        std::vector<float> nx(n), ny(n);
        for (size_t i = 0; i < n; i++) {
            size_t i0 = i > 0 ? i - 1 : 0, i1 = std::min(n - 1, i + 1);
            float dx = L[i1].first - L[i0].first, dy = L[i1].second - L[i0].second, l = std::max(1e-4f, std::hypot(dx, dy));
            nx[i] = -dy / l; ny[i] = dx / l;
        }
        for (size_t i = 0; i + 1 < n; i++) {
            if (!onScreen(a.cam, a.cam.toScreen(L[i].first, L[i].second), m)) continue;
            float fadeA = i == 0 ? 0.0f : 1.0f, fadeB = i + 2 == n ? 0.3f : 1.0f; // melts into the road, fades at the end
            auto band = [&](float o0, float o1, float al0, float al1, Color c, int tex) {
                float ax0 = L[i].first + nx[i] * o0, ay0 = L[i].second + ny[i] * o0, ax1 = L[i].first + nx[i] * o1, ay1 = L[i].second + ny[i] * o1;
                float bx0 = L[i + 1].first + nx[i + 1] * o0, by0 = L[i + 1].second + ny[i + 1] * o0;
                float bx1 = L[i + 1].first + nx[i + 1] * o1, by1 = L[i + 1].second + ny[i + 1] * o1;
                float s = 0.3f;
                float uv[8] = {ax0 * s, ay0 * s, bx0 * s, by0 * s, bx1 * s, by1 * s, ax1 * s, ay1 * s};
                iso.b.quadT4(tex, a.cam.toScreen(ax0, ay0, 0.003f), a.cam.toScreen(bx0, by0, 0.003f), a.cam.toScreen(bx1, by1, 0.003f),
                             a.cam.toScreen(ax1, ay1, 0.003f), uv, c.withA(al0 * fadeA), c.withA(al0 * fadeB), c.withA(al1 * fadeB), c.withA(al1 * fadeA));
            };
            Color road(0.86f, 0.78f, 0.66f);
            for (int r = -1; r <= 1; r += 2) { // a worn track for each wheel, the middle stays half grassed
                float c0 = r * 0.36f;
                band(c0 - 0.24f, c0 - 0.1f, 0, 0.8f, road, TX_MUD);
                band(c0 - 0.1f, c0 + 0.1f, 0.8f, 0.8f, road, TX_MUD);
                band(c0 + 0.1f, c0 + 0.24f, 0.8f, 0, road, TX_MUD);
            }
            band(-0.12f, 0.12f, 0.25f, 0.25f, road, TX_MUD);
        }
    }
}

// translucent haze that fades the countryside into the horizon
static void drawHaze(App& a, Iso& iso) {
    if (!a.cam.persp) return;
    float m = 140 * a.cam.zoom + 60;
    auto alpha = [](float x, float y) {
        float o = outsideMap(x, y);
        float t = std::clamp((o - 4) / (CS_R - 16.0f), 0.0f, 1.0f);
        return std::pow(t, 0.7f);
    };
    float uv[8] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    for (int y = -CS_R; y < MAP_H + CS_R; y += CS_CELL)
        for (int x = -CS_R; x < MAP_W + CS_R; x += CS_CELL) {
            if (x >= -4 && y >= -4 && x < MAP_W + 4 && y < MAP_H + 4) continue;
            if (!onScreen(a.cam, a.cam.toScreen(x + 2.0f, y + 2.0f), m)) continue;
            float x0 = (float)x, y0 = (float)y, x1 = x0 + CS_CELL, y1 = y0 + CS_CELL, z = 0.02f;
            iso.b.quadT4(TX_WHITE, a.cam.toScreen(x0, y0, z), a.cam.toScreen(x1, y0, z), a.cam.toScreen(x1, y1, z), a.cam.toScreen(x0, y1, z), uv,
                         HAZE.withA(alpha(x0, y0)), HAZE.withA(alpha(x1, y0)), HAZE.withA(alpha(x1, y1)), HAZE.withA(alpha(x0, y1)));
        }
}

// ------------------------------------------------------------------ belts and items
static void drawBelt(App& a, Iso& iso, const Building& b) {
    float x = (float)b.x, y = (float)b.y;
    int d = b.dir;
    float dx = (float)DX[d], dy = (float)DY[d];
    float px = -dy, py = dx;
    float cx = x + 0.5f, cy = y + 0.5f;
    Xf w0(0, 0, 0, 0);
    // belt surface: u runs along the travel direction and scrolls with the items
    float ph = std::fmod(a.g.time * BELT_SPEED, 1.0f);
    auto P = [&](float al, float ac, float z) { return a.cam.toScreen(cx + dx * al + px * ac, cy + dy * al + py * ac, z); };
    float uv[8] = {-ph, 0, 1 - ph, 0, 1 - ph, 1, -ph, 1};
    iso.b.quadT(TX_BELT, P(-0.5f, -0.36f, 0.05f), P(0.5f, -0.36f, 0.05f), P(0.5f, 0.36f, 0.05f), P(-0.5f, 0.36f, 0.05f), uv, Color(0.7f, 0.7f, 0.7f));
    // side frames (Factorio-ish yellow)
    Xf f(cx, cy, 0, std::atan2(dy, dx));
    Color fr(0.62f, 0.52f, 0.2f);
    iso.boxL(f, -0.5f, 0.5f, 0.36f, 0.44f, 0.0f, 0.075f, fr, TX_STEEL);
    iso.boxL(f, -0.5f, 0.5f, -0.44f, -0.36f, 0.0f, 0.075f, fr, TX_STEEL);
    iso.boxL(f, -0.5f, 0.5f, -0.36f, 0.36f, 0.0f, 0.04f, Color(0.2f, 0.2f, 0.21f), TX_STEEL);
    (void)w0;
}

static void drawItem(Iso& iso, Item it, float x, float y, float z, float ang, float scale = 1.0f) {
    Xf f(x, y, z, ang);
    f.k = scale;
    Color c = ITEMS[it].col;
    switch (it) {
        case I_ORE:
        case I_COAL: {
            float fp[12];
            for (int i = 0; i < 6; i++) {
                float t = i * 2 * PI_F / 6;
                float r = 0.11f * (0.8f + 0.3f * ((i * 7) % 3) / 2.0f);
                fp[i * 2] = std::cos(t) * r;
                fp[i * 2 + 1] = std::sin(t) * r;
            }
            iso.frustum(f, fp, 6, 0, 0.1f, 0.45f, c * 1.3f, TX_PILE);
            break;
        }
        case I_WOOD: iso.cyl(f, {-0.18f, 0, 0.06f}, {0.18f, 0, 0.06f}, 0.06f, 0.06f, 7, c, TX_PLANKS); break;
        case I_RUBBER: iso.boxL(f, -0.1f, 0.1f, -0.1f, 0.1f, 0, 0.09f, c); break;
        case I_STEEL: {
            float fp[8] = {-0.14f, -0.07f, 0.14f, -0.07f, 0.14f, 0.07f, -0.14f, 0.07f};
            iso.frustum(f, fp, 4, 0, 0.08f, 0.75f, c, TX_STEEL);
            break;
        }
        case I_PLATE: iso.boxL(f, -0.16f, 0.16f, -0.13f, 0.13f, 0, 0.035f, c, TX_STEEL); break;
        case I_HULL: {
            float pr[8] = {-0.16f, 0, 0.16f, 0, 0.12f, 0.12f, -0.12f, 0.12f};
            iso.prismY(f, pr, 4, -0.12f, 0.12f, c, TX_STEEL, true);
            break;
        }
        case I_CASTING: iso.dome(f, 0, 0, 0, 0.13f, 0.12f, 0.1f, 8, c, TX_STEEL); break;
        case I_TRACK: iso.boxL(f, -0.15f, 0.15f, -0.08f, 0.08f, 0, 0.05f, Color(0.8f, 0.8f, 0.8f), TX_TRACK); break;
        case I_WHEEL:
            iso.cyl(f, {0, 0, 0}, {0, 0, 0.06f}, 0.12f, 0.12f, 10, Color(0.35f, 0.35f, 0.35f), TX_RUBBER);
            iso.cyl(f, {0, 0, 0.06f}, {0, 0, 0.065f}, 0.08f, 0.08f, 8, c);
            break;
        case I_MECH: iso.cyl(f, {0, 0, 0}, {0, 0, 0.07f}, 0.1f, 0.1f, 8, c, TX_STEEL); iso.cyl(f, {0, 0, 0.07f}, {0, 0, 0.12f}, 0.04f, 0.04f, 6, c * 0.8f); break;
        case I_ENGINE:
            iso.boxL(f, -0.15f, 0.15f, -0.11f, 0.11f, 0, 0.14f, c, TX_STEEL);
            iso.boxL(f, -0.1f, 0.1f, -0.07f, 0.07f, 0.14f, 0.2f, c * 0.7f, TX_STEEL);
            break;
        case I_RBARREL: iso.rod(f, {-0.17f, 0, 0.03f}, {0.17f, 0, 0.03f}, 0.025f, c); break;
        case I_STOCK: iso.rod(f, {-0.14f, 0, 0.03f}, {0.14f, 0, 0.03f}, 0.045f, c); break;
        case I_RIFLE:
        case I_MG:
        case I_ATRIFLE:
            iso.boxL(f, -0.17f, 0.17f, -0.1f, 0.1f, 0, 0.08f, Color(0.55f, 0.45f, 0.3f), TX_PLANKS); // rifle crate
            iso.boxL(f, -0.17f, 0.17f, -0.02f, 0.02f, 0.08f, 0.083f, c);
            break;
        default: { // gun barrels
            int tier = it - I_GUN1 + 1;
            float L = 0.2f + 0.04f * tier;
            iso.cyl(f, {-L, 0, 0.04f}, {L, 0, 0.04f}, 0.03f + 0.004f * tier, 0.022f + 0.003f * tier, 8, c, TX_STEEL);
            break;
        }
    }
}

static void drawBeltItems(Iso& iso, const Building& b) {
    float dx = (float)DX[b.dir], dy = (float)DY[b.dir];
    float ang = std::atan2(dy, dx);
    int left = (b.dir + 3) % 4;
    for (int l = 0; l < 2; l++) {
        float off = l == 0 ? 0.18f : -0.18f; // toward the left side for lane 0
        float ox = DX[left] * off, oy = DY[left] * off;
        for (auto& it : b.lane[l]) {
            float ix = b.x + 0.5f + dx * (it.pos - 0.5f) + ox;
            float iy = b.y + 0.5f + dy * (it.pos - 0.5f) + oy;
            drawItem(iso, it.item, ix, iy, 0.05f, ang, 0.62f);
        }
    }
}

// ------------------------------------------------------------------ trench (a real pit with revetments and sandbags)
static void drawTrench(App& a, Iso& iso, const Building& b) {
    Game& g = a.g;
    float x0 = (float)b.x, y0 = (float)b.y, x1 = x0 + 1, y1 = y0 + 1;
    const float zp = -0.2f;
    auto isTrench = [&](int x, int y) { int i = g.at(x, y); return i >= 0 && g.buildings[i].type == B_TRENCH && g.buildings[i].alive; };
    bool nx0 = isTrench(b.x - 1, b.y), nx1 = isTrench(b.x + 1, b.y), ny0 = isTrench(b.x, b.y - 1), ny1 = isTrench(b.x, b.y + 1);
    // floor with duckboards
    float uv[8] = {x0 * 0.5f, y0 * 0.5f, x1 * 0.5f, y0 * 0.5f, x1 * 0.5f, y1 * 0.5f, x0 * 0.5f, y1 * 0.5f};
    float ix0 = nx0 ? x0 : x0 + 0.12f, ix1 = nx1 ? x1 : x1 - 0.12f, iy0 = ny0 ? y0 : y0 + 0.12f, iy1 = ny1 ? y1 : y1 - 0.12f;
    iso.b.quadT(TX_MUD, a.cam.toScreen(x0, y0, zp), a.cam.toScreen(x1, y0, zp), a.cam.toScreen(x1, y1, zp), a.cam.toScreen(x0, y1, zp), uv,
                Color(0.55f, 0.48f, 0.4f));
    Xf w0(0, 0, 0, 0);
    iso.boxL(w0, ix0 + 0.15f, ix1 - 0.15f, iy0 + 0.15f, iy1 - 0.15f, zp, zp + 0.02f, Color(0.5f, 0.4f, 0.3f), TX_PLANKS);
    // ground rim around the pit (the tile itself is not drawn by drawGround)
    Color gc(0.9f, 0.9f, 0.9f);
    int gtex = localX(g, b.x) < FRONT_X ? TX_YARD : TX_GRASS;
    auto rim = [&](float ax0, float ay0, float ax1, float ay1) {
        if (ax1 <= ax0 || ay1 <= ay0) return;
        float u[8] = {ax0 * 0.25f, ay0 * 0.25f, ax1 * 0.25f, ay0 * 0.25f, ax1 * 0.25f, ay1 * 0.25f, ax0 * 0.25f, ay1 * 0.25f};
        iso.b.quadT(gtex, a.cam.toScreen(ax0, ay0), a.cam.toScreen(ax1, ay0), a.cam.toScreen(ax1, ay1), a.cam.toScreen(ax0, ay1), u, gc);
    };
    rim(x0, y0, x1, iy0);
    rim(x0, iy1, x1, y1);
    rim(x0, iy0, ix0, iy1);
    rim(ix1, iy0, x1, iy1);
    // plank-lined walls of the pit
    Color wall(0.62f, 0.52f, 0.4f);
    auto wallQ = [&](float ax, float ay, float bx, float by) {
        P3 loc[4] = {{ax, ay, zp}, {bx, by, zp}, {bx, by, 0}, {ax, ay, 0}};
        iso.face(loc, 4, wall, TX_PLANKS, loc);
    };
    if (!ny0) wallQ(ix0, iy0, ix1, iy0);
    if (!ny1) wallQ(ix0, iy1, ix1, iy1);
    if (!nx0) wallQ(ix0, iy0, ix0, iy1);
    if (!nx1) wallQ(ix1, iy0, ix1, iy1);
    if (nx0) { wallQ(x0, y0 + 0.0f, x0, iy0); wallQ(x0, iy1, x0, y1); }
    // sandbag parapet facing the enemy (east) and on open ends
    Color sb(0.85f, 0.8f, 0.68f);
    auto bags = [&](float ax, float ay, float bx, float by) {
        float len = std::hypot(bx - ax, by - ay);
        int n = std::max(1, (int)(len / 0.22f));
        float ang = std::atan2(by - ay, bx - ax);
        for (int k = 0; k < 2; k++)
            for (int i = 0; i < n; i++) {
                float t = (i + 0.5f + (k ? 0.5f : 0.0f)) / n;
                if (t > 1) continue;
                float cx = ax + (bx - ax) * t, cy = ay + (by - ay) * t;
                Xf f(cx, cy, k * 0.065f, ang);
                float fp[12] = {-0.11f, -0.05f, -0.07f, -0.075f, 0.07f, -0.075f, 0.11f, -0.05f, 0.07f, 0.075f, -0.07f, 0.075f};
                (void)fp;
                iso.cyl(f, {-0.1f, 0, 0.035f}, {0.1f, 0, 0.035f}, 0.045f, 0.045f, 6, sb, TX_SANDBAG, true);
            }
    };
    if (!nx1) bags(x1 - 0.06f, y0 + 0.04f, x1 - 0.06f, y1 - 0.04f);
    if (!ny0) bags(x0 + 0.06f, y0 + 0.06f, x1 - 0.1f, y0 + 0.06f);
    if (!ny1) bags(x0 + 0.06f, y1 - 0.06f, x1 - 0.1f, y1 - 0.06f);
}

// ------------------------------------------------------------------ buildings
static void gableRoof(Iso& iso, float x0, float y0, float x1, float y1, float z, float rh, bool alongY, Color roof, int roofTex, Color wall, int wallTex) {
    const float o = 0.06f;
    Xf w0(0, 0, 0, 0);
    if (alongY) {
        float cx = (x0 + x1) * 0.5f;
        P3 a[3] = {{x0 - o, y0 - o, z}, {cx, y0 - o, z + rh}, {x1 + o, y0 - o, z}};
        P3 b[3] = {{x0 - o, y1 + o, z}, {cx, y1 + o, z + rh}, {x1 + o, y1 + o, z}};
        iso.loft(w0, a, b, 3, roof, roofTex, false, false);
        P3 g0[3] = {{x0, y0, z}, {cx, y0, z + rh - 0.02f}, {x1, y0, z}}, g1[3] = {{x0, y1, z}, {cx, y1, z + rh - 0.02f}, {x1, y1, z}};
        iso.face(g0, 3, wall, wallTex, g0);
        iso.face(g1, 3, wall, wallTex, g1);
    } else {
        float cy = (y0 + y1) * 0.5f;
        P3 a[3] = {{x0 - o, y0 - o, z}, {x0 - o, cy, z + rh}, {x0 - o, y1 + o, z}};
        P3 b[3] = {{x1 + o, y0 - o, z}, {x1 + o, cy, z + rh}, {x1 + o, y1 + o, z}};
        iso.loft(w0, a, b, 3, roof, roofTex, false, false);
        P3 g0[3] = {{x0, y0, z}, {x0, cy, z + rh - 0.02f}, {x0, y1, z}}, g1[3] = {{x1, y0, z}, {x1, cy, z + rh - 0.02f}, {x1, y1, z}};
        iso.face(g0, 3, wall, wallTex, g0);
        iso.face(g1, 3, wall, wallTex, g1);
    }
}

// ------------------------------------------------------------------ battlefield props and farms
static void drawRuin(Iso& iso, const Ruin& r) {
    Color brick(0.74f, 0.64f, 0.58f), soot(0.35f, 0.32f, 0.3f), plaster(0.85f, 0.82f, 0.74f);
    float x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h, t = 0.12f, H = 1.05f;
    iso.boxT(x0, y0, x1, y1, 0, 0.03f, soot, TX_CONCRETE, Color(0.5f, 0.46f, 0.42f), TX_CONCRETE);
    int sd = r.seed * 31;
    auto wall = [&](float ax, float ay, float bx, float by, int w) {
        float len = std::hypot(bx - ax, by - ay);
        int n = std::max(2, (int)std::round(len / 0.45f));
        bool alongX = std::fabs(bx - ax) > std::fabs(by - ay);
        for (int i = 0; i < n; i++) {
            float u0 = (float)i / n, u1 = (float)(i + 1) / n;
            float hh = hash2(sd + w * 17 + i, 5);
            // a corner stands tallest; the middle of a wall is often blown out
            float edge = std::min(u0, 1 - u1) * 2;
            float hgt = H * std::clamp(1.05f - edge * 0.8f - hh * 0.6f, 0.06f, 1.0f);
            if (hh > 0.85f) hgt = 0.05f;
            float sx0 = ax + (bx - ax) * u0, sy0 = ay + (by - ay) * u0, sx1 = ax + (bx - ax) * u1, sy1 = ay + (by - ay) * u1;
            float qx0 = std::min(sx0, sx1) - (alongX ? 0 : t * 0.5f), qx1 = std::max(sx0, sx1) + (alongX ? 0 : t * 0.5f);
            float qy0 = std::min(sy0, sy1) - (alongX ? t * 0.5f : 0), qy1 = std::max(sy0, sy1) + (alongX ? t * 0.5f : 0);
            iso.boxT(qx0, qy0, qx1, qy1, 0, hgt, hh < 0.3f ? plaster : brick, TX_BRICK, brick * 0.8f, TX_BRICK);
        }
    };
    wall(x0, y0, x1, y0, 0); wall(x1, y0, x1, y1, 1); wall(x1, y1, x0, y1, 2); wall(x0, y1, x0, y0, 3);
    Xf w0(0, 0, 0, 0);
    for (int k = 0; k < 5; k++) { // rubble heaps inside and spilling out
        float px = x0 + (0.15f + 0.7f * hash2(sd + k, 1)) * r.w, py = y0 + (0.15f + 0.7f * hash2(sd + k, 2)) * r.h;
        if (k == 4) { px = (hash2(sd, 3) < 0.5f ? x0 - 0.15f : x1 + 0.15f); py = (y0 + y1) * 0.5f; }
        float rr = 0.25f + 0.2f * hash2(sd + k, 3);
        iso.dome(w0, px, py, 0, rr, rr * 0.85f, rr * 0.55f, 7, brick * 0.85f, TX_BRICK);
    }
    for (int k = 0; k < 3; k++) { // charred roof beams
        float px = x0 + (0.2f + 0.6f * hash2(sd + k, 7)) * r.w;
        float lean = hash2(sd + k, 8);
        iso.rod(w0, {px, y0 + 0.1f, H * (0.4f + 0.5f * lean)}, {px + 0.3f * (lean - 0.5f), y1 - 0.3f, 0.05f}, 0.05f, Color(0.18f, 0.15f, 0.13f));
    }
}

static void drawFoxholeRims(App& a, Iso& iso) {
    Xf w0(0, 0, 0, 0);
    for (auto& f : a.g.foxholes) {
        if (f.depth < 0.05f || !onScreen(a.cam, a.cam.toScreen(f.x, f.y), 40 * a.cam.zoom + 10)) continue;
        Color dirt(0.78f, 0.68f, 0.55f);
        for (int k = 0; k < 7; k++) { // spoil heaped round the hole, most of it towards the enemy
            float an = k * 2 * PI_F / 7 + f.x;
            float r = 0.25f + (std::cos(an) > 0.3f ? 0.03f : 0.0f);
            float h = (0.02f + 0.04f * f.depth) * (std::cos(an) > 0.3f ? 1.5f : 1.0f);
            iso.dome(w0, f.x + std::cos(an) * r, f.y + std::sin(an) * r, -0.01f, 0.15f, 0.12f, h, 6, dirt, TX_YARD);
        }
    }
}

static void drawBattlefield(App& a, Iso& iso) {
    Game& g = a.g;
    Xf w0(0, 0, 0, 0);
    drawFoxholeRims(a, iso);
    float m = 200 * a.cam.zoom + 60;
    for (auto& r : g.ruins)
        if (onScreen(a.cam, a.cam.toScreen(r.x + r.w * 0.5f, r.y + r.h * 0.5f), m)) drawRuin(iso, r);
    // barbed wire: stakes with strands strung between them, cut where marked
    Color stake(0.3f, 0.24f, 0.18f), wire(0.22f, 0.21f, 0.2f);
    for (size_t i = 0; i < g.wire.size(); i++) {
        const WirePost& p = g.wire[i];
        if (!onScreen(a.cam, a.cam.toScreen(p.x, p.y), 60 * a.cam.zoom + 20)) continue;
        if (p.gap) continue;
        float lean = (hash2((int)(p.y * 7), 3) - 0.5f) * 0.08f;
        iso.cyl(w0, {p.x, p.y, 0}, {p.x + lean, p.y, 0.3f}, 0.02f, 0.018f, 4, stake, TX_PLANKS, false);
        if (i + 1 < g.wire.size() && !g.wire[i + 1].gap) {
            const WirePost& q = g.wire[i + 1];
            for (int k = 0; k < 3; k++) {
                float z = 0.08f + 0.09f * k;
                iso.line3(p.x + lean * z / 0.3f, p.y, z, q.x, q.y, z - 0.02f, 0.025f, wire);
            }
            iso.line3(p.x, p.y, 0.27f, q.x, q.y, 0.04f, 0.02f, wire);
            iso.line3(p.x, p.y, 0.04f, q.x, q.y, 0.27f, 0.02f, wire);
        }
    }
    // Czech hedgehogs: three crossed steel girders
    Color steel(0.36f, 0.35f, 0.34f);
    for (auto& h : g.hedgehogs) {
        if (!onScreen(a.cam, a.cam.toScreen(h.x, h.y), 60 * a.cam.zoom + 20)) continue;
        Xf f(h.x, h.y, 0.2f, h.ang);
        const float L = 0.32f;
        P3 ax[3] = {{L, 0, 0.12f}, {-0.06f, L, 0.12f}, {-0.06f, -0.2f, -L}};
        for (auto& v : ax) iso.rod(f, v * -1.0f + P3{0, 0, 0.0f}, v, 0.04f, steel);
    }
    // telegraph line along the road, some poles knocked down on the battlefield
    float xEnd = g.versus ? MAP_W - FRONT_X - 1.0f : (a.cam.persp ? MAP_W + 60.0f : (float)MAP_W);
    Color pole(0.38f, 0.3f, 0.22f);
    float px = -1e9f, py = 0, pz = 0;
    for (float x = FRONT_X + 1.0f; x < xEnd; x += 5.0f) {
        float y = g.roadY(x) + 1.7f;
        bool down = x < MAP_W && hash2((int)x, 21) < 0.3f;
        V2 sp = a.cam.toScreen(x, y, 0.5f);
        bool vis = onScreen(a.cam, sp, 100 * a.cam.zoom + 40);
        if (down) {
            if (vis) iso.cyl(w0, {x, y, 0.04f}, {x + 0.7f, y + 0.85f, 0.06f}, 0.03f, 0.025f, 5, pole, TX_PLANKS);
            px = -1e9f;
            continue;
        }
        float top = 1.15f;
        if (vis) {
            iso.cyl(w0, {x, y, 0}, {x, y, top}, 0.035f, 0.028f, 5, pole, TX_PLANKS);
            iso.rod(w0, {x, y - 0.22f, top - 0.1f}, {x, y + 0.22f, top - 0.1f}, 0.03f, pole);
        }
        if (px > -1e8f && (vis || onScreen(a.cam, a.cam.toScreen(px, py, 0.5f), 100 * a.cam.zoom + 40)))
            for (int k = -1; k <= 1; k += 2) { // two wires sagging between the poles
                float mx = (px + x) * 0.5f, my = (py + y) * 0.5f + k * 0.18f;
                iso.line3(px, py + k * 0.18f, pz, mx, my, top - 0.22f, 0.012f, Color(0.15f, 0.15f, 0.15f));
                iso.line3(mx, my, top - 0.22f, x, y + k * 0.18f, top - 0.1f, 0.012f, Color(0.15f, 0.15f, 0.15f));
            }
        px = x; py = y; pz = top - 0.1f;
    }
}

static void drawFarms(App& a, Iso& iso) {
    if (!a.cam.persp || !a.scenery) return;
    Xf w0(0, 0, 0, 0);
    float m = 200 * a.cam.zoom + 60;
    for (int fy = -4; fy <= (MAP_H + 64) / CS_FIELD; fy++)
        for (int fx = -4; fx <= (MAP_W + 64) / CS_FIELD; fx++) {
            float cx = fx * CS_FIELD + 8.0f, cy = fy * CS_FIELD + 8.0f;
            float out = outsideMap(cx, cy);
            if (out < 7 || out > 60) continue;
            int t = fieldType(cx, cy);
            if (t == 4 || (cx > -6 && cx < 8)) continue;
            if (a.g.versus && cx > MAP_W - 8 && cx < MAP_W + 6) continue;
            if (nearRoad(a, cx, cy, 6)) continue;
            float h = hash2(fx * 5 + 1, fy * 3 + 2);
            if (t == 1) { // haystacks dotted over a wheat field
                for (int k = 0; k < 6; k++) {
                    float hx = fx * CS_FIELD + 2 + 12 * hash2(fx + k, fy * 7), hy = fy * CS_FIELD + 2 + 12 * hash2(fx * 7, fy + k);
                    if (!onScreen(a.cam, a.cam.toScreen(hx, hy), 40 * a.cam.zoom + 20)) continue;
                    iso.cyl(w0, {hx, hy, 0}, {hx, hy, 0.25f}, 0.3f, 0.28f, 8, Color(0.95f, 0.82f, 0.5f), TX_CANVAS, false);
                    iso.dome(w0, hx, hy, 0.25f, 0.28f, 0.28f, 0.3f, 8, Color(0.95f, 0.82f, 0.5f), TX_CANVAS);
                }
                continue;
            }
            if (h > 0.45f) continue;
            if (!onScreen(a.cam, a.cam.toScreen(cx, cy), m)) continue;
            // farmhouse, barn and a fenced yard
            float hx0 = cx - 1.6f, hy0 = cy - 1.0f;
            Color wallc = h < 0.2f ? Color(0.92f, 0.88f, 0.78f) : Color(0.86f, 0.74f, 0.64f);
            iso.boxT(hx0, hy0, hx0 + 2.0f, hy0 + 1.3f, 0, 0.6f, wallc, h < 0.2f ? TX_CONCRETE : TX_BRICKWIN, wallc, TX_CONCRETE);
            gableRoof(iso, hx0, hy0, hx0 + 2.0f, hy0 + 1.3f, 0.6f, 0.45f, false, Color(0.75f, 0.45f, 0.35f), TX_TILES, wallc, TX_CONCRETE);
            iso.boxT(hx0 + 1.5f, hy0 + 0.2f, hx0 + 1.7f, hy0 + 0.4f, 0.6f, 1.15f, Color(0.7f, 0.5f, 0.42f), TX_BRICK, Color(0.3f, 0.3f, 0.3f), TX_WHITE);
            float bx0 = cx + 0.8f, by0 = cy - 0.4f;
            Color barn(0.62f, 0.46f, 0.34f);
            iso.boxT(bx0, by0, bx0 + 1.6f, by0 + 2.4f, 0, 0.7f, barn, TX_PLANKS, barn, TX_PLANKS);
            gableRoof(iso, bx0, by0, bx0 + 1.6f, by0 + 2.4f, 0.7f, 0.55f, true, Color(0.55f, 0.55f, 0.55f), TX_CORRUGATED, barn, TX_PLANKS);
            Color fence(0.55f, 0.45f, 0.33f);
            float fx0 = cx - 2.6f, fy0 = cy - 2.2f, fx1 = cx + 3.4f, fy1 = cy + 2.8f;
            auto rail = [&](float ax, float ay, float bx, float by) {
                float len = std::hypot(bx - ax, by - ay);
                int n = (int)(len / 0.8f);
                for (int i = 0; i <= n; i++) {
                    float u = (float)i / n, x = ax + (bx - ax) * u, y = ay + (by - ay) * u;
                    iso.cyl(w0, {x, y, 0}, {x, y, 0.22f}, 0.02f, 0.02f, 4, fence, TX_PLANKS, false);
                }
                iso.rod(w0, {ax, ay, 0.18f}, {bx, by, 0.18f}, 0.018f, fence);
                iso.rod(w0, {ax, ay, 0.1f}, {bx, by, 0.1f}, 0.018f, fence);
            };
            rail(fx0, fy0, fx1, fy0); rail(fx1, fy0, fx1, fy1); rail(fx0, fy1, fx0 + 2.4f, fy1); rail(fx0, fy0, fx0, fy1);
            drawLeafTree(iso, fx, fy, fx0 + 0.4f, fy1 - 0.5f, h + 0.4f, Color(0.95f, 1, 0.85f));
        }
}

// factory hall roof of saw-teeth, glazing facing +y
static void sawtoothRoof(Iso& iso, float x0, float y0, float x1, float y1, float z, int teeth, Color roof) {
    Xf w0(0, 0, 0, 0);
    float d = (y1 - y0) / teeth, rh = std::min(0.32f, d * 0.6f);
    for (int i = 0; i < teeth; i++) {
        float ya = y0 + i * d, yb = ya + d;
        P3 a[3] = {{x0, ya, z}, {x0, yb, z + rh}, {x0, yb, z}};
        P3 b[3] = {{x1, ya, z}, {x1, yb, z + rh}, {x1, yb, z}};
        iso.loft(w0, a, b, 3, roof, TX_ROOF, true, true);
        P3 gl[4] = {{x0 + 0.04f, yb + 0.003f, z + 0.02f}, {x1 - 0.04f, yb + 0.003f, z + 0.02f}, {x1 - 0.04f, yb + 0.003f, z + rh - 0.02f}, {x0 + 0.04f, yb + 0.003f, z + rh - 0.02f}};
        P3 lc[4] = {{gl[0].x * 2, 0, gl[0].z * 2}, {gl[1].x * 2, 0, gl[1].z * 2}, {gl[2].x * 2, 0, gl[2].z * 2}, {gl[3].x * 2, 0, gl[3].z * 2}};
        iso.face(gl, 4, Color(0.75f, 0.8f, 0.85f), TX_GLASS, lc);
    }
}

static void chimney(Iso& iso, float x, float y, float z0, float z1, float r, Color c) {
    Xf w0(0, 0, 0, 0);
    iso.cyl(w0, {x, y, z0}, {x, y, z1}, r * 1.15f, r, 10, c, TX_BRICK, true);
    iso.cyl(w0, {x, y, z1 - 0.08f}, {x, y, z1}, r * 1.12f, r * 1.12f, 10, c * 0.7f, TX_BRICK, true);
}

// b.status is the English text (game.cpp), whatever the language
static void statusLight(Iso& iso, float x, float y, float z, const Building& b) {
    Color c(0.3f, 0.9f, 0.3f);
    if (!b.working) c = b.status.find("No") == 0 || b.status.find("Calibre") == 0 || b.status.find("Design") == 0
                            ? Color(0.95f, 0.25f, 0.2f)
                            : Color(0.95f, 0.8f, 0.2f);
    Xf w0(0, 0, 0, 0);
    iso.cyl(w0, {x, y, z}, {x, y, z + 0.18f}, 0.015f, 0.015f, 4, Color(0.2f, 0.2f, 0.2f));
    iso.dome(w0, x, y, z + 0.18f, 0.06f, 0.06f, 0.07f, 8, c);
}

struct Glow { float x, y, z, size; Color c; };
static std::vector<Glow> g_glows;

static void drawBuildingModel(App& a, Iso& iso, int idx);
// versus: side 1's machines, platforms and headquarters are side 0's turned round (facing their railway and the front)
static void drawBuilding(App& a, Iso& iso, int idx) {
    const Building& b = a.g.buildings[idx];
    iso.turn = a.g.versus && b.owner == 1 && b.type != B_BELT && b.type != B_INSERTER && b.type != B_TRENCH;
    iso.turnX = b.x + b.w * 0.5f;
    iso.turnY = b.y + b.h * 0.5f;
    drawBuildingModel(a, iso, idx);
    iso.turn = false;
}

static void drawBuildingModel(App& a, Iso& iso, int idx) {
    Game& g = a.g;
    const Building& b = g.buildings[idx];
    const BuildingDef& d = BDEFS[b.type];
    float x0 = b.x + 0.08f, y0 = b.y + 0.08f, x1 = b.x + b.w - 0.08f, y1 = b.y + b.h - 0.08f;
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    float h = d.height;
    float t = g.time;
    float dmg = b.hp < d.hp * 0.999f ? 0.55f + 0.45f * b.hp / d.hp : 1.0f;
    Color W = Color(1, 1, 1) * dmg;      // wall tint (texture carries the colour)
    Color R = Color(0.95f, 0.95f, 0.95f) * dmg;
    Color tintC = d.col * dmg;           // building's own colour, for painted steel
    Xf w0(0, 0, 0, 0);
    switch (b.type) {
        case B_INSERTER: {
            float bx = b.x + 0.5f, by = b.y + 0.5f;
            float dx = (float)DX[b.dir], dy = (float)DY[b.dir];
            iso.cyl(w0, {bx, by, 0}, {bx, by, 0.1f}, 0.2f, 0.18f, 10, Color(0.3f, 0.3f, 0.32f), TX_STEEL);
            iso.cyl(w0, {bx, by, 0.1f}, {bx, by, 0.36f}, 0.06f, 0.05f, 8, tintC, TX_STEEL);
            // the arm swings in a half circle from the source (behind) to the target (in front)
            float phi = b.armT * PI_F;
            float hx = bx + (-dx * std::cos(phi) - dy * std::sin(phi)) * 0.52f;
            float hy = by + (-dy * std::cos(phi) + dx * std::sin(phi)) * 0.52f;
            P3 sh{bx, by, 0.38f}, el{(bx + hx) * 0.5f, (by + hy) * 0.5f, 0.55f}, hd{hx, hy, 0.26f};
            iso.cyl(w0, sh, el, 0.035f, 0.03f, 6, tintC, TX_STEEL, true);
            iso.cyl(w0, el, hd, 0.03f, 0.025f, 6, tintC, TX_STEEL, true);
            iso.cyl(w0, {hd.x, hd.y, hd.z - 0.06f}, {hd.x, hd.y, hd.z}, 0.05f, 0.04f, 6, Color(0.25f, 0.25f, 0.25f));
            if (b.held != I_NONE) drawItem(iso, b.held, hd.x, hd.y, hd.z - 0.14f, std::atan2(dy, dx));
            // direction arrow painted on the base
            P3 ar[3] = {{bx + dx * 0.19f, by + dy * 0.19f, 0.102f}, {bx - dy * 0.08f, by + dx * 0.08f, 0.102f}, {bx + dy * 0.08f, by - dx * 0.08f, 0.102f}};
            iso.face(ar, 3, Color(0.95f, 0.85f, 0.25f));
            return;
        }
        case B_PLATFORM: {
            iso.boxT(b.x + 0.02f, b.y + 0.02f, b.x + b.w - 0.02f, b.y + b.h - 0.02f, 0, 0.3f, Color(0.9f, 0.9f, 0.88f), TX_CONCRETE, Color(0.9f, 0.88f, 0.85f), TX_PLANKS);
            // loading canopy on posts
            for (int i = 0; i < 2; i++)
                for (int k = 0; k < 2; k++) {
                    float px = b.x + 0.25f + i * 1.4f, py = b.y + 0.2f + k * 1.6f;
                    iso.cyl(w0, {px, py, 0.3f}, {px, py, 1.15f}, 0.035f, 0.035f, 6, Color(0.3f, 0.3f, 0.3f), TX_STEEL);
                }
            iso.boxT(b.x + 0.1f, b.y + 0.05f, b.x + b.w - 0.1f, b.y + b.h - 0.05f, 1.15f, 1.2f, Color(0.6f, 0.6f, 0.6f), TX_CORRUGATED, Color(0.75f, 0.75f, 0.75f), TX_CORRUGATED);
            Item it = b.filter;
            Color fc = it != I_NONE ? ITEMS[it].col : Color(0.4f, 0.4f, 0.4f);
            // cargo sign
            iso.boxL(w0, b.x + 0.9f, b.x + 1.1f, b.y + b.h - 0.05f, b.y + b.h - 0.02f, 0.8f, 1.05f, fc);
            int n = b.out[b.filter];
            if (n > 0 && it != I_NONE) {
                float fill = std::min(1.0f, n / (float)PLATFORM_CAP);
                if (it == I_ORE || it == I_COAL || it == I_WOOD) {
                    float fp[16];
                    float r = 0.35f + 0.35f * fill;
                    for (int i = 0; i < 8; i++) {
                        float tt = (i + 0.5f) * 2 * PI_F / 8;
                        fp[i * 2] = b.x + 1.15f + std::cos(tt) * r;
                        fp[i * 2 + 1] = b.y + 1.0f + std::sin(tt) * r;
                    }
                    iso.frustum(w0, fp, 8, 0.3f, 0.35f + 0.55f * fill, 0.35f, fc * 1.3f, it == I_WOOD ? TX_PLANKS : TX_PILE);
                } else {
                    int crates = 1 + (int)(fill * 5.99f);
                    for (int i = 0; i < crates; i++) {
                        float px = b.x + 0.7f + (i % 3) * 0.32f, py = b.y + 0.55f + (i / 3) * 0.5f;
                        iso.boxL(w0, px, px + 0.28f, py, py + 0.4f, 0.3f, 0.55f, Color(0.75f, 0.62f, 0.45f), TX_PLANKS);
                    }
                }
            }
            return;
        }
        case B_HQ: {
            iso.boxT(b.x + 0.02f, b.y + 0.02f, b.x + b.w - 0.02f, b.y + b.h - 0.02f, 0, 0.05f, Color(0.85f, 0.85f, 0.85f), TX_CONCRETE, Color(0.8f, 0.8f, 0.8f), TX_CONCRETE);
            float wz = 1.15f;
            iso.boxT(x0 + 0.1f, y0 + 0.1f, x1 - 0.1f, y1 - 0.1f, 0.05f, wz, W, TX_BRICKWIN, W, -1);
            // hip roof of clay tiles
            P3 ra[4] = {{x0, y0, wz}, {x1, y0, wz}, {x1, y1, wz}, {x0, y1, wz}};
            P3 rb[4] = {{x0 + 0.9f, cy, wz + 0.7f}, {x1 - 0.9f, cy, wz + 0.7f}, {x1 - 0.9f, cy, wz + 0.7f}, {x0 + 0.9f, cy, wz + 0.7f}};
            iso.loft(w0, ra, rb, 4, R * Color(1, 0.92f, 0.88f).r, TX_TILES, true, false);
            chimney(iso, x0 + 0.7f, y0 + 0.6f, wz, wz + 0.75f, 0.09f, W);
            chimney(iso, x1 - 0.7f, y1 - 0.6f, wz, wz + 0.75f, 0.09f, W);
            // entrance porch facing the front
            iso.boxT(x1 - 0.1f, cy - 0.35f, x1 + 0.2f, cy + 0.35f, 0.05f, 0.65f, W, TX_BRICK, Color(0.6f, 0.6f, 0.6f), TX_ROOF);
            iso.boxL(w0, x1 + 0.2f, x1 + 0.205f, cy - 0.15f, cy + 0.15f, 0.06f, 0.5f, Color(0.3f, 0.2f, 0.14f), TX_PLANKS);
            // sandbags around the corners and the flag
            float fx = x0 + 0.35f, fy = y1 - 0.35f, fz = 0.05f;
            iso.cyl(w0, {fx, fy, fz}, {fx, fy, fz + 2.6f}, 0.025f, 0.02f, 6, Color(0.25f, 0.25f, 0.25f), TX_STEEL);
            float wave = std::sin(t * 3) * 0.06f, wave2 = std::sin(t * 3 + 1.3f) * 0.08f;
            float top = fz + 2.55f, bot = fz + 2.05f;
            P3 f0{fx, fy, top}, f1{fx + 0.4f, fy - 0.05f + wave, top - 0.02f}, f2{fx + 0.8f, fy - 0.1f + wave2, top - 0.05f};
            P3 f3{fx + 0.8f, fy - 0.1f + wave2, bot - 0.05f}, f4{fx + 0.4f, fy - 0.05f + wave, bot - 0.02f}, f5{fx, fy, bot};
            Faction bf = g.sd[b.owner].faction;
            Color fc = bf == F_USSR ? Color(0.8f, 0.1f, 0.1f) : Color(0.75f, 0.12f, 0.1f);
            P3 q1[4] = {f0, f1, f4, f5}, q2[4] = {f1, f2, f3, f4};
            iso.face(q1, 4, fc);
            iso.face(q2, 4, fc);
            P3 c0 = (f1 + f4) * 0.5f;
            if (bf == F_GERMANY) { // white disc with an iron cross (period war ensign, simplified)
                Color wh(0.93f, 0.93f, 0.9f), bl(0.08f, 0.08f, 0.08f);
                P3 d1[4] = {c0 + P3{-0.13f, 0.005f, -0.13f}, c0 + P3{0.13f, -0.005f, -0.13f}, c0 + P3{0.13f, -0.005f, 0.13f}, c0 + P3{-0.13f, 0.005f, 0.13f}};
                for (auto& p : d1) p.y += 0.01f;
                iso.face(d1, 4, wh);
                P3 h1[4] = {c0 + P3{-0.1f, 0.02f, -0.025f}, c0 + P3{0.1f, 0.02f, -0.025f}, c0 + P3{0.1f, 0.02f, 0.025f}, c0 + P3{-0.1f, 0.02f, 0.025f}};
                P3 v1[4] = {c0 + P3{-0.025f, 0.02f, -0.1f}, c0 + P3{0.025f, 0.02f, -0.1f}, c0 + P3{0.025f, 0.02f, 0.1f}, c0 + P3{-0.025f, 0.02f, 0.1f}};
                iso.face(h1, 4, bl);
                iso.face(v1, 4, bl);
            } else { // yellow star
                Color ye(0.95f, 0.8f, 0.2f);
                P3 cc = f0 * 0.7f + f5 * 0.3f;
                cc = cc + P3{0.12f, 0.0f, -0.05f};
                P3 st[10];
                for (int i = 0; i < 10; i++) {
                    float an = PI_F * 0.5f + i * PI_F / 5;
                    float r = i % 2 ? 0.035f : 0.08f;
                    st[i] = cc + P3{std::cos(an) * r, 0.012f, std::sin(an) * r};
                }
                for (int i = 0; i < 10; i += 2) {
                    P3 tri[3] = {cc + P3{0, 0.012f, 0}, st[(i + 9) % 10], st[i]};
                    P3 tri2[3] = {cc + P3{0, 0.012f, 0}, st[i], st[i + 1]};
                    iso.face(tri, 3, ye);
                    iso.face(tri2, 3, ye);
                }
            }
            return;
        }
        default: break;
    }
    // concrete plinth under every factory building
    iso.boxT(b.x + 0.03f, b.y + 0.03f, b.x + b.w - 0.03f, b.y + b.h - 0.03f, 0, 0.05f, Color(0.85f, 0.85f, 0.85f), TX_CONCRETE, Color(0.8f, 0.8f, 0.8f), TX_CONCRETE);
    float zb = 0.05f;
    switch (b.type) {
        case B_FURNACE: {
            iso.boxT(x0, y0, x1, y1, zb, 0.7f, W, TX_BRICK, W * 0.8f, TX_CONCRETE);
            // the blast furnace shaft, its hot-blast stoves and the tall stack
            iso.cyl(w0, {cx + 0.15f, cy + 0.15f, 0.7f}, {cx + 0.15f, cy + 0.15f, 1.5f}, 0.42f, 0.3f, 14, Color(0.55f, 0.42f, 0.36f) * dmg, TX_STEEL, true);
            iso.cyl(w0, {cx + 0.15f, cy + 0.15f, 1.5f}, {cx + 0.15f, cy + 0.15f, 1.85f}, 0.22f, 0.15f, 10, Color(0.35f, 0.3f, 0.28f) * dmg, TX_STEEL, true);
            for (int i = 0; i < 2; i++) {
                float sx = x1 - 0.25f, sy = y0 + 0.3f + i * 0.5f;
                iso.cyl(w0, {sx, sy, 0.7f}, {sx, sy, 1.35f}, 0.17f, 0.17f, 10, Color(0.6f, 0.55f, 0.5f) * dmg, TX_STEEL, false);
                iso.dome(w0, sx, sy, 1.35f, 0.17f, 0.17f, 0.15f, 10, Color(0.6f, 0.55f, 0.5f) * dmg, TX_STEEL);
            }
            chimney(iso, b.x + 0.5f, b.y + 0.5f, 0.7f, h + 1.4f, 0.16f, W);
            if (b.working) {
                float fl = 0.8f + 0.2f * std::sin(t * 9);
                P3 m[4] = {{x1 + 0.003f, cy - 0.25f, zb + 0.05f}, {x1 + 0.003f, cy + 0.25f, zb + 0.05f}, {x1 + 0.003f, cy + 0.25f, zb + 0.35f}, {x1 + 0.003f, cy - 0.25f, zb + 0.35f}};
                iso.face(m, 4, Color(1.0f, 0.55f * fl, 0.12f));
                { P3 q = iso.tp({x1 + 0.1f, cy, zb + 0.2f}); g_glows.push_back({q.x, q.y, q.z, 0.45f, Color(1, 0.55f, 0.15f, 0.45f * fl)}); }
            }
            break;
        }
        case B_FOUNDRY: {
            iso.boxT(x0, y0, x1, y1, zb, h, W, TX_BRICKWIN, W, -1);
            gableRoof(iso, x0, y0, x1, y1, h, 0.55f, false, R, TX_ROOF, W, TX_BRICK);
            // roof lantern for ventilation
            iso.boxT(x0 + 0.4f, cy - 0.2f, x1 - 0.4f, cy + 0.2f, h + 0.4f, h + 0.62f, Color(0.7f, 0.7f, 0.7f), TX_CORRUGATED, R, TX_ROOF);
            chimney(iso, b.x + 2.4f, b.y + 0.6f, h, h + 1.1f, 0.14f, W);
            if (b.working) {
                float fl = 0.8f + 0.2f * std::sin(t * 7 + 1);
                P3 m[4] = {{cx - 0.3f, y1 + 0.003f, zb + 0.05f}, {cx + 0.3f, y1 + 0.003f, zb + 0.05f}, {cx + 0.3f, y1 + 0.003f, zb + 0.55f}, {cx - 0.3f, y1 + 0.003f, zb + 0.55f}};
                iso.face(m, 4, Color(1.0f, 0.5f * fl, 0.08f));
                { P3 q = iso.tp({cx, y1 + 0.1f, zb + 0.3f}); g_glows.push_back({q.x, q.y, q.z, 0.6f, Color(1, 0.5f, 0.1f, 0.4f * fl)}); }
            }
            break;
        }
        case B_ROLLING: {
            iso.boxT(x0, y0, x1, y1, zb, h * 0.85f, Color(0.75f, 0.8f, 0.85f) * dmg, TX_CORRUGATED, W, -1);
            gableRoof(iso, x0, y0, x1, y1, h * 0.85f, 0.35f, true, R, TX_ROOF, Color(0.75f, 0.8f, 0.85f) * dmg, TX_CORRUGATED);
            // roll stand poking out at the front
            float spin = b.working ? t * 4 : 0;
            (void)spin;
            iso.boxL(w0, x1 - 0.05f, x1 + 0.18f, cy - 0.32f, cy - 0.24f, zb, 0.5f, tintC, TX_STEEL);
            iso.boxL(w0, x1 - 0.05f, x1 + 0.18f, cy + 0.24f, cy + 0.32f, zb, 0.5f, tintC, TX_STEEL);
            iso.cyl(w0, {x1 + 0.06f, cy - 0.24f, 0.22f}, {x1 + 0.06f, cy + 0.24f, 0.22f}, 0.08f, 0.08f, 10, Color(0.7f, 0.72f, 0.75f), TX_STEEL);
            iso.cyl(w0, {x1 + 0.06f, cy - 0.24f, 0.39f}, {x1 + 0.06f, cy + 0.24f, 0.39f}, 0.08f, 0.08f, 10, Color(0.7f, 0.72f, 0.75f), TX_STEEL);
            break;
        }
        case B_PRESS: {
            iso.boxT(x0, y0, x1, y1, zb, h * 0.8f, Color(0.72f, 0.78f, 0.9f) * dmg, TX_CORRUGATED, Color(0.7f, 0.7f, 0.7f) * dmg, TX_ROOF);
            // press frame on the roof with a moving ram
            float ram = b.working ? 0.12f * (0.5f + 0.5f * std::sin(t * 5)) : 0.1f;
            iso.boxL(w0, cx - 0.4f, cx - 0.28f, cy - 0.3f, cy + 0.3f, h * 0.8f, h + 0.7f, tintC, TX_STEEL);
            iso.boxL(w0, cx + 0.28f, cx + 0.4f, cy - 0.3f, cy + 0.3f, h * 0.8f, h + 0.7f, tintC, TX_STEEL);
            iso.boxL(w0, cx - 0.45f, cx + 0.45f, cy - 0.32f, cy + 0.32f, h + 0.7f, h + 0.85f, tintC, TX_STEEL);
            iso.boxL(w0, cx - 0.25f, cx + 0.25f, cy - 0.22f, cy + 0.22f, h + 0.25f + ram, h + 0.7f, Color(0.4f, 0.4f, 0.42f), TX_STEEL);
            break;
        }
        case B_WOODSHOP: {
            iso.boxT(x0, y0, x1, y1, zb, h * 0.8f, Color(0.95f, 0.85f, 0.72f) * dmg, TX_PLANKS, W, -1);
            gableRoof(iso, x0, y0, x1, y1, h * 0.8f, 0.4f, false, R, TX_ROOF, Color(0.95f, 0.85f, 0.72f) * dmg, TX_PLANKS);
            for (int r = 0; r < 2; r++)
                for (int i = 0; i < 3 - r; i++) {
                    float lx = x0 + 0.25f + i * 0.17f + r * 0.085f, lz = zb + 0.08f + r * 0.14f;
                    iso.cyl(w0, {lx, y1 + 0.04f, lz}, {lx, y1 + 0.04f + 0.0f, lz}, 0.08f, 0.08f, 6, Color(0.6f, 0.42f, 0.25f));
                    iso.cyl(w0, {lx, y0 + 0.2f, lz}, {lx, y1 - 0.4f, lz}, 0.08f, 0.08f, 7, Color(0.62f, 0.45f, 0.27f), TX_PLANKS);
                }
            break;
        }
        case B_MACHINESHOP:
        case B_SMALLARMS:
        case B_WHEELSHOP:
        case B_ENGINEWORKS:
        case B_GUNWORKS:
        case B_ASSEMBLY: {
            float wallH = h * 0.85f;
            iso.boxT(x0, y0, x1, y1, zb, wallH, W, TX_BRICKWIN, W, -1);
            iso.diamondT(TX_ROOF, x0, y0, x1, y1, wallH, R * 0.9f, 0.5f);
            sawtoothRoof(iso, x0, y0, x1, y1, wallH, std::max(2, (int)std::round((y1 - y0) / 0.6f)), R);
            // a coloured band so the lines can be told apart
            iso.boxL(w0, x0 - 0.005f, x1 + 0.005f, y0 - 0.005f, y1 + 0.005f, wallH - 0.08f, wallH, tintC, TX_STEEL);
            if (b.type == B_ENGINEWORKS) chimney(iso, b.x + 0.6f, b.y + 0.6f, wallH, h + 1.05f, 0.11f, W);
            if (b.type == B_ASSEMBLY) { // big doors facing the front
                iso.boxL(w0, x1, x1 + 0.02f, cy - 0.75f, cy + 0.75f, zb, 1.2f, Color(0.45f, 0.45f, 0.42f), TX_CORRUGATED);
                iso.boxL(w0, x1 - 0.02f, x1 + 0.06f, cy - 0.85f, cy + 0.85f, 1.2f, 1.32f, Color(0.3f, 0.3f, 0.3f), TX_STEEL);
            }
            if (b.type == B_WHEELSHOP)
                for (int i = 0; i < 3; i++) {
                    float wz = zb + 0.05f + i * 0.07f;
                    iso.cyl(w0, {x1 + 0.2f, cy, wz}, {x1 + 0.2f, cy, wz + 0.06f}, 0.15f, 0.15f, 10, Color(0.3f, 0.3f, 0.3f), TX_RUBBER);
                }
            if (b.type == B_GUNWORKS)
                for (int i = 0; i < 3; i++) {
                    float by = y0 + 0.3f + i * 0.2f;
                    iso.cyl(w0, {x1 + 0.08f, by, zb + 0.08f}, {x1 + 0.08f, by + 0.0f, zb + 0.08f}, 0.03f, 0.03f, 6, Color(0.3f, 0.3f, 0.3f));
                    iso.cyl(w0, {x0 + 0.2f, y1 + 0.12f + i * 0.0f, zb + 0.06f + i * 0.07f}, {x1 - 0.2f, y1 + 0.12f, zb + 0.06f + i * 0.07f}, 0.035f, 0.03f, 8,
                            Color(0.45f, 0.47f, 0.45f), TX_STEEL);
                }
            break;
        }
        default:
            iso.boxT(x0, y0, x1, y1, zb, h, tintC, TX_CORRUGATED, R, TX_ROOF);
            break;
    }
    if (isMachine(b.type)) {
        float lz = b.type == B_FURNACE ? 0.7f : (b.type == B_PRESS ? h * 0.8f : h);
        if (b.type == B_FOUNDRY) lz = h;
        statusLight(iso, x1 - 0.2f, y1 - 0.2f, lz, b);
    }
}

// ------------------------------------------------------------------ units
static bool inTrench(Game& g, float x, float y) {
    int bi = g.at((int)std::floor(x), (int)std::floor(y));
    return bi >= 0 && g.buildings[bi].type == B_TRENCH;
}

static float recoilOf(const Game& g, const Unit& u) {
    if (u.w1 < W_GUN1) return 0;
    float dt = g.time - u.lastFired;
    return dt >= 0 && dt < 0.45f ? 1.0f - dt / 0.45f : 0.0f;
}

static void drawUnit(App& a, Iso& iso, const Unit& u) {
    Game& g = a.g;
    Faction f = g.sd[u.team].faction;
    float hit = u.flash > 0 ? std::min(1.0f, u.flash / 0.15f) : 0.0f;
    if (u.kind == UK_INF) {
        bool engaged = !u.moving && (u.target >= 0 || g.time - u.lastFired < 2.0f);
        for (int i = 0; i < (int)u.troops.size(); i++) {
            const Soldier& m = u.troops[i];
            if (!onScreen(a.cam, a.cam.toScreen(m.x, m.y), 60 * a.cam.zoom + 20)) continue;
            bool inTr = inTrench(g, m.x, m.y);
            float z = inTr ? -0.2f : 0.0f;
            bool atSpot = m.fixed && std::hypot(m.x - m.fx, m.y - m.fy) < 0.2f;
            if (atSpot && m.hole) { z = -0.12f * u.dig; inTr = u.dig > 0.6f; } // standing in his foxhole
            int weapon = W_RIFLE, pose;
            bool special = i == 0 && (u.w1 == W_MG || u.w1 == W_ATRIFLE);
            if (special) weapon = u.w1;
            if (u.designed) {
                weapon = m.weapon ? m.weapon : (int)W_RIFLE;
                special = weapon == W_MG || weapon == W_ATRIFLE;
            }
            int po = g.manPosture(u, i); // the same as the simulation reckons with (HE bursts, small-arms fire)
            if (m.moving) pose = po == PO_PRONE ? SP_CRAWL : (po == PO_CROUCH ? SP_CROUCHWALK : (u.running ? SP_RUN : SP_WALK));
            else if (u.order == ORD_DIG && atSpot && m.hole && u.dig < 1) pose = SP_DIG;
            else if (po == PO_DUG) pose = engaged || special ? SP_AIM : (inTr ? SP_STAND : SP_KNEEL);
            else if (po == PO_PRONE) pose = SP_PRONE;
            else if (po == PO_CROUCH) pose = engaged || (u.order == ORD_COVER && (i + u.id) % 2) ? SP_KNEEL : SP_CROUCH;
            else pose = engaged ? SP_AIM : SP_STAND;
            drawSoldier(iso, m.x, m.y, z, m.facing, f, pose, m.phase, weapon, hit);
        }
        return;
    }
    ModelFx fx;
    fx.hit = hit;
    fx.recoil = recoilOf(g, u);
    if (u.kind == UK_ATGUN) {
        Look L = u.look;
        if (L.kind != LK_ATGUN) { L.kind = LK_ATGUN; L.gun = std::max(1, u.gunTier); L.faction = f; L.paint = f == F_GERMANY ? PT_GREY : PT_GREEN; }
        if (u.towed && u.moving) {
            // limbered behind a truck: the trail is hitched, the muzzle points backwards, the crew rides along
            float ca = std::cos(u.facing), sa = std::sin(u.facing);
            drawTruckModel(iso, u.x + ca * 1.15f, u.y + sa * 1.15f, u.facing, f, u.trackPhase, fx);
            ModelFx gfx = fx;
            gfx.recoil = 0;
            drawATGunModel(iso, L, u.x - ca * 0.15f, u.y - sa * 0.15f, u.facing + PI_F, u.facing + PI_F, 0, gfx);
        } else {
            drawATGunModel(iso, L, u.x, u.y, u.facing, u.turret, u.men, fx);
        }
        return;
    }
    Look L = u.look;
    drawVehicleModel(iso, L, u.x, u.y, u.facing, u.turret, u.trackPhase, fx);
}

// rough muzzle position for flashes
static P3 muzzleOf(const Unit& u) {
    float ca = std::cos(u.turret), sa = std::sin(u.turret);
    if (u.kind == UK_INF) { // the man who fired last (same pick as Game::fire)
        float x = u.x, y = u.y;
        if (!u.troops.empty()) {
            int n = (int)u.troops.size(), i = 0;
            if (u.w1 != W_MG && u.w1 != W_ATRIFLE) {
                unsigned h = (unsigned)(u.id * 374761393 + (int)(u.lastFired * 13) * 668265263 + 977);
                h = (h ^ (h >> 13)) * 1274126177u;
                i = (int)((((h ^ (h >> 16)) & 0xffff) / 65535.0f) * n) % n;
            }
            x = u.troops[i].x; y = u.troops[i].y;
        }
        return {x + ca * 0.35f, y + sa * 0.35f, 0.3f};
    }
    if (u.kind == UK_ATGUN) {
        float big = 0.75f + 0.1f * std::clamp(u.gunTier, 1, 5);
        float l = 0.04f + gunLength(std::clamp(u.gunTier, 1, 5)) + 0.03f;
        return {u.x + ca * l, u.y + sa * l, 0.085f * big + 0.08f * big};
    }
    const Look& L = u.look;
    if (L.kind == LK_HALFTRACK) return {u.x + ca * 0.4f, u.y + sa * 0.4f, 0.45f};
    if (L.kind == LK_ARMCAR) return {u.x + ca * 0.3f, u.y + sa * 0.3f, 0.36f};
    float fx = std::cos(u.facing) * L.turretX * L.len, fy = std::sin(u.facing) * L.turretX * L.len;
    float l = 0.25f * L.turretS + gunLength(L.gun);
    return {u.x + fx + ca * l, u.y + fy + sa * l, L.trackH + L.hullH + 0.07f * L.turretS};
}

// ------------------------------------------------------------------ real-time shadows
// Everything that stands up is drawn a second time, flattened onto the ground along the sun, in one
// colour. The stencil buffer makes each pixel darken once however many triangles cover it, and the
// depth test keeps the shadow off anything standing higher than the ground (it shows on the ground only).
std::vector<PoseDemo> g_poseDemo;
static void drawPoseDemo(Iso& iso) {
    for (auto& d : g_poseDemo) drawSoldier(iso, d.x, d.y, 0, d.facing, d.faction, d.pose, d.phase, d.weapon, 0);
}

static void drawShadowPass(App& a, Iso& iso, Batch& b) {
    Game& g = a.g;
    size_t nGlow = g_glows.size();
    a.cam.shadow = true;
    b.mode(DM_SHADOW);
    float bm = 300 * a.cam.zoom + 60;
    for (int i = 0; i < (int)g.buildings.size(); i++) {
        const Building& bd = g.buildings[i];
        if (!bd.alive || bd.type == B_BELT || bd.type == B_TRENCH) continue;
        if (!onScreen(a.cam, a.cam.toScreen(bd.x + bd.w * 0.5f, bd.y + bd.h * 0.5f), bm)) continue;
        drawBuilding(a, iso, i);
    }
    drawVegetation(a, iso);
    drawBattlefield(a, iso);
    drawFarms(a, iso);
    drawCountryTrees(a, iso);
    drawTrains(g, iso);
    for (auto& w : g.wrecks) {
        if (!onScreen(a.cam, a.cam.toScreen(w.x, w.y), 160 * a.cam.zoom)) continue;
        ModelFx fx;
        fx.burnt = 1;
        if (w.look.kind == LK_ATGUN) drawATGunModel(iso, w.look, w.x, w.y, w.facing, w.turret + 0.3f, 0, fx);
        else drawVehicleModel(iso, w.look, w.x, w.y, w.facing, w.turret, 0, fx);
    }
    for (auto& u : g.units) {
        if (!onScreen(a.cam, a.cam.toScreen(u.x, u.y), 160 * a.cam.zoom + (u.kind == UK_INF ? 80 : 0))) continue;
        drawUnit(a, iso, u);
    }
    drawPoseDemo(iso);
    {   // the rally flag
        float rx = g.my().rallyX, ry = g.my().rallyY;
        Xf w0(0, 0, 0, 0);
        iso.cyl(w0, {rx, ry, 0}, {rx, ry, 1.0f}, 0.02f, 0.02f, 5, Color(0.2f, 0.2f, 0.2f));
        P3 fl[3] = {{rx, ry, 1.0f}, {rx, ry, 0.72f}, {rx + 0.3f, ry - 0.3f, 0.86f}};
        iso.face(fl, 3, Color(0.3f, 0.6f, 1.0f));
    }
    b.mode(DM_TRANSLUCENT);
    a.cam.shadow = false;
    g_glows.resize(nGlow); // the shadow pass must not add a second set of glows
}

// ------------------------------------------------------------------ order feedback
static void groundRing(Iso& iso, float x, float y, float r, float w, Color c, int segs = 28) {
    for (int i = 0; i < segs; i++) {
        float a0 = i * 2 * PI_F / segs, a1 = (i + 1) * 2 * PI_F / segs;
        iso.line3(x + std::cos(a0) * r, y + std::sin(a0) * r, 0.02f, x + std::cos(a1) * r, y + std::sin(a1) * r, 0.02f, w, c);
    }
}
static void groundArrow(Iso& iso, float x0, float y0, float x1, float y1, float w, Color c) {
    float dx = x1 - x0, dy = y1 - y0, l = std::hypot(dx, dy);
    if (l < 0.05f) return;
    dx /= l; dy /= l;
    iso.line3(x0, y0, 0.025f, x1, y1, 0.025f, w, c);
    float hl = std::min(0.5f, l * 0.4f);
    iso.line3(x1, y1, 0.025f, x1 - dx * hl - dy * hl * 0.6f, y1 - dy * hl + dx * hl * 0.6f, 0.025f, w, c);
    iso.line3(x1, y1, 0.025f, x1 - dx * hl + dy * hl * 0.6f, y1 - dy * hl - dx * hl * 0.6f, 0.025f, w, c);
}
// a little shield where a man will take cover
static void coverGlyph(Iso& iso, float x, float y, Color c) {
    const float s = 0.16f;
    iso.line3(x - s, y - s, 0.03f, x + s, y - s, 0.03f, 0.05f, c);
    iso.line3(x + s, y - s, 0.03f, x, y + s * 1.3f, 0.03f, 0.05f, c);
    iso.line3(x, y + s * 1.3f, 0.03f, x - s, y - s, 0.03f, 0.05f, c);
}

static void drawOrders(App& a, Iso& iso) {
    Game& g = a.g;
    const Color cMove(0.45f, 1, 0.45f), cCover(0.45f, 0.8f, 1), cDig(1, 0.72f, 0.35f);
    // pop-up markers where units were just sent: a ring that shrinks onto the spot, chevrons along the heading
    for (auto& m : a.markers) {
        float k = std::clamp(m.t / 1.4f, 0.0f, 1.0f), al = 1 - k;
        Color c = m.kind == 1 ? cCover : m.kind == 2 ? cDig : cMove;
        float r = 0.3f + 0.9f * (1 - std::min(1.0f, m.t / 0.25f)) + 0.08f * std::sin(m.t * 12);
        groundRing(iso, m.x, m.y, r, 0.07f, c.withA(0.95f * al));
        groundRing(iso, m.x, m.y, 0.12f, 0.06f, c.withA(al));
        groundDecal(iso, TX_PUFF, m.x, m.y, 0.6f, 0.6f, 0, 0.005f, c.withA(0.35f * al));
        if (m.kind == 0) {
            float ca = std::cos(m.ang), sa = std::sin(m.ang);
            for (int j = 0; j < 2; j++) {
                float o = 0.45f + j * 0.25f + 0.15f * std::fmod(m.t * 2, 1.0f);
                float cx = m.x + ca * o, cy = m.y + sa * o;
                iso.line3(cx, cy, 0.03f, cx - ca * 0.18f - sa * 0.18f, cy - sa * 0.18f + ca * 0.18f, 0.03f, 0.06f, c.withA(al));
                iso.line3(cx, cy, 0.03f, cx - ca * 0.18f + sa * 0.18f, cy - sa * 0.18f - ca * 0.18f, 0.03f, 0.06f, c.withA(al));
            }
        }
    }
    // selected units: a flowing dashed path to where they are going and their places there
    float flow = std::fmod(a.realTime * 1.5f, 1.0f);
    for (auto& u : g.units) {
        if (!u.selected || u.team != g.me) continue;
        if (u.hasMove) {
            float dx = u.mx - u.x, dy = u.my - u.y, l = std::hypot(dx, dy);
            if (l > 0.3f) {
                float ux = dx / l, uy = dy / l;
                for (float t = flow * 0.7f; t < l - 0.3f; t += 0.7f) {
                    float t1 = std::min(l - 0.3f, t + 0.35f);
                    iso.line3(u.x + ux * t, u.y + uy * t, 0.025f, u.x + ux * t1, u.y + uy * t1, 0.025f, 0.06f, (u.order == ORD_COVER ? cCover : cMove).withA(0.8f));
                }
            }
            groundRing(iso, u.mx, u.my, 0.3f, 0.05f, cMove.withA(0.85f), 20);
        }
        if (u.kind != UK_INF) continue;
        float fa = u.hasFace ? u.faceAng : (u.hasMove ? std::atan2(u.my - u.y, u.mx - u.x) : u.facing);
        float ca = std::cos(fa), sa = std::sin(fa);
        for (int i = 0; i < (int)u.troops.size(); i++) {
            const Soldier& m = u.troops[i];
            if (m.fixed) {
                bool there = std::hypot(m.x - m.fx, m.y - m.fy) < 0.2f;
                if (m.cover) coverGlyph(iso, m.fx, m.fy, cCover.withA(there ? 0.55f : 0.95f));
                else if (m.hole) groundRing(iso, m.fx, m.fy, 0.18f, 0.04f, cDig.withA(there ? 0.5f : 0.9f), 12);
                else groundRing(iso, m.fx, m.fy, 0.12f, 0.04f, cCover.withA(0.7f), 10);
                if (!there) iso.line3(m.x, m.y, 0.02f, m.fx, m.fy, 0.02f, 0.03f, cCover.withA(0.5f));
            } else if (u.hasMove) {
                float lx, ly;
                Game::slotOffset(u, i, lx, ly);
                groundRing(iso, u.mx + lx * ca - ly * sa, u.my + lx * sa + ly * ca, 0.1f, 0.04f, cMove.withA(0.7f), 10);
            }
        }
    }
    bool anyInf = false, anySel = false;
    std::vector<int> sel;
    for (int i = 0; i < (int)g.units.size(); i++)
        if (g.units[i].selected && g.units[i].team == g.me) { sel.push_back(i); anySel = true; anyInf |= g.units[i].kind == UK_INF; }
    // right-drag: the heading arrow and where everyone will stand
    if (a.rmbDown && a.rDrag && anySel) {
        float fa = std::atan2(a.hover.y - a.rStartY, a.hover.x - a.rStartX);
        groundArrow(iso, a.rStartX, a.rStartY, a.hover.x, a.hover.y, 0.09f, cMove.withA(0.9f));
        std::vector<std::pair<float, float>> dst;
        g.formation(sel, a.rStartX, a.rStartY, fa, dst);
        float ca = std::cos(fa), sa = std::sin(fa);
        for (size_t k = 0; k < sel.size(); k++) {
            const Unit& u = g.units[sel[k]];
            float x = dst[k].first, y = dst[k].second;
            if (u.kind == UK_INF) {
                for (int i = 0; i < u.men; i++) {
                    float lx, ly;
                    Game::slotOffset(u, i, lx, ly);
                    groundRing(iso, x + lx * ca - ly * sa, y + lx * sa + ly * ca, 0.11f, 0.045f, cMove.withA(0.8f), 10);
                }
            } else {
                float len = u.kind == UK_VEHICLE ? u.look.len * 0.5f : 0.45f, wid = u.kind == UK_VEHICLE ? u.look.wid * 0.5f : 0.4f;
                P3 c4[4] = {{len, wid, 0}, {-len, wid, 0}, {-len, -wid, 0}, {len, -wid, 0}};
                for (int i = 0; i < 4; i++) {
                    P3 p0 = c4[i], p1 = c4[(i + 1) % 4];
                    iso.line3(x + p0.x * ca - p0.y * sa, y + p0.x * sa + p0.y * ca, 0.025f, x + p1.x * ca - p1.y * sa, y + p1.x * sa + p1.y * ca, 0.025f, 0.05f, cMove.withA(0.8f));
                }
                groundArrow(iso, x, y, x + ca * (len + 0.3f), y + sa * (len + 0.3f), 0.05f, cMove.withA(0.8f));
            }
        }
    } else if (anyInf && !a.rmbDown && a.tool == B_NONE && !a.bulldoze && !a.clearMode && !a.rallyMode && a.hx >= 0) {
        // cover under the cursor: a right-click here sends the infantry into it
        std::vector<CoverObj> objs;
        g.gatherCover(objs);
        bool near = false;
        for (auto& o : objs) if (std::hypot(o.x - a.hover.x, o.y - a.hover.y) < 1.3f) { near = true; break; }
        if (near)
            for (auto& o : objs)
                if (std::hypot(o.x - a.hover.x, o.y - a.hover.y) < 3.0f) coverGlyph(iso, o.x, o.y, cCover.withA(0.85f));
    }
}

// ------------------------------------------------------------------ main
void drawWorld(App& a, Batch& b) {
    Game& g = a.g;
    Iso iso{a.cam, b};
    s_fieldSeed = (int)(g.mapSeed % 9973u);
    g_glows.clear();
    // ---- opaque pass (any order; the depth buffer sorts it out)
    if (a.cam.persp) {
        b.mode(DM_2D);
        drawSky(a, b);
    }
    b.mode(DM_OPAQUE);
    drawGround(a, iso);
    drawCountryside(a, iso);
    drawCountryTrees(a, iso);
    float bm = 300 * a.cam.zoom + 60;
    for (int i = 0; i < (int)g.buildings.size(); i++) {
        const Building& bd = g.buildings[i];
        if (!bd.alive) continue;
        V2 c = a.cam.toScreen(bd.x + bd.w * 0.5f, bd.y + bd.h * 0.5f);
        if (!onScreen(a.cam, c, bd.type == B_BELT ? 60 * a.cam.zoom + 20 : bm)) continue;
        if (bd.type == B_BELT) {
            drawBelt(a, iso, bd);
            drawBeltItems(iso, bd);
        } else if (bd.type == B_TRENCH) drawTrench(a, iso, bd);
        else drawBuilding(a, iso, i);
    }
    drawVegetation(a, iso);
    drawGrassBlades(a, iso);
    drawBattlefield(a, iso);
    drawFarms(a, iso);
    drawTrains(g, iso);
    for (auto& w : g.wrecks) {
        if (!onScreen(a.cam, a.cam.toScreen(w.x, w.y), 160 * a.cam.zoom)) continue;
        ModelFx fx;
        fx.burnt = 1;
        if (w.look.kind == LK_ATGUN) drawATGunModel(iso, w.look, w.x, w.y, w.facing, w.turret + 0.3f, 0, fx);
        else drawVehicleModel(iso, w.look, w.x, w.y, w.facing, w.turret, 0, fx);
    }
    for (auto& u : g.units) {
        if (!onScreen(a.cam, a.cam.toScreen(u.x, u.y), 160 * a.cam.zoom + (u.kind == UK_INF ? 80 : 0))) continue;
        drawUnit(a, iso, u);
    }
    drawPoseDemo(iso);
    for (auto& fl : g.fallen) { // the dead sink into the mud during their last 30 s
        if (!onScreen(a.cam, a.cam.toScreen(fl.x, fl.y), 40 * a.cam.zoom + 10)) continue;
        float z = (inTrench(g, fl.x, fl.y) ? -0.2f : 0.0f) - std::max(0.0f, fl.t - 120) / 30 * 0.12f + fl.z;
        drawSoldier(iso, fl.x, fl.y, z, fl.facing, fl.faction, SP_DEAD, (float)fl.lie, fl.weapon == W_MG || fl.weapon == W_ATRIFLE ? fl.weapon : W_RIFLE, 0);
    }
    // rally point flag
    {
        float rx = g.my().rallyX, ry = g.my().rallyY;
        Xf w0(0, 0, 0, 0);
        iso.cyl(w0, {rx, ry, 0}, {rx, ry, 1.0f}, 0.02f, 0.02f, 5, Color(0.2f, 0.2f, 0.2f));
        P3 fl[3] = {{rx, ry, 1.0f}, {rx, ry, 0.72f}, {rx + 0.3f, ry - 0.3f, 0.86f}};
        iso.face(fl, 3, Color(0.3f, 0.6f, 1.0f));
    }
    // selection rings
    for (auto& u : g.units) {
        if (!u.selected) continue;
        if (u.kind == UK_INF && !u.troops.empty()) {
            Color rc = u.order == ORD_COVER ? Color(0.45f, 0.8f, 1, 1) : u.order == ORD_DIG ? Color(1, 0.65f, 0.3f, 1)
                     : u.order == ORD_PRONE ? Color(0.7f, 0.9f, 1, 1) : Color(1, 0.9f, 0.2f, 1);
            for (auto& m : u.troops) {
                V2 p[10];
                for (int i = 0; i < 10; i++) {
                    float an = i * 2 * PI_F / 10;
                    p[i] = a.cam.toScreen(m.x + std::cos(an) * 0.26f, m.y + std::sin(an) * 0.26f, 0.02f);
                }
                for (int i = 0; i < 10; i++) b.line(p[i], p[(i + 1) % 10], 1.5f, rc);
            }
            continue;
        }
        float r = u.kind == UK_VEHICLE ? 0.85f : (u.kind == UK_ATGUN ? 0.75f : 0.6f);
        V2 p[20];
        for (int i = 0; i < 20; i++) {
            float an = i * 2 * PI_F / 20;
            p[i] = a.cam.toScreen(u.x + std::cos(an) * r, u.y + std::sin(an) * r, 0.02f);
        }
        for (int i = 0; i < 20; i++) b.line(p[i], p[(i + 1) % 20], 2, Color(1, 0.9f, 0.2f, 1));
    }

    // ---- translucent pass: decals, shadows, smoke, flashes, tracers, ghosts
    b.mode(DM_TRANSLUCENT);
    drawRoad(a, iso);
    drawLanes(a, iso);
    drawHaze(a, iso);
    drawGroundDecals(a, iso);
    for (auto& f : g.foxholes) { // the dark pit of each foxhole
        if (f.depth < 0.05f || !onScreen(a.cam, a.cam.toScreen(f.x, f.y), 40 * a.cam.zoom + 10)) continue;
        groundDecal(iso, TX_PUFF, f.x, f.y, 0.42f, 0.4f, f.x * 3, 0.003f, Color(0.42f, 0.33f, 0.22f, 0.7f * f.depth));
        groundDecal(iso, TX_PUFF, f.x, f.y, 0.2f + 0.06f * f.depth, 0.18f + 0.05f * f.depth, 0, 0.004f, Color(0.07f, 0.05f, 0.04f, 0.9f * f.depth));
    }
    // soft contact shadows (sun from the upper left: shadows fall right and down the screen)
    for (auto& u : g.units) {
        if (a.shadows != 1) break;
        if (!onScreen(a.cam, a.cam.toScreen(u.x, u.y), 120 * a.cam.zoom)) continue;
        if (u.kind == UK_INF) {
            for (auto& m : u.troops) groundDecal(iso, TX_PUFF, m.x - 0.05f, m.y + 0.06f, 0.3f, 0.3f, 0, 0.004f, Color(0, 0, 0, 0.3f));
        } else {
            float len = u.kind == UK_VEHICLE ? u.look.len : 1.0f, wid = u.kind == UK_VEHICLE ? u.look.wid : 0.7f;
            groundDecal(iso, TX_PUFF, u.x - 0.12f, u.y + 0.16f, len * 0.75f, wid * 0.85f, u.facing, 0.004f, Color(0, 0, 0, 0.45f));
        }
    }
    for (auto& w : g.wrecks)
        groundDecal(iso, TX_PUFF, w.x, w.y, 1.0f, 0.8f, w.facing, 0.0035f, Color(0.02f, 0.02f, 0.02f, 0.55f)); // scorched earth
    // building shadows: the footprint swept along the sun direction
    for (auto& bd : g.buildings) {
        if (a.shadows != 1) break;
        if (!bd.alive || bd.type == B_BELT || bd.type == B_TRENCH || bd.type == B_INSERTER) continue;
        float h = BDEFS[bd.type].height;
        if (bd.type == B_PLATFORM) h = 1.2f;
        float ox = -0.30f * h * 0.55f, oy = 0.42f * h * 0.55f;
        float X0 = bd.x + 0.05f, Y0 = bd.y + 0.05f, X1 = bd.x + bd.w - 0.05f, Y1 = bd.y + bd.h - 0.05f;
        P3 hex[6] = {{X0, Y0, 0.004f}, {X1, Y0, 0.004f}, {X1, Y1, 0.004f}, {X1 + ox, Y1 + oy, 0.004f}, {X0 + ox, Y1 + oy, 0.004f}, {X0 + ox, Y0 + oy, 0.004f}};
        V2 s[6];
        for (int i = 0; i < 6; i++) s[i] = a.cam.toScreen(hex[i].x, hex[i].y, hex[i].z);
        for (int i = 1; i < 5; i++) b.tri(s[0], s[i], s[i + 1], Color(0, 0, 0, 0.3f));
    }
    if (a.shadows == 2) drawShadowPass(a, iso, b);
    drawOrders(a, iso);
    // front line marker (versus: the player's own)
    float flx = g.sideX(g.me, (float)FRONT_X);
    iso.line3(flx, 0, 0.01f, flx, MAP_H, 0.01f, 2.5f, Color(0.8f, 0.2f, 0.15f, 0.5f));
    // smoke, dust and steam, far to near
    {
        std::vector<int> order(g.puffs.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
        std::sort(order.begin(), order.end(), [&](int p, int q) {
            const Puff& A = g.puffs[p];
            const Puff& B = g.puffs[q];
            return a.cam.nearness(A.x, A.y, A.z) < a.cam.nearness(B.x, B.y, B.z);
        });
        for (int i : order) {
            const Puff& p = g.puffs[i];
            float life = p.t / p.life;
            float al = p.col.a * std::min(1.0f, p.t * 5) * (1 - life) * (1 - life * 0.3f);
            if (al <= 0.005f) continue;
            iso.sprite(TX_PUFF, p.x, p.y, p.z, p.size, p.col.withA(al), (i % 7) * 0.9f + p.t * 0.3f);
        }
    }
    for (auto& gl : g_glows) iso.sprite(TX_PUFF, gl.x, gl.y, gl.z, gl.size, gl.c);
    // HE shell bursts: a white flash, the fireball, the blast ring racing out over the ground, the ground lit up
    for (auto& bl : g.blasts) {
        if (!onScreen(a.cam, a.cam.toScreen(bl.x, bl.y), 200 * a.cam.zoom + 40)) continue;
        float k = bl.cal / 75.0f, t = bl.t;
        if (t < 0.3f) groundDecal(iso, TX_PUFF, bl.x, bl.y, 2.8f * k, 2.8f * k, 0, 0.006f, Color(1, 0.75f, 0.4f, 0.55f * (1 - t / 0.3f)));
        if (t < 0.1f) {
            iso.sprite(TX_PUFF, bl.x, bl.y, 0.3f * k, 2.2f * k * (0.6f + t / 0.1f * 0.6f), Color(1, 0.97f, 0.85f, 1));
            iso.sprite(TX_PUFF, bl.x, bl.y, 0.6f * k, 1.2f * k, Color(1, 1, 0.95f, 1 - t / 0.1f));
        }
        if (t < 0.55f) {
            float f = t / 0.55f;
            iso.sprite(TX_PUFF, bl.x, bl.y, (0.25f + 0.7f * f) * k, (0.8f + 1.1f * f) * k, Color(1, 0.55f + 0.25f * (1 - f), 0.15f, 0.95f * (1 - f) * (1 - f)), t * 3);
            iso.sprite(TX_PUFF, bl.x + 0.12f * k, bl.y - 0.06f * k, (0.45f + 0.9f * f) * k, (0.55f + 0.9f * f) * k, Color(1, 0.4f, 0.08f, 0.85f * (1 - f) * (1 - f)), 1 + t * 2);
            iso.sprite(TX_PUFF, bl.x - 0.1f * k, bl.y + 0.08f * k, (0.15f + 0.4f * f) * k, (0.5f + 0.8f * f) * k, Color(0.95f, 0.3f, 0.05f, 0.7f * (1 - f)), 2 + t);
        }
        if (t < 0.35f) { // the shock wave: a pale ring of dust spreading at the speed of sound (slowed down to be seen)
            float r = (0.3f + 3.0f * t / 0.35f) * k, al = 0.35f * (1 - t / 0.35f);
            V2 pr[24];
            for (int i = 0; i < 24; i++) {
                float an = i * 2 * PI_F / 24;
                pr[i] = a.cam.toScreen(bl.x + std::cos(an) * r, bl.y + std::sin(an) * r, 0.03f);
            }
            for (int i = 0; i < 24; i++) b.line(pr[i], pr[(i + 1) % 24], 3.0f * a.cam.zoom + 1, Color(0.85f, 0.8f, 0.7f, al));
        }
    }
    for (auto& d : g.debris) { // clods of earth
        if (!onScreen(a.cam, a.cam.toScreen(d.x, d.y), 40 * a.cam.zoom + 10)) continue;
        float al = std::min(1.0f, (d.life - d.t) * 2);
        iso.sprite(TX_WHITE, d.x, d.y, d.z + d.size * 0.5f, d.size, d.col.withA(al), d.t * 9 + d.x);
    }
    // explosions: a bright flash and a fireball
    for (auto& bmb : g.booms) {
        float k = std::clamp(bmb.t / 0.9f, 0.0f, 1.0f); // 1 at the start
        iso.sprite(TX_PUFF, bmb.x, bmb.y, 0.2f + (1 - k) * 0.4f, bmb.size * (0.6f + 0.8f * (1 - k)), Color(1, 0.6f, 0.2f, 0.9f * k));
        iso.sprite(TX_PUFF, bmb.x, bmb.y, 0.15f, bmb.size * 0.5f * k, Color(1, 0.95f, 0.7f, k));
    }
    // muzzle flashes
    for (auto& u : g.units) {
        float dt = g.time - u.lastFired;
        if (dt < 0 || dt > 0.08f) continue;
        P3 m = muzzleOf(u);
        float s = u.kind == UK_INF ? 0.12f : (u.w1 >= W_GUN1 ? 0.3f + 0.05f * u.gunTier : 0.15f);
        float k = 1 - dt / 0.08f;
        iso.sprite(TX_PUFF, m.x, m.y, m.z, s * (0.7f + 0.5f * k), Color(1, 0.8f, 0.35f, 0.95f * k));
    }
    for (auto& t : g.tracers) {
        float al = std::min(1.0f, t.t / 0.08f);
        Color c = t.big > 0.9f ? Color(1, 0.85f, 0.4f, al) : Color(1, 0.95f, 0.6f, 0.7f * al);
        iso.line3(t.x0, t.y0, t.z0, t.x1, t.y1, t.z1, t.big > 0.9f ? 3.0f : (t.big > 0.4f ? 2.0f : 1.2f), c);
    }
    // placement ghost
    if (a.screen == SCR_GAME && a.tool != B_NONE && a.hx >= 0) {
        const BuildingDef& d = BDEFS[a.tool];
        std::string why;
        bool ok = g.canPlace(a.tool, a.hx, a.hy, a.buildDir, &why);
        Color c = ok ? Color(0.3f, 1, 0.4f, 0.4f) : Color(1, 0.3f, 0.25f, 0.4f);
        iso.box((float)a.hx, (float)a.hy, (float)(a.hx + d.w), (float)(a.hy + d.h), 0, std::max(0.05f, d.height * 0.6f), c);
        if (a.tool == B_BELT || a.tool == B_INSERTER) {
            float cx = a.hx + 0.5f, cy = a.hy + 0.5f;
            float dx = (float)DX[a.buildDir], dy = (float)DY[a.buildDir];
            iso.line3(cx - dx * 0.3f, cy - dy * 0.3f, 0.3f, cx + dx * 0.4f, cy + dy * 0.4f, 0.3f, 4, Color(1, 1, 0.3f));
        }
    }
    if (a.screen == SCR_GAME && a.clearMode && a.hx >= 0) {
        int bi = g.at(a.hx, a.hy);
        if (bi >= 0 && g.buildings[bi].type == B_BELT)
            iso.box((float)a.hx, (float)a.hy, a.hx + 1.0f, a.hy + 1.0f, 0, 0.12f, Color(0.3f, 0.7f, 1.0f, 0.35f));
        else iso.diamond((float)a.hx, (float)a.hy, a.hx + 1.0f, a.hy + 1.0f, 0.01f, Color(0.3f, 0.7f, 1.0f, 0.25f));
    }
    if (a.screen == SCR_GAME && a.bulldoze && a.hx >= 0) {
        int bi = g.at(a.hx, a.hy);
        if (bi >= 0) {
            const Building& bd = g.buildings[bi];
            iso.box((float)bd.x, (float)bd.y, (float)(bd.x + bd.w), (float)(bd.y + bd.h), 0, BDEFS[bd.type].height + 0.05f, Color(1, 0.2f, 0.1f, 0.35f));
        } else iso.diamond((float)a.hx, (float)a.hy, a.hx + 1.0f, a.hy + 1.0f, 0.01f, Color(1, 0.2f, 0.1f, 0.3f));
    }

    // ---- 2D overlay pass
    b.mode(DM_2D);
    if (a.selB >= 0 && a.selB < (int)g.buildings.size() && g.buildings[a.selB].alive) {
        const Building& bd = g.buildings[a.selB];
        V2 p0 = a.cam.toScreen((float)bd.x, (float)bd.y), p1 = a.cam.toScreen((float)(bd.x + bd.w), (float)bd.y);
        V2 p2 = a.cam.toScreen((float)(bd.x + bd.w), (float)(bd.y + bd.h)), p3 = a.cam.toScreen((float)bd.x, (float)(bd.y + bd.h));
        Color yc(1, 0.9f, 0.2f);
        b.line(p0, p1, 2, yc); b.line(p1, p2, 2, yc); b.line(p2, p3, 2, yc); b.line(p3, p0, 2, yc);
    }
    for (auto& u : g.units) {
        bool show = u.hp < u.maxHp || u.selected || u.team != g.me;
        if (!show) continue;
        float hz = u.kind == UK_VEHICLE ? u.look.trackH + u.look.hullH + 0.55f : (u.kind == UK_ATGUN ? 0.85f : 0.75f);
        V2 p = a.cam.toScreen(u.x, u.y, hz);
        if (!onScreen(a.cam, p, 40)) continue;
        float w = 34 * std::max(0.6f, a.cam.zoom), h = 4;
        float f = std::max(0.0f, u.hp / u.maxHp);
        b.rect(p.x - w * 0.5f - 1, p.y - 1, p.x + w * 0.5f + 1, p.y + h + 1, Color(0, 0, 0, 0.6f));
        Color hc = u.team == g.me ? Color(0.3f, 0.85f, 0.35f) : Color(0.9f, 0.25f, 0.2f);
        b.rect(p.x - w * 0.5f, p.y, p.x - w * 0.5f + w * f, p.y + h, hc);
    }
    for (auto& bd : g.buildings) {
        if (!bd.alive || bd.type == B_BELT || bd.type == B_INSERTER) continue;
        const BuildingDef& d = BDEFS[bd.type];
        V2 p = a.cam.toScreen(bd.x + bd.w * 0.5f, bd.y + bd.h * 0.5f, d.height + 0.6f);
        if (!onScreen(a.cam, p, 60)) continue;
        float w = 20.0f * bd.w * a.cam.zoom + 10;
        if (bd.hp < d.hp * 0.999f) {
            float f = std::max(0.0f, bd.hp / d.hp);
            b.rect(p.x - w * 0.5f - 1, p.y - 1, p.x + w * 0.5f + 1, p.y + 5, Color(0, 0, 0, 0.6f));
            b.rect(p.x - w * 0.5f, p.y, p.x - w * 0.5f + w * f, p.y + 4, bd.owner == g.me ? Color(0.95f, 0.5f, 0.2f) : Color(0.9f, 0.25f, 0.2f));
        }
        if (isMachine(bd.type) && bd.working) {
            V2 q = a.cam.toScreen(bd.x + bd.w * 0.5f, bd.y + bd.h * 0.5f, d.height + 0.3f);
            b.rect(q.x - w * 0.5f - 1, q.y - 1, q.x + w * 0.5f + 1, q.y + 4, Color(0, 0, 0, 0.5f));
            b.rect(q.x - w * 0.5f, q.y, q.x - w * 0.5f + w * std::min(1.0f, bd.progress), q.y + 3, Color(0.4f, 0.8f, 1.0f));
        }
    }
    if (a.boxSel) {
        Color c(0.4f, 1, 0.5f, 0.9f);
        float x0 = a.boxX0, y0 = a.boxY0, x1 = a.mx, y1 = a.my;
        b.rect(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1), Color(0.4f, 1, 0.5f, 0.12f));
        b.line({x0, y0}, {x1, y0}, 1, c); b.line({x1, y0}, {x1, y1}, 1, c);
        b.line({x1, y1}, {x0, y1}, 1, c); b.line({x0, y1}, {x0, y0}, 1, c);
    }
}

// ------------------------------------------------------------------ text overlay (ImGui background list)
// direct control: the cross-hair (its ring fills while the gun reloads; red when out of range or the turret is
// still turning), the range circle, and what the controls do
static void drawDirectHud(App& a, ImDrawList* dl) {
    Game& g = a.g;
    Unit* u = g.unitById(a.dcUnit);
    if (!u || !u->alive) return;
    const Weapon& W = WEAPONS[u->w1];
    float mx = a.mx, my = a.my;
    float aimA = std::atan2(a.hover.y - u->y, a.hover.x - u->x);
    float d = std::hypot(a.hover.x - u->x, a.hover.y - u->y);
    float off = std::fabs(std::remainder(u->turret - aimA, 2 * PI_F));
    bool inRange = d <= W.range * 1.15f;
    bool ready = u->rl1 <= 0 && (u->kind == UK_INF || off < 0.12f) && inRange && !u->running;
    ImU32 c = ready ? IM_COL32(120, 255, 120, 230) : IM_COL32(255, 90, 70, 230);
    float r = ui(14);
    dl->AddCircle(ImVec2(mx, my), r, IM_COL32(0, 0, 0, 120), 32, ui(4));
    dl->AddCircle(ImVec2(mx, my), r, c, 32, ui(2));
    for (int k = 0; k < 4; k++) {
        float an = k * PI_F * 0.5f;
        dl->AddLine(ImVec2(mx + std::cos(an) * r * 0.45f, my + std::sin(an) * r * 0.45f), ImVec2(mx + std::cos(an) * r * 1.5f, my + std::sin(an) * r * 1.5f), c, ui(1.5f));
    }
    float reload = W.reload * (u->kind == UK_VEHICLE ? u->reloadK : 1.0f);
    if (u->rl1 > 0 && reload > 0) { // reload progress round the ring
        float f = 1.0f - std::clamp(u->rl1 / reload, 0.0f, 1.0f);
        dl->PathArcTo(ImVec2(mx, my), r + ui(5), -PI_F * 0.5f, -PI_F * 0.5f + f * 2 * PI_F, 32);
        dl->PathStroke(IM_COL32(255, 220, 120, 230), 0, ui(3));
    }
    // where the gun points now
    if (u->kind != UK_INF) {
        V2 p0 = a.cam.toScreen(u->x, u->y, 0.5f);
        V2 p1 = a.cam.toScreen(u->x + std::cos(u->turret) * std::min(d, W.range), u->y + std::sin(u->turret) * std::min(d, W.range), 0.1f);
        dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p1.x, p1.y), IM_COL32(255, 255, 255, 60), ui(1.5f));
    }
    V2 pr[48];
    for (int i = 0; i < 48; i++) {
        float an = i * 2 * PI_F / 48;
        pr[i] = a.cam.toScreen(u->x + std::cos(an) * W.range, u->y + std::sin(an) * W.range, 0.02f);
    }
    for (int i = 0; i < 48; i++) dl->AddLine(ImVec2(pr[i].x, pr[i].y), ImVec2(pr[(i + 1) % 48].x, pr[(i + 1) % 48].y), IM_COL32(255, 255, 255, 45), ui(1.5f));
    // the panel
    std::string ammo = u->w1 >= W_GUN1 ? (u->ammo == AM_AP ? tr("AP") : (u->ammo == AM_HE ? tr("HE") : tr("AP / HE by target"))) : "";
    const char* st = u->stance == ST_PRONE ? tr("prone") : (u->stance == ST_CROUCH ? tr("crouching") : (u->stance == ST_STAND ? tr("standing") : tr("auto")));
    std::string l1 = trf("DIRECT CONTROL: %s", u->name.c_str());
    std::string l2 = u->kind == UK_VEHICLE ? std::string(tr("W/S drive, A/D steer, mouse aims the gun, LMB fire, RMB machine gun, B shell, E let go"))
                                           : std::string(tr("WASD move, Shift sprint, mouse aim, LMB fire, Z / Ctrl prone, Alt crouch, E let go"));
    std::string wname = u->w1 >= W_GUN1 ? gunName(u->w1 - W_GUN1 + 1, g.sd[u->team].faction) : tr(W.name);
    std::string l3 = wname + (ammo.empty() ? "" : "  [" + ammo + "]") + (u->kind == UK_INF ? std::string("   ") + tr("Stance:") + " " + st : "") +
                     (u->kind == UK_INF ? "   " + trf("Men %d/%d", u->men, u->maxMen) : "   " + trf("HP %d/%d", (int)u->hp, (int)u->maxHp));
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    float w = std::max({ImGui::CalcTextSize(l1.c_str()).x, ImGui::CalcTextSize(l2.c_str()).x, ImGui::CalcTextSize(l3.c_str()).x}) + ui(20);
    float h = ImGui::GetTextLineHeightWithSpacing() * 3 + ui(12);
    ImVec2 p0(ds.x * 0.5f - w * 0.5f, ds.y - h - ui(60));
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), IM_COL32(10, 12, 8, 170), ui(4));
    float y = p0.y + ui(6), lh = ImGui::GetTextLineHeightWithSpacing();
    dl->AddText(ImVec2(p0.x + ui(10), y), IM_COL32(255, 210, 120, 255), l1.c_str());
    dl->AddText(ImVec2(p0.x + ui(10), y + lh), IM_COL32(230, 230, 215, 255), l3.c_str());
    dl->AddText(ImVec2(p0.x + ui(10), y + lh * 2), IM_COL32(170, 175, 160, 255), l2.c_str());
}

void drawWorldOverlay(App& a) {
    Game& g = a.g;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    auto col = [](Color c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, c.a)); };
    if (a.dcUnit >= 0 && a.screen == SCR_GAME) drawDirectHud(a, ImGui::GetForegroundDrawList());
    if (a.cam.zoom > 0.5f) {
        for (auto& bd : g.buildings) {
            if (!bd.alive || bd.type == B_BELT || bd.type == B_INSERTER || bd.type == B_TRENCH) continue;
            const BuildingDef& d = BDEFS[bd.type];
            V2 p = a.cam.toScreen(bd.x + bd.w * 0.5f, bd.y + bd.h * 0.5f, d.height + 0.15f);
            if (!onScreen(a.cam, p)) continue;
            std::string label = tr(d.name);
            const Side& bs = g.sd[bd.owner];
            if (bd.type == B_PLATFORM) label = std::string(itemName(bd.filter, bs.faction)) + " " + std::to_string(bd.out[bd.filter]);
            else if (bd.type == B_ASSEMBLY && bd.design >= 0 && bd.design < (int)bs.designs.size()) label = trf("Assembly: %s", bs.designs[bd.design].name.c_str());
            else if (isMachine(bd.type) && bd.recipe >= 0) label = tr(RECIPES[bd.recipe].name);
            ImVec2 ts = ImGui::CalcTextSize(label.c_str());
            dl->AddRectFilled(ImVec2(p.x - ts.x * 0.5f - 3, p.y - ts.y - 1), ImVec2(p.x + ts.x * 0.5f + 3, p.y + 1), IM_COL32(0, 0, 0, 110), 3);
            dl->AddText(ImVec2(p.x - ts.x * 0.5f, p.y - ts.y), IM_COL32(235, 235, 220, 255), label.c_str());
        }
    }
    for (auto& f : g.ftexts) {
        V2 p = a.cam.toScreen(f.x, f.y, 1.2f + (2.0f - f.t) * 0.6f);
        float al = std::min(1.0f, f.t);
        ImVec2 ts = ImGui::CalcTextSize(f.text.c_str());
        dl->AddText(ImVec2(p.x - ts.x * 0.5f + 1, p.y + 1), IM_COL32(0, 0, 0, (int)(200 * al)), f.text.c_str());
        dl->AddText(ImVec2(p.x - ts.x * 0.5f, p.y), col(f.col.withA(al)), f.text.c_str());
    }
    if (a.screen == SCR_GAME) {
        for (auto& u : g.units) {
            if (std::hypot(u.x - a.hover.x, u.y - a.hover.y) < 0.6f || (u.selected && a.cam.zoom > 0.7f)) {
                V2 p = a.cam.toScreen(u.x, u.y, u.kind == UK_VEHICLE ? 1.4f : 1.1f);
                ImVec2 ts = ImGui::CalcTextSize(u.name.c_str());
                dl->AddText(ImVec2(p.x - ts.x * 0.5f + 1, p.y + 1), IM_COL32(0, 0, 0, 200), u.name.c_str());
                dl->AddText(ImVec2(p.x - ts.x * 0.5f, p.y), u.team == g.me ? IM_COL32(200, 255, 200, 255) : IM_COL32(255, 190, 180, 255),
                            u.name.c_str());
            }
        }
    }
    if (g.my().train.state >= 2) {
        V2 p = a.cam.toScreen(g.sideX(g.me, 1.0f), g.sideY(g.me, g.my().train.y - 1.0f), 1.9f);
        const char* s = g.my().train.state == 3 ? tr("Unloading") : (g.my().train.state == 2 ? tr("Arriving") : tr("Departing"));
        dl->AddText(ImVec2(p.x - 25, p.y), IM_COL32(255, 255, 200, 255), s);
    }
}

// ------------------------------------------------------------------ design bureau preview (3D, rendered after ImGui)
void drawDesignPreview3D(App& a, Batch& b, const Design& d, float x, float y, float w, float h, float spin) {
    Camera cam;
    cam.sw = (int)w;
    cam.sh = (int)h;
    cam.ox = x;
    cam.oy = y;
    DesignStats s = computeStats(d, a.g.my().tech, a.g.my().faction);
    float size = d.kind == DK_ATGUN ? 1.0f : s.look.len + 0.35f;
    cam.zoom = std::min(w * 0.5f, h) / (size * 64.0f) * 2.9f * a.pvZoom;
    cam.centerOn(0, 0);
    cam.y -= 0.2f * Z_PX; // centre on the middle of the model, not its footprint
    Iso iso{cam, b};
    b.mode(DM_OPAQUE);
    // a small concrete pad
    float pad = std::max(size, 0.9f) * 0.55f;
    iso.diamondT(TX_CONCRETE, -pad, -pad, pad, pad, -0.001f, Color(0.8f, 0.8f, 0.8f), 0.5f);
    ModelFx fx;
    float face = spin;
    if (d.kind == DK_ATGUN) {
        drawATGunModel(iso, s.look, 0, 0, face, face, (int)d.bp.parts.size(), fx);
        b.mode(DM_2D);
        return;
    }
    bool xray = a.pvXray;
    if (xray) {
        // the interior: every seat and module as a coloured block, then the hull as glass around it
        Xf f(0, 0, 0, face);
        const float T = 1.0f / M_PER_TILE;
        for (int i = 0; i < (int)d.bp.parts.size(); i++) {
            float bx[6];
            partBox(d, d.bp.parts[i], bx);
            Color c = PARTS[d.bp.parts[i].type].col;
            for (int k : s.badParts) if (k == i) c = Color(1, 0.25f, 0.2f);
            if (i == a.pvSelPart) c = Color(1, 1, 0.55f);
            iso.boxL(f, bx[0] * T, bx[1] * T, bx[2] * T, bx[3] * T, bx[4] * T, bx[5] * T, c);
        }
        float br[6];
        if (breechBox(d, br)) iso.boxL(f, br[0] * T, br[1] * T, br[2] * T, br[3] * T, br[4] * T, br[5] * T, Color(0.35f, 0.36f, 0.38f), TX_STEEL);
        b.mode(DM_TRANSLUCENT);
        fx.alpha = 0.28f;
    }
    drawVehicleModel(iso, s.look, 0, 0, face, face, 0, fx);
    b.mode(DM_2D);
}
