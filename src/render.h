// Batched OpenGL 1.1 renderer with a depth buffer, procedural textures and an isometric camera.
#pragma once
#include <cstdint>
#include <vector>

#include "defs.h"

// Screen-space point. d is the isometric depth (gx + gy + z; larger = nearer the viewer), 0 for 2D.
struct V2 {
    float x, y;
    float d = 0;
};

constexpr float TILE_HW = 32.0f; // half tile width in pixels (zoom 1)
constexpr float TILE_HH = 16.0f; // half tile height
constexpr float Z_PX = 32.0f;    // pixels per unit of height

struct Camera {
    float x = 0, y = 0; // world pixel coords at screen centre
    float zoom = 0.8f;
    int sw = 1280, sh = 720;
    float ox = 0, oy = 0; // extra screen offset (used by the design preview)
    V2 toScreen(float gx, float gy, float z = 0) const {
        float wx = (gx - gy) * TILE_HW;
        float wy = (gx + gy) * TILE_HH - z * Z_PX;
        return {(wx - x) * zoom + sw * 0.5f + ox, (wy - y) * zoom + sh * 0.5f + oy, gx + gy + z};
    }
    V2 toGrid(float sx, float sy) const {
        float wx = (sx - ox - sw * 0.5f) / zoom + x;
        float wy = (sy - oy - sh * 0.5f) / zoom + y;
        float a = wx / TILE_HW, b = wy / TILE_HH;
        return {(a + b) * 0.5f, (b - a) * 0.5f};
    }
    void centerOn(float gx, float gy) {
        x = (gx - gy) * TILE_HW;
        y = (gx + gy) * TILE_HH;
    }
};

// ---------------------------------------------------------------- textures
enum TexId {
    TX_WHITE,
    TX_GRASS, TX_YARD, TX_MUD, TX_CONCRETE, TX_GRAVEL,
    TX_BRICK, TX_BRICKWIN, TX_CORRUGATED, TX_ROOF, TX_TILES, TX_PLANKS, TX_GLASS,
    TX_STEEL, TX_CAMO_DE, TX_GREEN_SU, TX_GREY_DE, TX_TRACK, TX_RUBBER,
    TX_SANDBAG, TX_LEAVES, TX_PINE, TX_PUFF, TX_BELT, TX_PILE, TX_CANVAS, TX_CLOTH,
    TX_COUNT
};
void initTextures(); // call once with a current GL context

struct Vtx {
    float x, y, z;
    float u, v;
    uint8_t r, g, b, a;
};

enum DrawMode { DM_OPAQUE, DM_TRANSLUCENT, DM_2D };

class Batch {
public:
    void begin(int fbw, int fbh, int w, int h);
    void mode(DrawMode m); // flushes, then switches depth state
    // untextured
    void tri(V2 a, V2 b, V2 c, Color col);
    void quad(V2 a, V2 b, V2 c, V2 d, Color col);
    void line(V2 a, V2 b, float width, Color col);
    void rect(float x0, float y0, float x1, float y1, Color col);
    // textured (uv per vertex, colour per vertex)
    void triT(int tex, V2 a, V2 b, V2 c, const float* uv, Color ca, Color cb, Color cc);
    void quadT(int tex, V2 a, V2 b, V2 c, V2 d, const float* uv, Color col);
    void quadT4(int tex, V2 a, V2 b, V2 c, V2 d, const float* uv, Color ca, Color cb, Color cc, Color cd);
    void flush();
    int fbw = 0, fbh = 0, w = 0, h = 0;

private:
    std::vector<Vtx> v_[TX_COUNT];
    size_t total_ = 0;
    DrawMode mode_ = DM_OPAQUE;
    void push(int tex, V2 p, float u, float v, Color c);
};

// ---------------------------------------------------------------- isometric / 3D helpers
struct P3 {
    float x, y, z;
};
P3 operator+(P3 a, P3 b);
P3 operator-(P3 a, P3 b);
P3 operator*(P3 a, float k);
float dot3(P3 a, P3 b);
P3 cross3(P3 a, P3 b);
P3 norm3(P3 a);

// local frame of a vehicle / figure: lx forward, ly left, lz up
struct Xf {
    float x = 0, y = 0, z = 0, ca = 1, sa = 0;
    float k = 1; // uniform scale of the local frame
    Xf() = default;
    Xf(float x_, float y_, float z_, float ang);
    P3 operator()(float lx, float ly, float lz) const { return {x + (lx * ca - ly * sa) * k, y + (lx * sa + ly * ca) * k, z + lz * k}; }
    P3 operator()(P3 l) const { return (*this)(l.x, l.y, l.z); }
    Xf sub(float lx, float ly, float lz, float relAng) const; // child frame
    Xf world(float lx, float ly, float lz, float worldAng) const;
};

struct Iso {
    const Camera& cam;
    Batch& b;
    float texScale = 1.6f; // texture repeats per local unit on shaded meshes
    // flat / legacy primitives
    void diamond(float x0, float y0, float x1, float y1, float z, Color c);
    void diamondT(int tex, float x0, float y0, float x1, float y1, float z, Color c, float uvScale);
    void box(float x0, float y0, float x1, float y1, float z0, float z1, Color c);
    void obox(float cx, float cy, float len, float wid, float ang, float z0, float z1, Color c);
    void line3(float x0, float y0, float z0, float x1, float y1, float z1, float w, Color c);
    void cylinderish(float cx, float cy, float r, float z0, float z1, Color c);
    // textured building box: walls tiled per unit of length, v spans the full height
    void boxT(float x0, float y0, float x1, float y1, float z0, float z1, Color wall, int wallTex, Color roof, int roofTex);
    // shaded convex polygon in world space (lit by one sun); uv from local coords if given
    void face(const P3* w, int n, Color c, int tex = TX_WHITE, const P3* local = nullptr);
    // --- meshes in a local frame
    // loft between two rings of n local points (bottom ring a, top ring b); caps optional
    void loft(const Xf& f, const P3* a, const P3* b, int n, Color c, int tex, bool capA, bool capB);
    // side profile (lx,lz) extruded along ly from ly0 to ly1 (convex profile); caps = the two profile faces
    void prismY(const Xf& f, const float* prof, int n, float ly0, float ly1, Color c, int tex, bool caps = true);
    // axis-aligned box in the local frame
    void boxL(const Xf& f, float x0, float x1, float y0, float y1, float z0, float z1, Color c, int tex = TX_WHITE);
    // footprint (lx,ly) n points extruded z0..z1, the top ring scaled by `top` around (cx,cy)
    void frustum(const Xf& f, const float* fp, int n, float z0, float z1, float top, Color c, int tex = TX_WHITE);
    // tapered cylinder between two local points
    void cyl(const Xf& f, P3 a, P3 b, float ra, float rb, int segs, Color c, int tex = TX_WHITE, bool caps = true);
    // limb: square-section rod between two local points (cheap figure parts)
    void rod(const Xf& f, P3 a, P3 b, float t, Color c);
    // half-ellipsoid dome
    void dome(const Xf& f, float cx, float cy, float z0, float rx, float ry, float h, int segs, Color c, int tex = TX_WHITE);
    // a flat billboard-ish quad facing the camera (smoke, flashes), size in tiles
    void sprite(int tex, float x, float y, float z, float size, Color c, float rot = 0);
};

// sun used by Iso::face
float shadeFor(P3 n);
