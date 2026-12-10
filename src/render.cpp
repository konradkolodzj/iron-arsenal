#include "render.h"

#include <GLFW/glfw3.h>

#include "realistic.h"

#include <algorithm>
#include <cmath>

extern GLuint g_tex[TX_COUNT]; // tex.cpp

static uint8_t u8(float f) { return (uint8_t)std::clamp((int)(f * 255.0f + 0.5f), 0, 255); }

// isometric depth -> GL z. Nearer (bigger d) must give a smaller NDC z; glOrtho(..,-1,1) negates z.
static float depthZ(float d) { return (d - 55.0f) / 125.0f; }

bool g_worldLit = false;

void Batch::begin(int fbw_, int fbh_, int w_, int h_, const Camera* world) {
    fbw = fbw_; fbh = fbh_; w = w_; h = h_;
    world_ = world && world->persp && g_real.on && realReady() ? world : nullptr;
    g_worldLit = world_ != nullptr;
    emit = 0;
    upNormal = false;
    vflags = 0;
    if (world_) realBegin(*world_, fbw, fbh);
    setup2D();
    for (auto& v : v_) v.clear();
    total_ = 0;
    mode_ = DM_2D;
    mode(DM_OPAQUE);
}

void Batch::setup2D() {
    glViewport(0, 0, fbw, fbh);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, w, h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthFunc(GL_LEQUAL);
}

void Batch::finish() {
    if (!world_) {
        flush();
        return;
    }
    realRender(); // the 3D scene, into the default framebuffer
    setup2D();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    const Camera* w = world_;
    world_ = nullptr; // the 2D overlay collected during the frame is drawn now
    flush();
    world_ = w;
    g_worldLit = false;
}

void Batch::mode(DrawMode m) {
    if (world_) { // the 3D scene is rendered at finish(); only the 2D overlay collects here, in order
        mode_ = m;
        return;
    }
    flush();
    mode_ = m;
    if (m == DM_2D) {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(m == DM_OPAQUE ? GL_TRUE : GL_FALSE);
    }
    if (m == DM_SHADOW) { // stencil: overlapping shadow triangles darken a pixel only once
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0xFF);
        glStencilFunc(GL_EQUAL, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
    } else glDisable(GL_STENCIL_TEST);
}

void Batch::push(int tex, V2 p, float u, float v, Color c) {
    if (mode_ == DM_SHADOW) { tex = TX_WHITE; c = shadowCol; }
    float w = p.w;
    v_[tex].push_back(Vtx{p.x * w, p.y * w, depthZ(p.d) * w, w, u, v, u8(c.r), u8(c.g), u8(c.b), u8(c.a)});
    total_++;
}

// the realistic renderer: a lit triangle in world space (false: not a world triangle, it goes to the 2D overlay)
bool Batch::worldTri(int tex, const V2& a, const V2& b, const V2& c, const float* uv, Color ca, Color cb, Color cc) {
    if (mode_ == DM_SHADOW) return true; // shadow maps replace the flattened-mesh shadows
    if (mode_ == DM_2D || !(a.flags & b.flags & c.flags & V2_WORLD)) return false;
    P3 pa{a.px, a.py, a.pz}, pb{b.px, b.py, b.pz}, pc{c.px, c.py, c.pz};
    P3 n = cross3(pb - pa, pc - pa);
    float l2 = dot3(n, n);
    if (l2 < 1e-14f) return true; // degenerate
    n = n * (1.0f / std::sqrt(l2));
    P3 eye{world_->ex, world_->ey, world_->ez};
    if (dot3(n, eye - pa) < 0) n = n * -1.0f; // the side we see
    if (upNormal) n = norm3(n * 0.25f + P3{0, 0, 1});
    const V2* vs[3] = {&a, &b, &c};
    Color cs[3] = {ca, cb, cc};
    RVtx v[3];
    for (int i = 0; i < 3; i++) {
        const V2& p = *vs[i];
        RVtx& o = v[i];
        o.x = p.px; o.y = p.py; o.z = p.pz;
        if ((p.flags & V2_NORMAL) && !upNormal) { o.nx = p.nx; o.ny = p.ny; o.nz = p.nz; }
        else { o.nx = n.x; o.ny = n.y; o.nz = n.z; }
        o.u = uv ? uv[i * 2] : 0.5f;
        o.v = uv ? uv[i * 2 + 1] : 0.5f;
        o.r = u8(cs[i].r); o.g = u8(cs[i].g); o.b = u8(cs[i].b); o.a = u8(cs[i].a);
        o.tex = (uint8_t)tex;
        o.emit = emit;
        o.flags = vflags;
        o.pad = 0;
    }
    realTri(v, mode_ == DM_TRANSLUCENT);
    return true;
}

void Batch::tri(V2 a, V2 b, V2 c, Color col) {
    if (world_ && worldTri(TX_WHITE, a, b, c, nullptr, col, col, col)) return;
    push(TX_WHITE, a, 0.5f, 0.5f, col);
    push(TX_WHITE, b, 0.5f, 0.5f, col);
    push(TX_WHITE, c, 0.5f, 0.5f, col);
    if (total_ > 240000 && (mode_ == DM_OPAQUE || mode_ == DM_SHADOW)) flush();
}

void Batch::quad(V2 a, V2 b, V2 c, V2 d, Color col) {
    tri(a, b, c, col);
    tri(a, c, d, col);
}

void Batch::triT(int tex, V2 a, V2 b, V2 c, const float* uv, Color ca, Color cb, Color cc) {
    if (world_ && worldTri(tex, a, b, c, uv, ca, cb, cc)) return;
    push(tex, a, uv[0], uv[1], ca);
    push(tex, b, uv[2], uv[3], cb);
    push(tex, c, uv[4], uv[5], cc);
    if (total_ > 240000 && (mode_ == DM_OPAQUE || mode_ == DM_SHADOW)) flush();
}

void Batch::quadT(int tex, V2 a, V2 b, V2 c, V2 d, const float* uv, Color col) { quadT4(tex, a, b, c, d, uv, col, col, col, col); }

void Batch::quadT4(int tex, V2 a, V2 b, V2 c, V2 d, const float* uv, Color ca, Color cb, Color cc, Color cd) {
    float t1[6] = {uv[0], uv[1], uv[2], uv[3], uv[4], uv[5]};
    float t2[6] = {uv[0], uv[1], uv[4], uv[5], uv[6], uv[7]};
    triT(tex, a, b, c, t1, ca, cb, cc);
    triT(tex, a, c, d, t2, ca, cc, cd);
}

void Batch::line(V2 a, V2 b, float width, Color col) {
    if (world_ && mode_ != DM_2D && (a.flags & b.flags & V2_WORLD)) {
        if (mode_ == DM_SHADOW || a.w <= 0 || b.w <= 0) return;
        // a ribbon in world space, turned to face the camera, as wide on screen as the 2D line
        P3 pa{a.px, a.py, a.pz}, pb{b.px, b.py, b.pz};
        P3 eye{world_->ex, world_->ey, world_->ez};
        P3 side = cross3(pb - pa, (pa + pb) * 0.5f - eye);
        float l2 = dot3(side, side);
        if (l2 < 1e-14f) return;
        side = side * (1.0f / std::sqrt(l2));
        float ha = width * 0.5f * a.w / world_->focal, hb = width * 0.5f * b.w / world_->focal;
        auto wp = [&](P3 p) {
            V2 r;
            r.px = p.x; r.py = p.y; r.pz = p.z;
            r.w = 1;
            r.flags = V2_WORLD;
            return r;
        };
        V2 q0 = wp(pa + side * ha), q1 = wp(pb + side * hb), q2 = wp(pb - side * hb), q3 = wp(pa - side * ha);
        worldTri(TX_WHITE, q0, q1, q2, nullptr, col, col, col);
        worldTri(TX_WHITE, q0, q2, q3, nullptr, col, col, col);
        return;
    }
    float dx = b.x - a.x, dy = b.y - a.y;
    float l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-4f) return;
    float nx = -dy / l * width * 0.5f, ny = dx / l * width * 0.5f;
    quad({a.x + nx, a.y + ny, a.d, a.w}, {b.x + nx, b.y + ny, b.d, b.w}, {b.x - nx, b.y - ny, b.d, b.w}, {a.x - nx, a.y - ny, a.d, a.w}, col);
}

void Batch::rect(float x0, float y0, float x1, float y1, Color col) { quad({x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, col); }

void Batch::flush() {
    if (total_ == 0 || world_) return;
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    for (int t = 0; t < TX_COUNT; t++) {
        auto& v = v_[t];
        if (v.empty()) continue;
        glBindTexture(GL_TEXTURE_2D, g_tex[t]);
        glVertexPointer(4, GL_FLOAT, sizeof(Vtx), &v[0].x);
        glTexCoordPointer(2, GL_FLOAT, sizeof(Vtx), &v[0].u);
        glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(Vtx), &v[0].r);
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)v.size());
        v.clear();
    }
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    total_ = 0;
}

// ------------------------------------------------------------------ vector maths
P3 operator+(P3 a, P3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
P3 operator-(P3 a, P3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
P3 operator*(P3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot3(P3 a, P3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P3 cross3(P3 a, P3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
P3 norm3(P3 a) {
    float l = std::sqrt(dot3(a, a));
    return l > 1e-9f ? a * (1.0f / l) : P3{0, 0, 1};
}

Xf::Xf(float x_, float y_, float z_, float ang) : x(x_), y(y_), z(z_), ca(std::cos(ang)), sa(std::sin(ang)) {}
Xf Xf::sub(float lx, float ly, float lz, float relAng) const {
    P3 p = (*this)(lx, ly, lz);
    Xf r;
    r.x = p.x; r.y = p.y; r.z = p.z;
    float c = std::cos(relAng), s = std::sin(relAng);
    r.ca = ca * c - sa * s;
    r.sa = sa * c + ca * s;
    r.k = k;
    return r;
}
Xf Xf::world(float lx, float ly, float lz, float worldAng) const {
    P3 p = (*this)(lx, ly, lz);
    Xf r(p.x, p.y, p.z, worldAng);
    r.k = k;
    return r;
}

// the sun: high, from the upper left of the screen
float shadeFor(P3 n) {
    if (g_worldLit) return 1.0f; // the shaders light it
    static const P3 L = norm3({0.30f, -0.42f, 1.0f});
    float d = std::max(0.0f, dot3(n, L));
    float rim = std::max(0.0f, dot3(n, P3{0.7f, 0.7f, 0}) ) * 0.06f;
    return std::min(1.08f, 0.50f + 0.56f * d + rim);
}

// ------------------------------------------------------------------ flat / legacy helpers
void Iso::diamond(float x0, float y0, float x1, float y1, float z, Color c) {
    b.quad(S(x0, y0, z), S(x1, y0, z), S(x1, y1, z), S(x0, y1, z), c);
}

void Iso::diamondT(int tex, float x0, float y0, float x1, float y1, float z, Color c, float s) {
    float uv[8] = {x0 * s, y0 * s, x1 * s, y0 * s, x1 * s, y1 * s, x0 * s, y1 * s};
    b.quadT(tex, S(x0, y0, z), S(x1, y0, z), S(x1, y1, z), S(x0, y1, z), uv, c);
}

void Iso::box(float x0, float y0, float x1, float y1, float z0, float z1, Color c) {
    Color ct = c * shadeFor({0, 0, 1});
    ct.a = c.a;
    if (z1 > z0) {
        auto side = [&](float ax, float ay, float bx, float by, P3 n) {
            n = tn(n);
            P3 mid = tp({(ax + bx) * 0.5f, (ay + by) * 0.5f, (z0 + z1) * 0.5f});
            if (!cam.facing(n.x, n.y, n.z, mid.x, mid.y, mid.z)) return;
            Color s = c * shadeFor(n);
            s.a = c.a;
            b.quad(S(ax, ay, z0), S(bx, by, z0), S(bx, by, z1), S(ax, ay, z1), s);
        };
        side(x0, y1, x1, y1, {0, 1, 0});
        side(x1, y0, x1, y1, {1, 0, 0});
        side(x0, y0, x1, y0, {0, -1, 0});
        side(x0, y0, x0, y1, {-1, 0, 0});
    }
    diamond(x0, y0, x1, y1, z1, ct);
}

void Iso::boxT(float x0, float y0, float x1, float y1, float z0, float z1, Color wall, int wallTex, Color roof, int roofTex) {
    auto wallRun = [&](float ax, float ay, float bx, float by, P3 n) {
        float len = std::hypot(bx - ax, by - ay);
        int segs = std::max(1, (int)std::lround(len));
        Color c = wall * shadeFor(tn(n));
        c.a = wall.a;
        for (int i = 0; i < segs; i++) {
            float t0 = i / (float)segs, t1 = (i + 1) / (float)segs;
            float px0 = ax + (bx - ax) * t0, py0 = ay + (by - ay) * t0;
            float px1 = ax + (bx - ax) * t1, py1 = ay + (by - ay) * t1;
            float uv[8] = {0, 1, 1, 1, 1, 0, 0, 0};
            b.quadT(wallTex, S(px0, py0, z0), S(px1, py1, z0), S(px1, py1, z1), S(px0, py0, z1), uv, c);
        }
    };
    if (z1 > z0) {
        auto vis = [&](P3 n, float px, float py) {
            n = tn(n);
            P3 p = tp({px, py, (z0 + z1) * 0.5f});
            return cam.facing(n.x, n.y, n.z, p.x, p.y, p.z);
        };
        if (vis({0, 1, 0}, (x0 + x1) * 0.5f, y1)) wallRun(x0, y1, x1, y1, {0, 1, 0});
        if (vis({1, 0, 0}, x1, (y0 + y1) * 0.5f)) wallRun(x1, y0, x1, y1, {1, 0, 0});
        if (vis({0, -1, 0}, (x0 + x1) * 0.5f, y0)) wallRun(x1, y0, x0, y0, {0, -1, 0});
        if (vis({-1, 0, 0}, x0, (y0 + y1) * 0.5f)) wallRun(x0, y1, x0, y0, {-1, 0, 0});
    }
    if (roofTex >= 0) {
        Color rc = roof * shadeFor({0, 0, 1});
        rc.a = roof.a;
        diamondT(roofTex, x0, y0, x1, y1, z1, rc, 0.5f);
    }
}

void Iso::obox(float cx, float cy, float len, float wid, float ang, float z0, float z1, Color c) {
    Xf f(cx, cy, z0, ang);
    boxL(f, -len * 0.5f, len * 0.5f, -wid * 0.5f, wid * 0.5f, 0, z1 - z0, c);
}

void Iso::line3(float x0, float y0, float z0, float x1, float y1, float z1, float w, Color c) {
    V2 p0 = S(x0, y0, z0), p1 = S(x1, y1, z1);
    if (p0.w <= 0 || p1.w <= 0) return;
    b.line(p0, p1, std::max(1.0f, w * 0.5f * (cam.zoomAt(p0) + cam.zoomAt(p1))), c);
}

void Iso::cylinderish(float cx, float cy, float r, float z0, float z1, Color c) {
    Xf f(cx, cy, 0, 0);
    cyl(f, {0, 0, z0}, {0, 0, z1}, r, r, 10, c);
}

// ------------------------------------------------------------------ shaded meshes
void Iso::face(const P3* w, int n, Color c, int tex, const P3* local, const P3* vn) {
    if (n < 3) return;
    P3 wt[32];
    if (turn) { // (a half turn keeps the winding: the normal comes out turned with the points)
        n = std::min(n, 32);
        for (int i = 0; i < n; i++) wt[i] = tp(w[i]);
        w = wt;
    }
    P3 nrm = norm3(cross3(w[1] - w[0], w[2] - w[0]));
    if (std::fabs(nrm.x) + std::fabs(nrm.y) + std::fabs(nrm.z) < 1e-6f && n > 3) nrm = norm3(cross3(w[2] - w[0], w[3] - w[0]));
    if (!cam.facing(nrm.x, nrm.y, nrm.z, w[0].x, w[0].y, w[0].z)) nrm = nrm * -1.0f; // light the side we see
    Color sc = c * shadeFor(nrm);
    sc.a = c.a;
    V2 s[32];
    float uv[64];
    n = std::min(n, 32);
    for (int i = 0; i < n; i++) s[i] = cam.toScreen(w[i].x, w[i].y, w[i].z);
    if (vn && b.world())
        for (int i = 0; i < n; i++) {
            P3 q = tn(vn[i]);
            s[i].nx = q.x; s[i].ny = q.y; s[i].nz = q.z;
            s[i].flags |= V2_NORMAL;
        }
    if (tex != TX_WHITE && local) {
        P3 ln = cross3(local[1] - local[0], local[2] - local[0]);
        float ax = std::fabs(ln.x), ay = std::fabs(ln.y), az = std::fabs(ln.z);
        for (int i = 0; i < n; i++) {
            const P3& l = local[i];
            float u, v;
            if (az >= ax && az >= ay) { u = l.x; v = l.y; }
            else if (ax >= ay) { u = l.y; v = -l.z; }
            else { u = l.x; v = -l.z; }
            uv[i * 2] = u * texScale;
            uv[i * 2 + 1] = v * texScale;
        }
    } else {
        for (int i = 0; i < n * 2; i++) uv[i] = 0.5f;
        tex = tex == TX_WHITE ? TX_WHITE : tex;
    }
    for (int i = 1; i + 1 < n; i++) {
        float t[6] = {uv[0], uv[1], uv[i * 2], uv[i * 2 + 1], uv[i * 2 + 2], uv[i * 2 + 3]};
        b.triT(tex, s[0], s[i], s[i + 1], t, sc, sc, sc);
    }
}

void Iso::loft(const Xf& f, const P3* a, const P3* bb, int n, Color c, int tex, bool capA, bool capB) {
    n = std::min(n, 32);
    P3 wa[32], wb[32];
    for (int i = 0; i < n; i++) { wa[i] = f(a[i]); wb[i] = f(bb[i]); }
    // realistic renderer: a round loft (cylinder, cone, dome) gets smooth normals; corners (a box) stay sharp
    P3 vn[32];
    bool smooth = false;
    if (b.world() && n >= 5) {
        P3 fn[32], ctr{0, 0, 0};
        for (int i = 0; i < n; i++) ctr = ctr + wa[i] + wb[i];
        ctr = ctr * (0.5f / n);
        smooth = true;
        for (int i = 0; i < n && smooth; i++) {
            int j = (i + 1) % n;
            P3 fa = cross3(wa[j] - wa[i], wb[i] - wa[i]), fb = cross3(wb[j] - wb[i], wb[i] - wa[j]);
            P3 fc = dot3(fa, fa) > dot3(fb, fb) ? fa : fb;
            if (dot3(fc, fc) < 1e-16f) { smooth = false; break; }
            fn[i] = norm3(fc);
            P3 mid = (wa[i] + wa[j] + wb[i] + wb[j]) * 0.25f;
            if (dot3(fn[i], mid - ctr) < 0) fn[i] = fn[i] * -1.0f;
        }
        for (int i = 0; i < n && smooth; i++) {
            int k = (i + n - 1) % n;
            if (dot3(fn[i], fn[k]) < 0.55f) smooth = false; // a corner sharper than about 57 degrees
            vn[i] = norm3(fn[i] + fn[k]);
        }
    }
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        P3 w[4] = {wa[i], wa[j], wb[j], wb[i]};
        P3 l[4] = {a[i], a[j], bb[j], bb[i]};
        P3 nq[4] = {vn[i], vn[j], vn[j], vn[i]};
        // degenerate edge (collapsed ring)? use a triangle
        if (std::fabs(wb[i].x - wb[j].x) + std::fabs(wb[i].y - wb[j].y) + std::fabs(wb[i].z - wb[j].z) < 1e-6f) face(w, 3, c, tex, l, smooth ? nq : nullptr);
        else face(w, 4, c, tex, l, smooth ? nq : nullptr);
    }
    if (capA) face(wa, n, c, tex, a);
    if (capB) face(wb, n, c, tex, bb);
}

void Iso::prismY(const Xf& f, const float* prof, int n, float ly0, float ly1, Color c, int tex, bool caps) {
    P3 a[32], bb[32];
    n = std::min(n, 32);
    for (int i = 0; i < n; i++) {
        a[i] = {prof[i * 2], ly0, prof[i * 2 + 1]};
        bb[i] = {prof[i * 2], ly1, prof[i * 2 + 1]};
    }
    loft(f, a, bb, n, c, tex, caps, caps);
}

void Iso::boxL(const Xf& f, float x0, float x1, float y0, float y1, float z0, float z1, Color c, int tex) {
    float fp[8] = {x0, y0, x1, y0, x1, y1, x0, y1};
    frustum(f, fp, 4, z0, z1, 1.0f, c, tex);
}

void Iso::frustum(const Xf& f, const float* fp, int n, float z0, float z1, float top, Color c, int tex) {
    P3 a[32], bb[32];
    n = std::min(n, 32);
    float cx = 0, cy = 0;
    for (int i = 0; i < n; i++) { cx += fp[i * 2]; cy += fp[i * 2 + 1]; }
    cx /= n; cy /= n;
    for (int i = 0; i < n; i++) {
        a[i] = {fp[i * 2], fp[i * 2 + 1], z0};
        bb[i] = {cx + (fp[i * 2] - cx) * top, cy + (fp[i * 2 + 1] - cy) * top, z1};
    }
    loft(f, a, bb, n, c, tex, false, true);
}

void Iso::cyl(const Xf& f, P3 a, P3 bpt, float ra, float rb, int segs, Color c, int tex, bool caps) {
    P3 d = norm3(bpt - a);
    P3 up = std::fabs(d.z) > 0.9f ? P3{1, 0, 0} : P3{0, 0, 1};
    P3 u = norm3(cross3(d, up)), v = cross3(d, u);
    segs = std::clamp(segs, 3, 24);
    P3 ra_[24], rb_[24];
    for (int i = 0; i < segs; i++) {
        float t = (i + 0.5f) * 2 * PI_F / segs;
        P3 o = u * std::cos(t) + v * std::sin(t);
        ra_[i] = a + o * ra;
        rb_[i] = bpt + o * rb;
    }
    loft(f, ra_, rb_, segs, c, tex, caps, caps);
}

void Iso::rod(const Xf& f, P3 a, P3 bpt, float t, Color c) { cyl(f, a, bpt, t * 0.5f, t * 0.5f, 4, c, TX_WHITE, true); }

void Iso::dome(const Xf& f, float cx, float cy, float z0, float rx, float ry, float h, int segs, Color c, int tex) {
    segs = std::clamp(segs, 4, 24);
    const int R = 3;
    P3 ring[R + 1][24];
    for (int k = 0; k <= R; k++) {
        float phi = k / (float)R * PI_F * 0.5f * 0.92f;
        float rr = std::cos(phi), zz = z0 + h * std::sin(phi) / std::sin(PI_F * 0.5f * 0.92f);
        for (int i = 0; i < segs; i++) {
            float t = (i + 0.5f) * 2 * PI_F / segs;
            ring[k][i] = {cx + std::cos(t) * rx * rr, cy + std::sin(t) * ry * rr, zz};
        }
    }
    for (int k = 0; k < R; k++) loft(f, ring[k], ring[k + 1], segs, c, tex, false, k == R - 1);
}

void Iso::sprite(int tex, float x, float y, float z, float size, Color c, float rot) {
    V2 p = S(x, y, z);
    if (p.w <= 0) return;
    if (b.world()) { // a billboard in world space facing the camera
        P3 ctr{p.px, p.py, p.pz};
        float r = size * TILE_HW / PX_PER_TILE;
        float cr = std::cos(rot) * r, sr = std::sin(rot) * r;
        P3 R{cam.rx, cam.ry, 0}, U{cam.ux, cam.uy, cam.uz};
        auto at = [&](float dx, float dy) { // screen offsets (y down)
            P3 q = ctr + R * dx - U * dy;
            V2 v;
            v.px = q.x; v.py = q.y; v.pz = q.z;
            v.flags = V2_WORLD;
            return v;
        };
        float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
        b.quadT(tex, at(-cr + sr, -sr - cr), at(cr + sr, sr - cr), at(cr - sr, sr + cr), at(-cr - sr, -sr + cr), uv, c);
        return;
    }
    float r = size * TILE_HW * cam.zoomAt(p);
    float cr = std::cos(rot) * r, sr = std::sin(rot) * r;
    V2 a{p.x - cr + sr, p.y - sr - cr, p.d, p.w}, bq{p.x + cr + sr, p.y + sr - cr, p.d, p.w};
    V2 cq{p.x + cr - sr, p.y + sr + cr, p.d, p.w}, d{p.x - cr - sr, p.y - sr + cr, p.d, p.w};
    float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    b.quadT(tex, a, bq, cq, d, uv, c);
}
