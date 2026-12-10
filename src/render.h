// Batched OpenGL 1.1 renderer with a depth buffer, procedural textures and a camera that is either isometric
// (the design preview) or a free 3D perspective camera (the game view).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "defs.h"

// Screen-space point. d is the depth (larger = nearer the viewer), 0 for 2D.
// w is the clip-space w of a perspective projection (1 otherwise): the batch hands GL (x*w, y*w, z*w, w), so
// GL clips at the near plane and interpolates textures with perspective correction.
struct V2 {
    float x, y;
    float d = 0;
    float w = 1;
    // the realistic renderer: the world point this was projected from (V2_WORLD), and a smooth normal (V2_NORMAL)
    float px = 0, py = 0, pz = 0;
    float nx = 0, ny = 0, nz = 1;
    uint8_t flags = 0;
};
enum { V2_WORLD = 1, V2_NORMAL = 2 };

constexpr float TILE_HW = 32.0f; // half tile width in pixels (zoom 1)
constexpr float TILE_HH = 16.0f; // half tile height
constexpr float Z_PX = 32.0f;    // pixels per unit of height

constexpr float CAM_NEAR = 0.25f, CAM_FAR = 600.0f; // tiles
constexpr float PX_PER_TILE = 40.0f;                   // perspective: pixels per tile at the look-at point at zoom 1

struct Camera {
    // isometric
    float x = 0, y = 0; // world pixel coords at screen centre
    float zoom = 0.8f;  // also the perspective zoom (distance = focal / (PX_PER_TILE * zoom))
    int sw = 1280, sh = 720;
    float ox = 0, oy = 0; // extra screen offset (used by the design preview)
    // perspective (the game view)
    bool persp = false;
    float tx = 0, ty = 0;        // the ground point looked at (tiles)
    float yaw = 0.7853982f;      // direction from the target to the camera (45 deg = the classic isometric angle)
    float pitch = 0.72f;         // elevation of the camera above the ground plane (rad)
    float fov = 0.70f;           // vertical field of view (rad)
    // derived by update()
    float ex = 0, ey = 0, ez = 0;            // eye
    float rx = 1, ry = 0;                    // right (horizontal)
    float ux = 0, uy = 0, uz = 1;            // up
    float fx = 0, fy = 1, fz = 0;            // forward
    float focal = 600, dist = 20;
    // shadow pass: every point is projected onto the ground along the sun before it is drawn
    bool shadow = false;
    float sdx = 0.57f, sdy = -0.80f; // ground offset per unit of height (matches the sun in shadeFor)

    void update() {
        if (!persp) return;
        focal = (sh * 0.5f) / std::tan(fov * 0.5f);
        dist = focal / (PX_PER_TILE * std::max(0.05f, zoom));
        float cp = std::cos(pitch), sp = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
        ex = tx + dist * cp * cy; ey = ty + dist * cp * sy; ez = dist * sp;
        fx = -cp * cy; fy = -cp * sy; fz = -sp;
        rx = sy; ry = -cy;
        ux = -sp * cy; uy = -sp * sy; uz = cp;
    }
    V2 toScreen(float gx, float gy, float z = 0) const {
        V2 r = project(gx, gy, z);
        r.px = gx; r.py = gy; r.pz = z;
        r.flags = V2_WORLD;
        return r;
    }
    V2 project(float gx, float gy, float z) const {
        if (shadow) {
            float h = std::max(0.0f, z);
            gx -= h * sdx; gy -= h * sdy; z = 0.006f;
        }
        if (!persp) {
            float wx = (gx - gy) * TILE_HW;
            float wy = (gx + gy) * TILE_HH - z * Z_PX;
            return {(wx - x) * zoom + sw * 0.5f + ox, (wy - y) * zoom + sh * 0.5f + oy, gx + gy + z, 1};
        }
        float vx = gx - ex, vy = gy - ey, vz = z - ez;
        float xc = vx * rx + vy * ry;
        float yc = vx * ux + vy * uy + vz * uz;
        float zc = vx * fx + vy * fy + vz * fz;
        float w = zc;
        if (std::fabs(w) < 1e-4f) w = w < 0 ? -1e-4f : 1e-4f;
        const float A = (CAM_FAR + CAM_NEAR) / (CAM_FAR - CAM_NEAR), B = -2 * CAM_FAR * CAM_NEAR / (CAM_FAR - CAM_NEAR);
        float zv = -(A * zc + B) / w; // the batch's z before glOrtho negates it: 1 at the near plane
        return {sw * 0.5f + ox + focal * xc / w, sh * 0.5f + oy - focal * yc / w, 55.0f + 125.0f * zv, w};
    }
    // the ground point (z = 0) under a screen position
    V2 toGrid(float sx, float sy) const {
        if (!persp) {
            float wx = (sx - ox - sw * 0.5f) / zoom + x;
            float wy = (sy - oy - sh * 0.5f) / zoom + y;
            float a = wx / TILE_HW, b = wy / TILE_HH;
            return {(a + b) * 0.5f, (b - a) * 0.5f};
        }
        float a = (sx - ox - sw * 0.5f) / focal, b = -(sy - oy - sh * 0.5f) / focal;
        float dx = fx + rx * a + ux * b, dy = fy + ry * a + uy * b, dz = fz + uz * b;
        if (dz > -0.02f) dz = -0.02f; // above the horizon: a point far away
        float t = -ez / dz;
        return {ex + dx * t, ey + dy * t};
    }
    void centerOn(float gx, float gy) {
        x = (gx - gy) * TILE_HW;
        y = (gx + gy) * TILE_HH;
        tx = gx;
        ty = gy;
        update();
    }
    // pixels-per-tile scale at a projected point, in units of the isometric zoom (sizes of sprites, lines, labels)
    float zoomAt(const V2& p) const { return persp ? (p.w > 0.01f ? focal / (PX_PER_TILE * p.w) : 0.0f) : zoom; }
    // sort key: larger = nearer the viewer
    float nearness(float gx, float gy, float z) const {
        if (!persp) return gx + gy + z;
        return -((gx - ex) * fx + (gy - ey) * fy + (z - ez) * fz);
    }
    // does a surface normal at p face the viewer?
    bool facing(float nx, float ny, float nz, float px, float py, float pz) const {
        if (shadow) return true; // the whole mesh casts its shadow, not only the side we see
        if (!persp) return nx + ny + nz >= 0;
        return nx * (ex - px) + ny * (ey - py) + nz * (ez - pz) >= 0;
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
    float x, y, z, w;
    float u, v;
    uint8_t r, g, b, a;
};

enum DrawMode { DM_OPAQUE, DM_TRANSLUCENT, DM_2D, DM_SHADOW };

class Batch {
public:
    // world: the realistic renderer draws the 3D scene seen by this camera (the game view); 2D stays here
    void begin(int fbw, int fbh, int w, int h, const Camera* world = nullptr);
    void finish(); // end of the frame: the realistic scene, then the 2D overlay (classic: same as flush)
    bool world() const { return world_ != nullptr; }
    uint8_t emit = 0;      // realistic: 0 = lit by sun and sky, else unlit with brightness emit / 32 (fire, markers)
    bool upNormal = false; // realistic: lit as if facing up (grass blades, ground decals)
    uint8_t vflags = 0;    // realistic: 1 = standing still (photo textures may be mapped by world position)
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
    Color shadowCol = Color(0.03f, 0.04f, 0.07f, 0.5f); // DM_SHADOW: every triangle is this colour, each pixel darkened once

private:
    std::vector<Vtx> v_[TX_COUNT];
    size_t total_ = 0;
    DrawMode mode_ = DM_OPAQUE;
    const Camera* world_ = nullptr;
    void push(int tex, V2 p, float u, float v, Color c);
    bool worldTri(int tex, const V2& a, const V2& b, const V2& c, const float* uv, Color ca, Color cb, Color cc);
    void setup2D();
};

// realistic renderer active for the frame being drawn: Iso::face/box don't bake the sun into the colours
extern bool g_worldLit;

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
    // versus: side 1's buildings and train are side 0's models turned half way round (turnX, turnY)
    bool turn = false;
    float turnX = 0, turnY = 0;
    P3 tp(P3 p) const { return turn ? P3{2 * turnX - p.x, 2 * turnY - p.y, p.z} : p; }
    P3 tn(P3 n) const { return turn ? P3{-n.x, -n.y, n.z} : n; }
    V2 S(float x, float y, float z = 0) const {
        if (turn) { x = 2 * turnX - x; y = 2 * turnY - y; }
        return cam.toScreen(x, y, z);
    }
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
    // vn: smooth vertex normals for the realistic renderer (round things), else the face is flat
    void face(const P3* w, int n, Color c, int tex = TX_WHITE, const P3* local = nullptr, const P3* vn = nullptr);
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
