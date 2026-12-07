// Free-form hulls and turrets. A body is the solid inside its side outline (any number of corners) and within
// its half cross-section (mirrored). From the two outlines come every plate's real shape: its area, slope,
// outward normal and triangles for drawing and for shells to land on.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numeric>

#include "defs.h"
#include "lang.h"

static float rad(float d) { return d * PI_F / 180.0f; }
static float tanD(float d) { return std::tan(rad(std::clamp(d, 0.0f, 80.0f))); }

// ---------------------------------------------------------------- outlines
float outlineArea(const std::vector<BPt>& p) {
    float a = 0;
    size_t n = p.size();
    for (size_t i = 0; i < n; i++) {
        const BPt& A = p[i];
        const BPt& B = p[(i + 1) % n];
        a += A.u * B.v - B.u * A.v;
    }
    return a * 0.5f;
}

static float orient(float ax, float ay, float bx, float by, float cx, float cy) {
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}
static float ptSeg(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.0f, 1.0f) : 0.0f;
    return std::hypot(ax + dx * t - px, ay + dy * t - py);
}

bool outlineSimple(const std::vector<BPt>& p) {
    int n = (int)p.size();
    if (n < 3) return false;
    for (int i = 0; i < n; i++) {
        const BPt& a = p[i];
        const BPt& b = p[(i + 1) % n];
        if (std::hypot(b.u - a.u, b.v - a.v) < 0.03f) return false;
    }
    for (int i = 0; i < n; i++) {
        const BPt& a = p[i];
        const BPt& b = p[(i + 1) % n];
        for (int j = i + 1; j < n; j++) {
            if (j == i + 1 || (i == 0 && j == n - 1)) continue; // neighbours share a corner
            const BPt& c = p[j];
            const BPt& d = p[(j + 1) % n];
            float o1 = orient(a.u, a.v, b.u, b.v, c.u, c.v), o2 = orient(a.u, a.v, b.u, b.v, d.u, d.v);
            float o3 = orient(c.u, c.v, d.u, d.v, a.u, a.v), o4 = orient(c.u, c.v, d.u, d.v, b.u, b.v);
            if (o1 != 0 && o2 != 0 && o3 != 0 && o4 != 0 && ((o1 > 0) != (o2 > 0)) && ((o3 > 0) != (o4 > 0))) return false;
        }
    }
    // a corner may not touch a plate it does not belong to
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            if (j == i || (j + 1) % n == i) continue;
            const BPt& a = p[j];
            const BPt& b = p[(j + 1) % n];
            if (ptSeg(p[i].u, p[i].v, a.u, a.v, b.u, b.v) < 0.02f) return false;
        }
    // two neighbouring plates folded back onto each other
    for (int i = 0; i < n; i++) {
        const BPt& a = p[(i + n - 1) % n];
        const BPt& b = p[i];
        const BPt& c = p[(i + 1) % n];
        float ux = a.u - b.u, uy = a.v - b.v, wx = c.u - b.u, wy = c.v - b.v;
        float cr = ux * wy - uy * wx, dt = ux * wx + uy * wy;
        if (dt > 0 && std::fabs(cr) < 0.03f * std::hypot(ux, uy) * std::hypot(wx, wy)) return false;
    }
    return std::fabs(outlineArea(p)) > 0.02f;
}

bool inOutline(const std::vector<BPt>& p, float u, float v) {
    bool in = false;
    size_t n = p.size();
    if (n < 3) return false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const BPt& a = p[i];
        const BPt& b = p[j];
        if ((a.v > v) != (b.v > v)) {
            float x = a.u + (v - a.v) * (b.u - a.u) / (b.v - a.v);
            if (u < x) in = !in;
        }
    }
    return in;
}

void outlineSpans(const std::vector<BPt>& p, float v, std::vector<float>& us) {
    us.clear();
    size_t n = p.size();
    if (n < 3) return;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const BPt& a = p[i];
        const BPt& b = p[j];
        if ((a.v > v) != (b.v > v)) us.push_back(a.u + (v - a.v) * (b.u - a.u) / (b.v - a.v));
    }
    std::sort(us.begin(), us.end());
}

float outlineTop(const std::vector<BPt>& p, float u) {
    float best = -1e9f;
    size_t n = p.size();
    if (n < 3) return best;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const BPt& a = p[i];
        const BPt& b = p[j];
        if ((a.u > u) != (b.u > u)) best = std::max(best, a.v + (u - a.u) * (b.v - a.v) / (b.u - a.u));
    }
    return best;
}

void outlineBounds(const std::vector<BPt>& p, float& u0, float& u1, float& v0, float& v1) {
    u0 = v0 = 1e9f;
    u1 = v1 = -1e9f;
    for (auto& q : p) {
        u0 = std::min(u0, q.u); u1 = std::max(u1, q.u);
        v0 = std::min(v0, q.v); v1 = std::max(v1, q.v);
    }
    if (p.empty()) u0 = u1 = v0 = v1 = 0;
}

float crossHalfW(const std::vector<BPt>& c, float v, int side) {
    if (c.empty()) return 0;
    if (c.size() == 1) return c[0].u;
    if (v < c.front().v || (v == c.front().v && side < 0)) return c.front().u;
    if (v > c.back().v || (v == c.back().v && side > 0)) return c.back().u;
    float best = -1;
    for (size_t i = 0; i + 1 < c.size(); i++) {
        const BPt& a = c[i];
        const BPt& b = c[i + 1];
        float dv = b.v - a.v;
        if (dv < 1e-6f) continue;
        bool ok = side < 0 ? (v > a.v && v <= b.v) : (side > 0 ? (v >= a.v && v < b.v) : (v >= a.v && v <= b.v));
        if (ok) best = std::max(best, a.u + (b.u - a.u) * (v - a.v) / dv);
    }
    if (best < 0)
        for (auto& q : c) if (std::fabs(q.v - v) < 1e-5f) best = std::max(best, q.u);
    return std::max(0.0f, best);
}

void fixBody(Body& b) {
    int n = (int)b.side.size();
    if (n >= 3 && outlineArea(b.side) < 0) { // keep it counter-clockwise, each plate keeping its thickness
        std::vector<BPt> q(n);
        for (int k = 0; k < n; k++) {
            q[k] = b.side[n - 1 - k];
            q[k].t = b.side[(n - 2 - k + n) % n].t;
        }
        b.side = q;
    }
    float u0, u1, v0, v1;
    outlineBounds(b.side, u0, u1, v0, v1);
    if (b.cross.size() < 2) {
        float w = b.cross.empty() ? 0.8f : b.cross[0].u, t = b.cross.empty() ? 15.0f : b.cross[0].t;
        b.cross = {{w, v0, t}, {w, v1, 0}};
    }
    b.cross.front().v = v0;
    b.cross.back().v = v1;
    for (size_t i = 1; i + 1 < b.cross.size(); i++) b.cross[i].v = std::clamp(b.cross[i].v, b.cross[i - 1].v, v1);
    for (auto& q : b.cross) q.u = std::max(0.05f, q.u);
}

// ---------------------------------------------------------------- the simple numbers -> outlines
void shapeFromParams(Blueprint& b, float trackW) {
    float zB = BP_CLEAR, zF = zB + b.lowH, zR = zF + b.upH;
    float xN = b.len * 0.5f, xT = -xN;
    float xRF = xN - b.upH * tanD(b.aUFP), xRR = xT + b.upH * tanD(b.aRear);
    float xBF = xN - b.lowH * tanD(b.aLFP), xBR = xT + b.lowH * tanD(b.aRearL);
    if (xRF - xRR < 0.3f) { float m = (xRF + xRR) * 0.5f; xRF = m + 0.15f; xRR = m - 0.15f; }
    if (xBF - xBR < 0.3f) { float m = (xBF + xBR) * 0.5f; xBF = m + 0.15f; xBR = m - 0.15f; }
    const float* t = b.thick;
    b.hull.side = {{xBR, zB, t[PL_FLOOR]}, {xBF, zB, t[PL_LFP]}, {xN, zF, t[PL_UFP]},
                   {xRF, zR, t[PL_ROOF]},  {xRR, zR, t[PL_REAR]}, {xT, zF, t[PL_REAR_L]}};
    float W = b.wid + 2 * trackW;
    float wRoof = std::max(0.3f, W - 2 * b.upH * tanD(b.aSide));
    b.hull.cross = {{b.wid * 0.5f, zB, t[PL_SIDE_L]}, {b.wid * 0.5f, zF, t[PL_FLOOR]}, {W * 0.5f, zF, t[PL_SIDE]}, {wRoof * 0.5f, zR, 0}};
    b.trackH = zF;
    float hl = b.tLen * 0.5f, h = b.tH;
    float fT = hl - h * tanD(b.aTF), rT = -hl + h * tanD(b.aTR);
    if (fT - rT < 0.2f) { float m = (fT + rT) * 0.5f; fT = m + 0.1f; rT = m - 0.1f; }
    b.tur.side = {{-hl, 0, 0}, {hl, 0, t[PL_TF]}, {fT, h, t[PL_TROOF]}, {rT, h, t[PL_TR]}};
    float tw = b.tWid * 0.5f;
    b.tur.cross = {{tw, 0, t[PL_TS]}, {std::max(0.08f, tw - h * tanD(b.aTS)), h, 0}};
    fixBody(b.hull);
    fixBody(b.tur);
}

// ---------------------------------------------------------------- hull shape
HullShape hullShape(const Design& d) {
    HullShape s;
    const Blueprint& bp = d.bp;
    s.trackW = d.kind == DK_HALFTRACK ? 0.28f : trackWidthM(d.tracks);
    float trackH = bp.trackH;
    if (bp.hull.side.size() < 3 || bp.hull.cross.size() < 2) {
        Blueprint tmp = bp;
        shapeFromParams(tmp, s.trackW);
        s.hull = tmp.hull;
        s.tur = tmp.tur;
        trackH = tmp.trackH;
    } else {
        s.hull = bp.hull;
        s.tur = bp.tur;
    }
    float u0, u1, v0, v1;
    outlineBounds(s.hull.side, u0, u1, v0, v1);
    s.x0 = u0; s.x1 = u1; s.zB = v0; s.zR = v1;
    s.zF = std::clamp(trackH, v0 + 0.05f, std::max(v0 + 0.05f, v1));
    s.openTop = bp.openTop;
    // the tracks run just outside the hull below the track top
    float in = std::max(crossHalfW(s.hull.cross, s.zB, 1), crossHalfW(s.hull.cross, s.zF, -1));
    float widest = 0;
    for (auto& q : s.hull.cross) {
        if (q.v > s.zB && q.v < s.zF) in = std::max(in, q.u);
        widest = std::max(widest, q.u);
    }
    s.trackIn = in + 0.02f;
    s.W = 2 * std::max(s.trackIn + s.trackW, widest);
    // ... and as far forward / back as the lower hull reaches
    std::vector<float> zs = {s.zB + 0.002f, s.zF - 0.002f};
    for (auto& q : s.hull.side) if (q.v > s.zB && q.v < s.zF) zs.push_back(q.v);
    s.xN = -1e9f; s.xT = 1e9f;
    std::vector<float> us;
    for (float z : zs) {
        outlineSpans(s.hull.side, z, us);
        if (us.empty()) continue;
        s.xN = std::max(s.xN, us.back());
        s.xT = std::min(s.xT, us.front());
    }
    if (s.xN < s.xT) { s.xN = u1; s.xT = u0; }
    // turret
    s.turret = d.kind != DK_ATGUN && bp.turret != TB_NONE && s.tur.side.size() >= 3 && s.tur.cross.size() >= 2;
    s.cast = bp.turret == TB_CAST;
    s.tx = bp.tx;
    float top = outlineTop(s.hull.side, bp.tx);
    s.tz0 = top > -1e8f ? top : s.zR;
    if (s.turret) {
        float a0, a1, b0, b1;
        outlineBounds(s.tur.side, a0, a1, b0, b1);
        s.tx0 = s.tx + a0;
        s.tx1 = s.tx + a1;
        s.tH = std::max(0.05f, b1);
        s.tz1 = s.tz0 + s.tH;
        s.tw = 0;
        for (auto& q : s.tur.cross) s.tw = std::max(s.tw, q.u);
        outlineSpans(s.tur.side, 0.01f, us);
        float f0 = us.empty() ? 0 : us.back(), r0 = us.empty() ? 0 : us.front();
        float hw0 = crossHalfW(s.tur.cross, 0.01f, 1);
        s.ring = std::max(0.0f, 2 * std::min({f0, -r0, hw0}) - 0.1f);
    } else {
        s.tx0 = s.tx1 = s.tx;
        s.tz1 = s.tz0;
    }
    return s;
}

static float spanEnd(const std::vector<BPt>& p, float v, bool front) {
    static thread_local std::vector<float> us;
    outlineSpans(p, v, us);
    if (us.empty()) return 0;
    return front ? us.back() : us.front();
}
float HullShape::frontAt(float z) const { return spanEnd(hull.side, std::clamp(z, zB + 1e-4f, zR - 1e-4f), true); }
float HullShape::rearAt(float z) const { return spanEnd(hull.side, std::clamp(z, zB + 1e-4f, zR - 1e-4f), false); }
float HullShape::halfWAt(float z) const { return crossHalfW(hull.cross, std::clamp(z, zB, zR), 0); }
float HullShape::topAt(float x) const {
    float t = outlineTop(hull.side, x);
    return t > -1e8f ? t : zB;
}
float HullShape::tFrontAt(float h) const { return spanEnd(tur.side, std::clamp(h, 1e-4f, tH - 1e-4f), true); }
float HullShape::tRearAt(float h) const { return spanEnd(tur.side, std::clamp(h, 1e-4f, tH - 1e-4f), false); }
float HullShape::tHalfWAt(float h) const { return crossHalfW(tur.cross, std::clamp(h, 0.0f, tH), 0); }

static bool nearOutline(const std::vector<BPt>& p, float u, float v, float e) {
    size_t n = p.size();
    for (size_t i = 0; i < n; i++) {
        const BPt& a = p[i];
        const BPt& b = p[(i + 1) % n];
        if (ptSeg(u, v, a.u, a.v, b.u, b.v) <= e) return true;
    }
    return false;
}

bool HullShape::inHull(float x, float y, float z) const {
    const float e = 0.005f;
    if (z < zB - e || z > zR + e) return false;
    float zc = std::clamp(z, zB, zR);
    if (std::fabs(y) > crossHalfW(hull.cross, zc, 0) + e) return false;
    return inOutline(hull.side, x, zc) || nearOutline(hull.side, x, zc, e);
}

bool HullShape::inTurret(float x, float y, float z) const {
    const float e = 0.005f;
    if (!turret) return false;
    float lx = x - tx, h = z - tz0;
    if (h < -0.02f || h > tH + e) return false;
    float hc = std::clamp(h, 1e-4f, tH - 1e-4f);
    float hw = crossHalfW(tur.cross, hc, 0);
    if (std::fabs(y) > hw + e) return false;
    if (!inOutline(tur.side, lx, hc) && !nearOutline(tur.side, lx, hc, e)) return false;
    if (cast) { // rounded corners
        float f = tFrontAt(hc), r = tRearAt(hc);
        float hl = std::max(0.05f, (f - r) * 0.5f), w = std::max(0.05f, hw);
        float u = (lx - (f + r) * 0.5f) / hl, v = y / w;
        if (u * u * u * u + v * v * v * v > 1.08f) return false;
    }
    return true;
}

// ---------------------------------------------------------------- plates
static bool insideTri(const BPt& p, const BPt& a, const BPt& b, const BPt& c) {
    return orient(a.u, a.v, b.u, b.v, p.u, p.v) > 0 && orient(b.u, b.v, c.u, c.v, p.u, p.v) > 0 && orient(c.u, c.v, a.u, a.v, p.u, p.v) > 0;
}
// ear clipping of a counter-clockwise outline into triangles (corner indices)
static void earClip(const std::vector<BPt>& p, std::vector<int>& tris) {
    tris.clear();
    std::vector<int> idx(p.size());
    std::iota(idx.begin(), idx.end(), 0);
    int guard = 0;
    while (idx.size() > 3 && guard++ < 2000) {
        bool cut = false;
        size_t m = idx.size();
        for (size_t k = 0; k < m; k++) {
            int i0 = idx[(k + m - 1) % m], i1 = idx[k], i2 = idx[(k + 1) % m];
            const BPt& a = p[i0];
            const BPt& b = p[i1];
            const BPt& c = p[i2];
            float o = orient(a.u, a.v, b.u, b.v, c.u, c.v);
            if (std::fabs(o) < 1e-7f) { idx.erase(idx.begin() + k); cut = true; break; } // a straight corner
            if (o < 0) continue; // reflex
            bool blocked = false;
            for (int j : idx)
                if (j != i0 && j != i1 && j != i2 && insideTri(p[j], a, b, c)) { blocked = true; break; }
            if (blocked) continue;
            tris.push_back(i0); tris.push_back(i1); tris.push_back(i2);
            idx.erase(idx.begin() + k);
            cut = true;
            break;
        }
        if (!cut) break;
    }
    if (idx.size() >= 3)
        for (size_t k = 1; k + 1 < idx.size(); k++) { tris.push_back(idx[0]); tris.push_back(idx[k]); tris.push_back(idx[k + 1]); }
}

static void pushTri(std::vector<float>& t, float ax, float ay, float az, float bx, float by, float bz, float cx, float cy, float cz) {
    float v[9] = {ax, ay, az, bx, by, bz, cx, cy, cz};
    t.insert(t.end(), v, v + 9);
}
static void pushQuad(std::vector<float>& t, const float* a, const float* b, const float* c, const float* d) {
    pushTri(t, a[0], a[1], a[2], b[0], b[1], b[2], c[0], c[1], c[2]);
    pushTri(t, a[0], a[1], a[2], c[0], c[1], c[2], d[0], d[1], d[2]);
}

// clip a convex polygon (u,v) to lo <= v <= hi
static void clipBand(std::vector<std::pair<float, float>>& poly, float lo, float hi) {
    for (int pass = 0; pass < 2; pass++) {
        std::vector<std::pair<float, float>> out;
        size_t n = poly.size();
        for (size_t i = 0; i < n; i++) {
            auto A = poly[i], B = poly[(i + 1) % n];
            float da = pass == 0 ? A.second - lo : hi - A.second;
            float db = pass == 0 ? B.second - lo : hi - B.second;
            if (da >= 0) out.push_back(A);
            if ((da >= 0) != (db >= 0)) {
                float k = da / (da - db);
                out.push_back({A.first + (B.first - A.first) * k, A.second + (B.second - A.second) * k});
            }
        }
        poly.swap(out);
        if (poly.size() < 3) { poly.clear(); return; }
    }
}

void bodyPlates(const Body& b, bool openTop, float topV, std::vector<PlateGeo>& out) {
    out.clear();
    const auto& P = b.side;
    const auto& C = b.cross;
    int n = (int)P.size();
    if (n < 3) return;
    float u0, u1, v0, v1;
    outlineBounds(P, u0, u1, v0, v1);
    // ---- the outline's edges: front, rear, roof and floor plates, as wide as the cross-section
    for (int i = 0; i < n; i++) {
        const BPt& a = P[i];
        const BPt& c = P[(i + 1) % n];
        PlateGeo g;
        g.prof = 0; g.idx = i; g.t = a.t;
        float dx = c.u - a.u, dz = c.v - a.v, L = std::hypot(dx, dz);
        if (L < 1e-5f) continue;
        g.nx = dz / L; g.nz = -dx / L;
        g.slope = std::asin(std::min(1.0f, std::fabs(g.nz))) * 180 / PI_F;
        g.cz = (a.v + c.v) * 0.5f;
        if (std::fabs(dz) < 1e-4f) {
            float w = crossHalfW(C, a.v, g.nz < 0 ? 1 : -1);
            float A[3] = {a.u, -w, a.v}, B[3] = {c.u, -w, a.v}, Cc[3] = {c.u, w, a.v}, D[3] = {a.u, w, a.v};
            pushQuad(g.tri, A, B, Cc, D);
            g.area = L * 2 * w;
            g.open = openTop && g.nz > 0.95f && a.v >= topV - 0.02f;
        } else {
            float lo = std::min(a.v, c.v), hi = std::max(a.v, c.v);
            std::vector<float> zs = {lo, hi};
            for (auto& q : C) if (q.v > lo + 1e-5f && q.v < hi - 1e-5f) zs.push_back(q.v);
            std::sort(zs.begin(), zs.end());
            zs.erase(std::unique(zs.begin(), zs.end()), zs.end());
            for (size_t k = 0; k + 1 < zs.size(); k++) {
                float za = zs[k], zb = zs[k + 1];
                float wa = crossHalfW(C, za, 1), wb = crossHalfW(C, zb, -1);
                float xa = a.u + dx * (za - a.v) / dz, xb = a.u + dx * (zb - a.v) / dz;
                float A[3] = {xa, -wa, za}, B[3] = {xa, wa, za}, Cc[3] = {xb, wb, zb}, D[3] = {xb, -wb, zb};
                pushQuad(g.tri, A, B, Cc, D);
                g.area += (zb - za) / std::fabs(dz) * L * (wa + wb);
            }
        }
        out.push_back(std::move(g));
    }
    // ---- the cross-section's segments: side plates (and ledges), the outline laid onto them
    std::vector<int> tris;
    earClip(P, tris);
    std::vector<float> us;
    for (int i = 0; i + 1 < (int)C.size(); i++) {
        const BPt& a = C[i];
        const BPt& c = C[i + 1];
        float dy = c.u - a.u, dz = c.v - a.v, L = std::hypot(dy, dz);
        if (L < 1e-5f) continue;
        PlateGeo g;
        g.prof = 1; g.idx = i; g.t = a.t;
        g.cz = (a.v + c.v) * 0.5f;
        if (dz < 1e-4f) { // a step: the underside of a wider part above, or a ledge on top of a wider part below
            if (a.v <= v0 + 1e-4f || a.v >= v1 - 1e-4f) continue; // lies in the floor / roof
            bool down = dy > 0;
            g.nz = down ? -1.0f : 1.0f;
            g.slope = 90;
            outlineSpans(P, a.v + (down ? 1e-4f : -1e-4f), us);
            float ya = std::min(a.u, c.u), yb = std::max(a.u, c.u);
            for (size_t k = 0; k + 1 < us.size(); k += 2) {
                float A[3] = {us[k], ya, a.v}, B[3] = {us[k + 1], ya, a.v}, Cc[3] = {us[k + 1], yb, a.v}, D[3] = {us[k], yb, a.v};
                pushQuad(g.tri, A, B, Cc, D);
                g.area += (us[k + 1] - us[k]) * (yb - ya);
            }
            g.open = openTop && !down && a.v >= topV - 0.02f;
        } else {
            g.ny = dz / L; g.nz = -dy / L;
            g.slope = std::asin(std::min(1.0f, std::fabs(g.nz))) * 180 / PI_F;
            float axz = 0;
            for (size_t k = 0; k + 2 < tris.size(); k += 3) {
                std::vector<std::pair<float, float>> poly = {{P[tris[k]].u, P[tris[k]].v}, {P[tris[k + 1]].u, P[tris[k + 1]].v}, {P[tris[k + 2]].u, P[tris[k + 2]].v}};
                clipBand(poly, a.v, c.v);
                for (size_t m = 1; m + 1 < poly.size(); m++) {
                    float pu[3] = {poly[0].first, poly[m].first, poly[m + 1].first};
                    float pv[3] = {poly[0].second, poly[m].second, poly[m + 1].second};
                    float py[3];
                    for (int q = 0; q < 3; q++) py[q] = a.u + dy * (pv[q] - a.v) / dz;
                    pushTri(g.tri, pu[0], py[0], pv[0], pu[1], py[1], pv[1], pu[2], py[2], pv[2]);
                    axz += std::fabs(orient(pu[0], pv[0], pu[1], pv[1], pu[2], pv[2])) * 0.5f;
                }
            }
            g.area = axz / std::max(0.05f, g.ny);
        }
        if (!g.tri.empty()) out.push_back(std::move(g));
    }
}

int plateRole(const PlateGeo& g, bool turret, float zF) {
    if (turret) {
        if (std::fabs(g.nz) > 0.97f) return PL_TROOF;
        if (g.prof == 1) return PL_TS;
        return g.nx >= 0 ? PL_TF : PL_TR;
    }
    if (g.nz > 0.97f) return PL_ROOF;
    if (g.nz < -0.97f) return PL_FLOOR;
    bool up = g.cz >= zF - 0.02f;
    if (g.prof == 1) return up ? PL_SIDE : PL_SIDE_L;
    if (g.nx >= 0) return up ? PL_UFP : PL_LFP;
    return up ? PL_REAR : PL_REAR_L;
}

static const char* roleName(int role, const PlateGeo& g, bool turret) {
    if (turret && role == PL_TROOF && g.nz < 0) return tr("Turret floor");
    if (!turret && role == PL_FLOOR && g.prof == 1) return tr("Sponson floor");
    if (!turret && role == PL_ROOF && g.prof == 1) return tr("Ledge");
    return plateName(role);
}

void bodyPlateNames(const std::vector<PlateGeo>& P, bool turret, float zF, std::vector<std::string>& out) {
    size_t n = P.size();
    out.assign(n, std::string());
    std::vector<std::string> base(n);
    for (size_t i = 0; i < n; i++) base[i] = roleName(plateRole(P[i], turret, zF), P[i], turret);
    for (size_t i = 0; i < n; i++) {
        int nth = 0, count = 0;
        for (size_t j = 0; j < n; j++) {
            if (base[j] != base[i]) continue;
            count++;
            if (j == i) nth = count;
        }
        out[i] = count > 1 ? base[i] + " " + std::to_string(nth) : base[i];
    }
}

std::string bodyPlateName(const Blueprint& bp, int body, int prof, int idx, float zF) {
    std::vector<PlateGeo> P;
    bodyPlates(body == 0 ? bp.hull : bp.tur, false, 0, P);
    std::vector<std::string> names;
    bodyPlateNames(P, body == 1, zF, names);
    for (size_t i = 0; i < P.size(); i++)
        if (P[i].prof == prof && P[i].idx == idx) return names[i];
    return tr("Plate");
}

void setRoleThick(Design& d, int role, float mm) {
    HullShape s = hullShape(d);
    if (d.bp.hull.side.size() < 3) { d.bp.hull = s.hull; d.bp.tur = s.tur; }
    for (int body = 0; body < 2; body++) {
        Body& B = body == 0 ? d.bp.hull : d.bp.tur;
        std::vector<PlateGeo> P;
        bodyPlates(B, false, 0, P);
        for (auto& g : P) {
            if (plateRole(g, body == 1, s.zF) != role) continue;
            if (g.prof == 0) B.side[g.idx].t = mm;
            else B.cross[g.idx].t = mm;
        }
    }
}

float plateWork(float a) {
    if (a <= 3 || a >= 85) return 0; // upright or lying flat: plain rolled plate, square edges
    float s = std::sin(rad(std::min(a, 70.0f)));
    if (a > 75) s *= (85 - a) / 10;
    return s;
}

// ---------------------------------------------------------------- road wheels
float wheelRadius(int style, float trackH) {
    static const float k[WHEEL_TYPES] = {0.22f, 0.44f, 0.34f, 0.40f, 0.45f}; // bogie pairs, big Christie, plain, interleaved, tyre
    return k[std::clamp(style, 0, WHEEL_TYPES - 1)] * trackH;
}

void autoWheelX(int style, int n, float xa, float xb, float trackH, std::vector<float>& out) {
    out.clear();
    if (n <= 0) return;
    float len = xb - xa, xm = (xa + xb) * 0.5f;
    if (n == 1) { out.push_back(xm); return; }
    if (style == WS_BOGIE) {
        int pairs = (n + 1) / 2;
        float r = wheelRadius(style, trackH);
        for (int p = 0; p < pairs; p++) {
            float cx = xm + (pairs > 1 ? (-0.33f + 0.66f * p / (pairs - 1)) : 0.0f) * len;
            if (2 * p + 1 < n) { out.push_back(cx - r * 1.12f); out.push_back(cx + r * 1.12f); }
            else out.push_back(cx);
        }
        return;
    }
    float a = style == WS_CHRISTIE ? 0.37f : (style == WS_INTERLEAVED ? 0.38f : 0.35f);
    for (int i = 0; i < n; i++) out.push_back(xm + (-a + 2 * a * i / (n - 1)) * len);
}

void wheelPositions(const Design& d, const HullShape& s, std::vector<float>& out) {
    if (!d.wheelX.empty() && (int)d.wheelX.size() == d.roadWheels) { out = d.wheelX; return; }
    autoWheelX(std::min(d.wheelStyle, (int)WS_INTERLEAVED), d.roadWheels, s.xT, s.xN, s.zF, out);
}

// ---------------------------------------------------------------- meshes and armour faces
static void castMesh(const Body& b, float k, std::vector<float>& tri) {
    float u0, u1, v0, v1;
    outlineBounds(b.side, u0, u1, v0, v1);
    std::vector<float> lv;
    for (auto& q : b.side) lv.push_back(q.v);
    for (auto& q : b.cross) lv.push_back(q.v);
    for (float& v : lv) v = std::clamp(v, v0, v1);
    std::sort(lv.begin(), lv.end());
    lv.erase(std::unique(lv.begin(), lv.end(), [](float a, float c) { return std::fabs(a - c) < 1e-4f; }), lv.end());
    const int N = 20;
    std::vector<float> us;
    auto ring = [&](float v, int side, float* xs, float* ys) {
        float vv = std::clamp(v + side * 2e-4f, v0 + 1e-4f, v1 - 1e-4f);
        outlineSpans(b.side, vv, us);
        float f = us.empty() ? 0 : us.back(), r = us.empty() ? 0 : us.front();
        float hw = crossHalfW(b.cross, v, side), xm = (f + r) * 0.5f;
        for (int i = 0; i < N; i++) {
            float t = (i + 0.5f) * 2 * PI_F / N, c = std::cos(t), s = std::sin(t);
            float pc = std::pow(std::fabs(c), 0.55f) * (c < 0 ? -1 : 1), ps = std::pow(std::fabs(s), 0.55f) * (s < 0 ? -1 : 1);
            xs[i] = (xm + pc * (c > 0 ? f - xm : xm - r)) * k;
            ys[i] = ps * hw * k;
        }
    };
    float ax[N], ay[N], bx[N], by[N];
    for (size_t l = 0; l + 1 < lv.size(); l++) {
        float za = lv[l], zb = lv[l + 1];
        ring(za, 1, ax, ay);
        ring(zb, -1, bx, by);
        for (int i = 0; i < N; i++) {
            int j = (i + 1) % N;
            float A[3] = {ax[i], ay[i], za * k}, B[3] = {ax[j], ay[j], za * k}, C[3] = {bx[j], by[j], zb * k}, D[3] = {bx[i], by[i], zb * k};
            pushQuad(tri, A, B, C, D);
        }
        if (l == 0)
            for (int i = 1; i + 1 < N; i++) pushTri(tri, ax[0], ay[0], za * k, ax[i], ay[i], za * k, ax[i + 1], ay[i + 1], za * k);
        if (l + 2 == lv.size())
            for (int i = 1; i + 1 < N; i++) pushTri(tri, bx[0], by[0], zb * k, bx[i], by[i], zb * k, bx[i + 1], by[i + 1], zb * k);
    }
}

std::shared_ptr<const BodyMesh> buildBodyMesh(const Design& d, const HullShape& s) {
    auto m = std::make_shared<BodyMesh>();
    m->S = s;
    const float T = 1.0f / M_PER_TILE;
    std::vector<PlateGeo> P;
    bodyPlates(s.hull, s.openTop, s.zR, P);
    for (auto& g : P) {
        std::vector<float>& dst = g.open ? m->open : m->hull;
        // triangles are stored as x,y,z triples: rebuild them, mirroring y for the far side plate
        for (int mirror = 0; mirror < (g.prof == 1 ? 2 : 1); mirror++)
            for (size_t i = 0; i + 2 < g.tri.size(); i += 3) {
                dst.push_back(g.tri[i] * T);
                dst.push_back(g.tri[i + 1] * (mirror ? -T : T));
                dst.push_back((g.tri[i + 2] - (g.open ? 0.01f : 0.0f)) * T);
            }
    }
    if (s.turret) {
        if (s.cast) castMesh(s.tur, T, m->tur);
        else {
            bodyPlates(s.tur, false, 0, P);
            for (auto& g : P)
                for (int mirror = 0; mirror < (g.prof == 1 ? 2 : 1); mirror++)
                    for (size_t i = 0; i + 2 < g.tri.size(); i += 3) {
                        m->tur.push_back(g.tri[i] * T);
                        m->tur.push_back(g.tri[i + 1] * (mirror ? -T : T));
                        m->tur.push_back(g.tri[i + 2] * T);
                    }
        }
    }
    float br[6];
    if (breechBox(d, br)) {
        float zc = (br[4] + br[5]) * 0.5f;
        if (s.turret) { m->gunX = (br[1] - s.tx) * T; m->gunZ = (zc - s.tz0) * T; }
        else { m->gunX = br[1] * T; m->gunZ = zc * T; }
    }
    return m;
}

void buildArmorFaces(const Design& d, const HullShape& s, std::vector<ArmorFace>& out) {
    out.clear();
    std::vector<PlateGeo> P;
    for (int body = 0; body < 2; body++) {
        if (body == 1 && !s.turret) break;
        bodyPlates(body == 0 ? s.hull : s.tur, body == 0 && s.openTop, s.zR, P);
        float k = body == 1 && s.cast ? 0.92f : 1.0f; // cast steel is a little weaker than rolled plate
        float dz = body == 1 ? s.tz0 : 0.0f;
        for (auto& g : P) {
            if (g.open) continue;
            for (int mirror = 0; mirror < (g.prof == 1 ? 2 : 1); mirror++) {
                ArmorFace f;
                f.nx = g.nx; f.ny = mirror ? -g.ny : g.ny; f.nz = g.nz;
                f.area = g.area;
                f.t = g.t * k;
                f.turret = body == 1;
                f.low = body == 0 && g.prof == 1 && std::fabs(g.ny) > 0.5f && g.cz < s.zF - 0.03f;
                f.tri.reserve(g.tri.size());
                for (size_t i = 0; i + 2 < g.tri.size(); i += 3) {
                    f.tri.push_back(g.tri[i]);
                    f.tri.push_back(mirror ? -g.tri[i + 1] : g.tri[i + 1]);
                    f.tri.push_back(g.tri[i + 2] + dz);
                }
                out.push_back(std::move(f));
            }
        }
    }
    (void)d;
}
