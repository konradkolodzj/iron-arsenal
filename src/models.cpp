// 3D models. Every mesh is built in a local frame (lx forward, ly left, lz up, units = tiles).
// Scale: 1 tile is about 4.5 m, so a Panzer III is ~1.2 tiles long and a man ~0.4 tiles tall.
#include "models.h"

#include <algorithm>
#include <cmath>

// ------------------------------------------------------------------ materials
static ModelFx g_fx;

static Color lerpCol(Color a, Color b, float t) {
    return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}
// apply the current hit flash / charring to a material colour
static Color M(Color c) {
    if (g_fx.burnt > 0) c = lerpCol(c, Color(0.13f, 0.12f, 0.11f, c.a), g_fx.burnt * 0.85f);
    if (g_fx.hit > 0) c = lerpCol(c, Color(1, 1, 1, c.a), g_fx.hit * 0.6f);
    c.a *= g_fx.alpha;
    return c;
}
static int paintTex(int p) { return p == PT_DUNKELGELB ? TX_CAMO_DE : (p == PT_GREEN ? TX_GREEN_SU : TX_GREY_DE); }

static const float GLEN[6] = {0.2f, 0.36f, 0.5f, 0.36f, 0.78f, 1.0f};
static const float GRAD[6] = {0.009f, 0.014f, 0.018f, 0.027f, 0.022f, 0.026f};
float gunLength(int tier) { return GLEN[std::clamp(tier, 0, 5)]; }

// ------------------------------------------------------------------ helpers
static void litQuad(Iso& iso, const P3* w, const float* uv, Color c, int tex) {
    P3 n = norm3(cross3(w[1] - w[0], w[2] - w[0]));
    if (dot3(n, P3{1, 1, 1}) < 0) n = n * -1.0f;
    Color s = c * shadeFor(n);
    s.a = c.a;
    V2 p[4];
    for (int i = 0; i < 4; i++) p[i] = iso.cam.toScreen(w[i].x, w[i].y, w[i].z);
    iso.b.quadT(tex, p[0], p[1], p[2], p[3], uv, s);
}

// side profile (lx,lz) whose half-width varies linearly with height: w0 at z0, w1 at z1.
// Gives sloped side plates; the two side faces are the caps.
static void solidY(Iso& iso, const Xf& f, const float* prof, int n, float z0, float z1, float w0, float w1, Color c, int tex) {
    P3 a[24], b[24];
    n = std::min(n, 24);
    for (int i = 0; i < n; i++) {
        float z = prof[i * 2 + 1];
        float t = z1 > z0 ? std::clamp((z - z0) / (z1 - z0), 0.0f, 1.0f) : 0.0f;
        float w = w0 + (w1 - w0) * t;
        a[i] = {prof[i * 2], w, z};
        b[i] = {prof[i * 2], -w, z};
    }
    iso.loft(f, a, b, n, c, tex, true, true);
}

// closed track band around a side profile, texture scrolling with the distance driven
static void trackBand(Iso& iso, const Xf& f, const float* prof, int n, float y0, float y1, float phase, Color c) {
    float s = 0;
    const float K = 3.6f; // link texture repeats per tile of track
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float ax = prof[i * 2], az = prof[i * 2 + 1], bx = prof[j * 2], bz = prof[j * 2 + 1];
        float len = std::hypot(bx - ax, bz - az);
        P3 w[4] = {f(ax, y0, az), f(bx, y0, bz), f(bx, y1, bz), f(ax, y1, az)};
        float u0 = (s + phase) * K, u1 = (s + len + phase) * K;
        float uv[8] = {u0, 0, u1, 0, u1, 1, u0, 1};
        litQuad(iso, w, uv, c, TX_TRACK);
        s += len;
    }
}

// flat polygon in the local plane y = yc, points given as (lx,lz)
static void plateY(Iso& iso, const Xf& f, const float* pts, int n, float yc, Color c, int tex = TX_WHITE) {
    P3 loc[16], w[16];
    n = std::min(n, 16);
    for (int i = 0; i < n; i++) {
        loc[i] = {pts[i * 2], yc, pts[i * 2 + 1]};
        w[i] = f(loc[i]);
    }
    iso.face(w, n, c, tex, loc);
}

// disc facing ±y (wheel hubs), optionally with spokes turned by rot
static void discY(Iso& iso, const Xf& f, float x, float z, float yc, float r, int segs, Color c, int tex = TX_WHITE) {
    P3 loc[16], w[16];
    segs = std::clamp(segs, 3, 16);
    for (int i = 0; i < segs; i++) {
        float t = (i + 0.5f) * 2 * PI_F / segs;
        loc[i] = {x + std::cos(t) * r, yc, z + std::sin(t) * r};
        w[i] = f(loc[i]);
    }
    iso.face(w, segs, c, tex, loc);
}

// road wheel between y0 (inner) and y1 (outer): rubber tyre, painted disc, dark hub
static void roadWheel(Iso& iso, const Xf& f, float x, float z, float y0, float y1, float r, Color paint, int ptex, bool detail) {
    iso.cyl(f, {x, y0, z}, {x, y1, z}, r, r, detail ? 10 : 7, M(Color(0.20f, 0.20f, 0.20f)), TX_RUBBER, true);
    if (!detail) return;
    float out = y1 > y0 ? 0.003f : -0.003f;
    discY(iso, f, x, z, y1 + out, r * 0.78f, 10, paint, ptex);
    discY(iso, f, x, z, y1 + out * 2, r * 0.28f, 6, M(Color(0.25f, 0.25f, 0.24f)));
}

static void barrel(Iso& iso, const Xf& f, float x0, float y, float z, int tier, float recoil, bool brake, Color pc, int pt, float scale = 1) {
    tier = std::clamp(tier, 0, 5);
    float L = GLEN[tier] * scale, r = GRAD[tier] * scale;
    float rx = x0 - recoil * 0.22f * L;
    iso.cyl(f, {rx - 0.03f * scale, y, z}, {rx + L * 0.3f, y, z}, r * 1.75f, r * 1.55f, 8, pc, pt);
    iso.cyl(f, {rx + L * 0.3f, y, z}, {rx + L, y, z}, r * 1.2f, r * 1.0f, 8, pc, pt);
    if (brake) iso.cyl(f, {rx + L - 0.004f, y, z}, {rx + L + 0.05f * scale, y, z}, r * 2.0f, r * 2.0f, 8, M(Color(0.3f, 0.3f, 0.29f)), TX_STEEL);
}

// German Balkenkreuz on a side plate (plane y = yc, outward sign `out`)
static void balkenkreuz(Iso& iso, const Xf& f, float x, float z, float yc, float out, float s) {
    Color white = M(Color(0.92f, 0.92f, 0.9f)), black = M(Color(0.06f, 0.06f, 0.06f));
    float b1[8] = {x - s, z - 0.3f * s, x + s, z - 0.3f * s, x + s, z + 0.3f * s, x - s, z + 0.3f * s};
    float b2[8] = {x - 0.3f * s, z - s, x + 0.3f * s, z - s, x + 0.3f * s, z + s, x - 0.3f * s, z + s};
    plateY(iso, f, b1, 4, yc + out * 0.003f, white);
    plateY(iso, f, b2, 4, yc + out * 0.003f, white);
    float s2 = s * 0.8f;
    float c1[8] = {x - s2, z - 0.13f * s, x + s2, z - 0.13f * s, x + s2, z + 0.13f * s, x - s2, z + 0.13f * s};
    float c2[8] = {x - 0.13f * s, z - s2, x + 0.13f * s, z - s2, x + 0.13f * s, z + s2, x - 0.13f * s, z + s2};
    plateY(iso, f, c1, 4, yc + out * 0.005f, black);
    plateY(iso, f, c2, 4, yc + out * 0.005f, black);
}

// ------------------------------------------------------------------ tracked running gear
static void runningGear(Iso& iso, const Look& L, const Xf& f, float phase, Color pc, int pt, bool detail,
                        float xa, float xb, float halfW, float tW, float tH, int wheels, int style, bool rollers, bool frontDrive,
                        const float* wx = nullptr, int nwx = 0, int nRollers = -1) {
    float len = xb - xa, xm = (xa + xb) * 0.5f;
    float tp[16] = {xm - 0.42f * len, 0.0f,        xm + 0.42f * len, 0.0f,        xb, 0.42f * tH,           xb - 0.03f * len, 0.82f * tH,
                    xm + 0.41f * len, tH,          xm - 0.43f * len, tH,          xa + 0.01f * len, 0.78f * tH, xa, 0.38f * tH};
    Color trackC = M(Color(0.40f, 0.38f, 0.36f));
    Color steel = M(Color(0.30f, 0.30f, 0.29f));
    for (int s = -1; s <= 1; s += 2) {
        float yo = s * (halfW - tW * 0.5f);
        float yIn = yo - s * tW * 0.5f, yOut = yo + s * tW * 0.5f;
        trackBand(iso, f, tp, 8, yIn, yOut, phase, trackC);
        plateY(iso, f, tp, 8, yIn, M(Color(0.12f, 0.12f, 0.12f))); // dark inside of the loop
        // wheels sit inside the track width
        float wy0 = yIn + s * 0.01f, wy1 = yOut - s * 0.004f;
        int n = std::max(2, wheels);
        float r;
        if (wx && nwx > 0) { // wheels where the designer put them
            static const float k[4] = {0.22f, 0.44f, 0.34f, 0.40f};
            r = tH * k[std::clamp(style, 0, 3)];
            float mid = (yIn + yOut) * 0.5f;
            for (int i = 0; i < nwx; i++) {
                if (style == WS_INTERLEAVED) {
                    bool outer = i % 2 == 0;
                    roadWheel(iso, f, wx[i], r + 0.012f, outer ? mid : wy0, outer ? wy1 : mid, r, pc, pt, detail && outer);
                } else roadWheel(iso, f, wx[i], r + 0.012f, wy0, wy1, r, pc, pt, detail);
                if (style == WS_BOGIE && i + 1 < nwx && i % 2 == 0 && wx[i + 1] - wx[i] < r * 3.2f) { // bogie bracket and leaf spring
                    float cx = (wx[i] + wx[i + 1]) * 0.5f, hl = (wx[i + 1] - wx[i]) * 0.5f;
                    iso.boxL(f, cx - hl * 1.15f, cx + hl * 1.15f, std::min(yIn, yOut) + 0.004f, std::max(yIn, yOut) - 0.004f,
                             r * 1.4f, r * 1.9f, steel, TX_STEEL);
                }
            }
            style = -1; // drawn
        }
        switch (style) {
        case -1: break;
            case WS_BOGIE: {
                r = tH * 0.26f;
                int pairs = std::max(1, n / 2);
                for (int p = 0; p < pairs; p++) {
                    float cx = xm + (pairs > 1 ? (-0.33f + 0.66f * p / (pairs - 1)) : 0.0f) * len;
                    for (int k = -1; k <= 1; k += 2) roadWheel(iso, f, cx + k * r * 1.12f, r + 0.012f, wy0, wy1, r, pc, pt, detail);
                    // bogie bracket and leaf spring
                    iso.boxL(f, cx - r * 1.3f, cx + r * 1.3f, std::min(yIn, yOut) + 0.004f, std::max(yIn, yOut) - 0.004f,
                             r * 1.4f, r * 1.9f, steel, TX_STEEL);
                }
                break;
            }
            case WS_CHRISTIE:
                r = tH * 0.44f;
                for (int i = 0; i < n; i++) roadWheel(iso, f, xm + (-0.37f + 0.72f * i / (n - 1)) * len, r + 0.012f, wy0, wy1, r, pc, pt, detail);
                break;
            case WS_INTERLEAVED: {
                r = tH * 0.40f;
                float mid = (yIn + yOut) * 0.5f;
                for (int i = 0; i < n; i++) {
                    float x = xm + (-0.38f + 0.74f * i / (n - 1)) * len;
                    bool outer = i % 2 == 0;
                    float a = outer ? mid : wy0, b = outer ? wy1 : mid;
                    roadWheel(iso, f, x, r + 0.012f, a, b, r, pc, pt, detail && outer);
                }
                break;
            }
            default:
                r = tH * 0.34f;
                for (int i = 0; i < n; i++) roadWheel(iso, f, xm + (-0.35f + 0.68f * i / (n - 1)) * len, r + 0.012f, wy0, wy1, r, pc, pt, detail);
                break;
        }
        if (rollers) {
            int nr = nRollers >= 0 ? std::max(1, nRollers) : (style == WS_BOGIE ? 4 : 3);
            for (int i = 0; i < nr; i++) {
                float x = nr > 1 ? xm + (-0.3f + 0.6f * i / (nr - 1)) * len : xm;
                iso.cyl(f, {x, wy0, tH - 0.032f}, {x, (wy0 + wy1) * 0.5f + s * 0.01f, tH - 0.032f}, 0.024f, 0.024f, 6, steel, TX_STEEL);
            }
        }
        // drive sprocket and idler
        float dx = frontDrive ? xb - 0.06f * len : xa + 0.06f * len;
        float ix = frontDrive ? xa + 0.06f * len : xb - 0.06f * len;
        float sr = tH * 0.3f;
        iso.cyl(f, {dx, wy0, 0.6f * tH}, {dx, wy1, 0.6f * tH}, sr, sr, 10, steel, TX_STEEL);
        if (detail) discY(iso, f, dx, 0.6f * tH, wy1 + s * 0.003f, sr * 0.6f, 8, pc, pt);
        iso.cyl(f, {ix, wy0, 0.55f * tH}, {ix, wy1, 0.55f * tH}, sr * 0.85f, sr * 0.85f, 8, steel, TX_STEEL);
        (void)L;
    }
}

// ------------------------------------------------------------------ running gear built in the bureau
// every wheel has its own type (road wheels of four kinds, rubber tyres); the track is optional and may cover
// only the road wheels (a half-track with tyres in front)
static void bpRunningGear(Iso& iso, const Look& L, const Xf& f, float phase, Color pc, int pt, bool detail, const HullShape& S) {
    const float T = 1.0f / M_PER_TILE;
    float tW = S.trackW * T, tH = S.zF * T, halfW = (S.trackIn + S.trackW) * T;
    float xa = L.trackX0, xb = L.trackX1;
    if (xb <= xa) { xa = S.xT * T; xb = S.xN * T; }
    float len = xb - xa, xm = (xa + xb) * 0.5f;
    Color trackC = M(Color(0.40f, 0.38f, 0.36f));
    Color steel = M(Color(0.30f, 0.30f, 0.29f));
    Color rubber = M(Color(0.08f, 0.08f, 0.08f));
    static const float k[WHEEL_TYPES] = {0.22f, 0.44f, 0.34f, 0.40f, 0.45f};
    // the track hugs the road wheels: its top just over the tallest one, at most the track run height
    float rmax = 0;
    for (int i = 0; i < L.nwx; i++) if (L.wt[i] != WS_TYRE) rmax = std::max(rmax, tH * k[std::clamp(L.wt[i], 0, WHEEL_TYPES - 1)]);
    float th = std::clamp(rmax * 2 + 0.03f, tH * 0.55f, tH);
    for (int s = -1; s <= 1; s += 2) {
        float yo = s * (halfW - tW * 0.5f);
        float yIn = yo - s * tW * 0.5f, yOut = yo + s * tW * 0.5f;
        if (L.tracked) {
            float tp[16] = {xm - 0.42f * len, 0.0f,        xm + 0.42f * len, 0.0f,        xb, 0.42f * th,           xb - 0.03f * len, 0.82f * th,
                            xm + 0.41f * len, th,          xm - 0.43f * len, th,          xa + 0.01f * len, 0.78f * th, xa, 0.38f * th};
            trackBand(iso, f, tp, 8, yIn, yOut, phase, trackC);
            plateY(iso, f, tp, 8, yIn, M(Color(0.12f, 0.12f, 0.12f)));
        }
        float wy0 = yIn + s * 0.01f, wy1 = yOut - s * 0.004f, mid = (yIn + yOut) * 0.5f;
        int inter = 0, bog = 0;
        for (int i = 0; i < L.nwx; i++) {
            int t = std::clamp(L.wt[i], 0, WHEEL_TYPES - 1);
            float r = tH * k[t], x = L.wx[i];
            if (t != WS_BOGIE) bog = 0;
            if (t == WS_TYRE) { // rubber tyre on the ground, painted rim and hub
                iso.cyl(f, {x, wy0, r}, {x, wy1 + s * 0.004f, r}, r, r, detail ? 12 : 8, rubber, TX_RUBBER, true);
                if (detail) {
                    float out = s * 0.004f;
                    discY(iso, f, x, r, wy1 + out * 2, r * 0.6f, 10, pc, pt);
                    discY(iso, f, x, r, wy1 + out * 3, r * 0.22f, 6, M(Color(0.25f, 0.25f, 0.24f)));
                }
                continue;
            }
            if (t == WS_INTERLEAVED) {
                bool outer = inter++ % 2 == 0;
                roadWheel(iso, f, x, r + 0.012f, outer ? mid : wy0, outer ? wy1 : mid, r, pc, pt, detail && outer);
            } else roadWheel(iso, f, x, r + 0.012f, wy0, wy1, r, pc, pt, detail);
            if (t == WS_BOGIE && bog++ % 2 == 0 && i + 1 < L.nwx && L.wt[i + 1] == WS_BOGIE && L.wx[i + 1] - x < r * 3.2f) { // bogie bracket and leaf spring
                float cx = (x + L.wx[i + 1]) * 0.5f, hl = (L.wx[i + 1] - x) * 0.5f;
                iso.boxL(f, cx - hl * 1.15f, cx + hl * 1.15f, std::min(yIn, yOut) + 0.004f, std::max(yIn, yOut) - 0.004f, r * 1.4f, r * 1.9f, steel, TX_STEEL);
            }
        }
        if (!L.tracked) continue;
        if (L.returnRollers) {
            int nr = std::max(1, L.rollers);
            for (int i = 0; i < nr; i++) {
                float x = nr > 1 ? xm + (-0.3f + 0.6f * i / (nr - 1)) * len : xm;
                iso.cyl(f, {x, wy0, th - 0.032f}, {x, (wy0 + wy1) * 0.5f + s * 0.01f, th - 0.032f}, 0.024f, 0.024f, 6, steel, TX_STEEL);
            }
        }
        float dx = L.frontDrive ? xb - 0.06f * len : xa + 0.06f * len;
        float ix = L.frontDrive ? xa + 0.06f * len : xb - 0.06f * len;
        float sr = th * 0.3f;
        iso.cyl(f, {dx, wy0, 0.6f * th}, {dx, wy1, 0.6f * th}, sr, sr, 10, steel, TX_STEEL);
        if (detail) discY(iso, f, dx, 0.6f * th, wy1 + s * 0.003f, sr * 0.6f, 8, pc, pt);
        iso.cyl(f, {ix, wy0, 0.55f * th}, {ix, wy1, 0.55f * th}, sr * 0.85f, sr * 0.85f, 8, steel, TX_STEEL);
    }
}

// a machine gun placed in the bureau: receiver, cooling jacket and barrel (x, y, z its centre in frame f)
static void mgModel(Iso& iso, const Xf& f, float x, float y, float z, bool detail) {
    const float T = 1.0f / M_PER_TILE;
    Color gunC = M(Color(0.13f, 0.13f, 0.13f));
    iso.boxL(f, x - 0.25f * T, x + 0.02f * T, y - 0.04f * T, y + 0.04f * T, z - 0.05f * T, z + 0.05f * T, gunC, TX_STEEL);
    iso.cyl(f, {x + 0.02f * T, y, z + 0.01f * T}, {x + 0.32f * T, y, z + 0.01f * T}, 0.028f * T, 0.028f * T, 6, gunC, TX_STEEL);
    iso.rod(f, {x + 0.3f * T, y, z + 0.01f * T}, {x + 0.52f * T, y, z + 0.01f * T}, 0.006f, gunC);
    if (detail) iso.boxL(f, x - 0.08f * T, x + 0.02f * T, y - 0.02f * T, y + 0.02f * T, z + 0.05f * T, z + 0.09f * T, gunC, TX_STEEL); // sight / feed cover
}

// ------------------------------------------------------------------ turrets
struct GunMount { float x, z; }; // barrel origin in the turret frame

static GunMount turretBody(Iso& iso, const Look& L, const Xf& tf, Color pc, int pt, bool detail) {
    float s = L.turretS;
    Color dark = M(Color(0.2f, 0.2f, 0.2f));
    GunMount g{0.2f * s, 0.07f * s};
    switch (L.turret) {
        case TS_BOX: {
            float fp[16] = {0.2f, 0.11f, 0.13f, 0.19f, -0.19f, 0.19f, -0.23f, 0.12f, -0.23f, -0.12f, -0.19f, -0.19f, 0.13f, -0.19f, 0.2f, -0.11f};
            for (float& v : fp) v *= s;
            float th = 0.15f * s;
            iso.frustum(tf, fp, 8, 0, th, 0.86f, pc, pt);
            iso.boxL(tf, 0.19f * s, 0.25f * s, -0.1f * s, 0.1f * s, 0.025f * s, 0.125f * s, pc, pt); // mantlet
            g = {0.25f * s, 0.075f * s};
            if (L.cupola) {
                iso.cyl(tf, {-0.14f * s, 0.05f * s, th - 0.01f}, {-0.14f * s, 0.05f * s, th + 0.045f * s}, 0.055f * s, 0.05f * s, 10, pc, pt);
                iso.dome(tf, -0.14f * s, 0.05f * s, th + 0.045f * s, 0.045f * s, 0.045f * s, 0.012f, 8, pc, pt);
            }
            if (s > 0.9f && L.faction == F_GERMANY) // stowage bin on the turret rear
                iso.boxL(tf, -0.34f * s, -0.22f * s, -0.15f * s, 0.15f * s, 0.02f * s, 0.11f * s, pc, pt);
            if (detail) { // side hatches / vision ports
                iso.boxL(tf, -0.02f * s, 0.06f * s, 0.17f * s, 0.185f * s, 0.03f * s, 0.11f * s, M(Color(0.5f, 0.5f, 0.48f)), pt);
                iso.boxL(tf, -0.02f * s, 0.06f * s, -0.185f * s, -0.17f * s, 0.03f * s, 0.11f * s, M(Color(0.5f, 0.5f, 0.48f)), pt);
            }
            break;
        }
        case TS_BIG_BOX: {
            float fp[16] = {0.21f, 0.2f, -0.12f, 0.23f, -0.22f, 0.17f, -0.25f, 0.06f, -0.25f, -0.06f, -0.22f, -0.17f, -0.12f, -0.23f, 0.21f, -0.2f};
            for (float& v : fp) v *= s;
            float th = 0.14f * s;
            iso.frustum(tf, fp, 8, 0, th, 0.97f, pc, pt);
            iso.boxL(tf, 0.2f * s, 0.285f * s, -0.15f * s, 0.15f * s, 0.01f * s, 0.13f * s, pc, pt);
            g = {0.28f * s, 0.07f * s};
            iso.cyl(tf, {-0.1f * s, 0.11f * s, th - 0.01f}, {-0.1f * s, 0.11f * s, th + 0.045f * s}, 0.055f * s, 0.05f * s, 10, pc, pt);
            iso.dome(tf, -0.1f * s, 0.11f * s, th + 0.045f * s, 0.045f * s, 0.045f * s, 0.01f, 8, pc, pt);
            iso.boxL(tf, -0.33f * s, -0.24f * s, -0.16f * s, 0.16f * s, 0.02f * s, 0.1f * s, pc, pt); // stowage bin
            break;
        }
        case TS_ROUND_SMALL: {
            iso.cyl(tf, {0, 0, 0}, {0, 0, 0.11f * s}, 0.16f * s, 0.15f * s, 12, pc, pt);
            iso.boxL(tf, -0.24f * s, -0.12f * s, -0.07f * s, 0.07f * s, 0.02f * s, 0.095f * s, pc, pt); // bustle
            iso.boxL(tf, 0.13f * s, 0.18f * s, -0.055f * s, 0.055f * s, 0.02f * s, 0.09f * s, pc, pt);
            iso.dome(tf, -0.03f * s, 0.04f * s, 0.11f * s, 0.06f * s, 0.06f * s, 0.012f, 8, pc, pt);
            g = {0.18f * s, 0.058f * s};
            break;
        }
        case TS_HEX_CAST: {
            float fp[16] = {0.2f, 0.09f, 0.1f, 0.2f, -0.17f, 0.19f, -0.25f, 0.08f, -0.25f, -0.08f, -0.17f, -0.19f, 0.1f, -0.2f, 0.2f, -0.09f};
            for (float& v : fp) v *= s;
            float th = 0.15f * s;
            iso.frustum(tf, fp, 8, 0, th, 0.76f, pc, pt);
            iso.boxL(tf, 0.16f * s, 0.245f * s, -0.085f * s, 0.085f * s, 0.02f * s, 0.11f * s, pc, pt);
            // the two round roof hatches ("Mickey Mouse ears")
            iso.dome(tf, -0.08f * s, 0.075f * s, th, 0.05f * s, 0.05f * s, 0.028f * s, 8, pc, pt);
            iso.dome(tf, -0.08f * s, -0.075f * s, th, 0.05f * s, 0.05f * s, 0.028f * s, 8, pc, pt);
            g = {0.24f * s, 0.065f * s};
            break;
        }
        case TS_ROUND_CAST: {
            float fp[24];
            for (int i = 0; i < 12; i++) {
                float t = i * 2 * PI_F / 12;
                float rx = std::cos(t) > 0 ? 0.22f : 0.3f;
                fp[i * 2] = (-0.02f + std::cos(t) * rx) * s;
                fp[i * 2 + 1] = std::sin(t) * 0.2f * s;
            }
            float th = 0.155f * s;
            iso.frustum(tf, fp, 12, 0, th, 0.8f, pc, pt);
            iso.boxL(tf, 0.16f * s, 0.25f * s, -0.09f * s, 0.09f * s, 0.02f * s, 0.12f * s, pc, pt);
            iso.cyl(tf, {-0.12f * s, 0.08f * s, th - 0.01f}, {-0.12f * s, 0.08f * s, th + 0.04f * s}, 0.05f * s, 0.047f * s, 10, pc, pt);
            iso.dome(tf, -0.12f * s, 0.08f * s, th + 0.04f * s, 0.045f * s, 0.045f * s, 0.01f, 8, pc, pt);
            g = {0.25f * s, 0.07f * s};
            break;
        }
        case TS_OPEN: {
            float fp[16];
            for (int i = 0; i < 8; i++) {
                float t = (i + 0.5f) * 2 * PI_F / 8;
                fp[i * 2] = std::cos(t) * 0.13f * s;
                fp[i * 2 + 1] = std::sin(t) * 0.13f * s;
            }
            float th = 0.075f * s;
            iso.frustum(tf, fp, 8, 0, th, 0.82f, pc, pt);
            P3 loc[8], w[8];
            for (int i = 0; i < 8; i++) {
                loc[i] = {fp[i * 2] * 0.72f, fp[i * 2 + 1] * 0.72f, th + 0.002f};
                w[i] = tf(loc[i]);
            }
            iso.face(w, 8, dark); // open top
            g = {0.08f * s, 0.05f * s};
            break;
        }
        default: break;
    }
    return g;
}

// turret built in the designer: welded (chamfered box) or cast (rounded), sloped plates, mantlet, cupola
static GunMount bpTurret(Iso& iso, const Look& L, const Xf& tf, Color pc, int pt, bool detail) {
    float hl = L.tLen * 0.5f, w = L.tWid * 0.5f, h = std::max(0.03f, L.tH);
    auto tn = [](float d) { return std::tan(std::clamp(d, 0.0f, 70.0f) * PI_F / 180); };
    float fi = h * tn(L.aTF), si = h * tn(L.aTS), ri = h * tn(L.aTR);
    float hlF = std::max(0.02f, hl - fi), hlR = std::max(0.02f, hl - ri), wt = std::max(0.02f, w - si);
    P3 a[16], b[16];
    int n;
    if (L.turret == TS_BP_CAST) {
        n = 16;
        for (int i = 0; i < n; i++) {
            float t = (i + 0.5f) * 2 * PI_F / n, c = std::cos(t), s = std::sin(t);
            float pc_ = std::pow(std::fabs(c), 0.55f) * (c < 0 ? -1 : 1), ps = std::pow(std::fabs(s), 0.55f) * (s < 0 ? -1 : 1);
            a[i] = {pc_ * hl, ps * w, 0};
            b[i] = {pc_ * (c > 0 ? hlF : hlR), ps * wt, h};
        }
    } else {
        n = 6;
        float c0 = 0.28f * w, c1 = 0.28f * wt;
        P3 A[6] = {{hl, -(w - c0), 0}, {hl, w - c0, 0}, {hl - c0, w, 0}, {-hl, w, 0}, {-hl, -w, 0}, {hl - c0, -w, 0}};
        P3 B[6] = {{hlF, -(wt - c1), h}, {hlF, wt - c1, h}, {hlF - c1, wt, h}, {-hlR, wt, h}, {-hlR, -wt, h}, {hlF - c1, -wt, h}};
        for (int i = 0; i < n; i++) { a[i] = A[i]; b[i] = B[i]; }
    }
    iso.loft(tf, a, b, n, pc, pt, false, true);
    // mantlet on the front plate
    float xm = hl - fi * 0.45f;
    float mz0 = h * 0.18f, mz1 = h * 0.74f, mw = std::min(0.32f * w + 0.03f, w * 0.7f);
    if (L.turret == TS_BP_CAST) iso.dome(tf, xm - 0.01f, 0, mz0, 0.05f, mw, (mz1 - mz0) * 0.9f, 8, pc, pt);
    else iso.boxL(tf, xm - 0.02f, xm + 0.035f, -mw, mw, mz0, mz1, pc, pt);
    GunMount g{xm + 0.03f, h * 0.45f};
    if (L.cupola) {
        float cx = -hlR * 0.45f, cy = wt * 0.45f;
        iso.cyl(tf, {cx, cy, h - 0.01f}, {cx, cy, h + 0.04f}, 0.05f, 0.045f, 10, pc, pt);
        iso.dome(tf, cx, cy, h + 0.04f, 0.04f, 0.04f, 0.01f, 8, pc, pt);
    } else if (detail) {
        iso.dome(tf, -hlR * 0.4f, wt * 0.35f, h, 0.045f, 0.045f, 0.015f, 8, pc, pt);
        iso.dome(tf, -hlR * 0.4f, -wt * 0.35f, h, 0.045f, 0.045f, 0.015f, 8, pc, pt);
    }
    if (detail && L.faction == F_GERMANY && L.turret == TS_BP_WELDED && L.tLen > 0.38f) // stowage bin
        iso.boxL(tf, -hl - 0.09f, -hl + 0.005f, -w * 0.75f, w * 0.75f, h * 0.15f, h * 0.75f, pc, pt);
    return g;
}

// ------------------------------------------------------------------ designed vehicles (free-form hull and turret)
static void drawTris(Iso& iso, const Xf& f, const std::vector<float>& t, Color c, int tex) {
    for (size_t i = 0; i + 8 < t.size(); i += 9) {
        P3 loc[3] = {{t[i], t[i + 1], t[i + 2]}, {t[i + 3], t[i + 4], t[i + 5]}, {t[i + 6], t[i + 7], t[i + 8]}};
        P3 w[3] = {f(loc[0]), f(loc[1]), f(loc[2])};
        iso.face(w, 3, c, tex, loc);
    }
}

static void drawBpVehicle(Iso& iso, const Look& L, const Xf& f, float turretRel, float phase, bool detail) {
    const BodyMesh& B = *L.mesh;
    const HullShape& S = B.S;
    const float T = 1.0f / M_PER_TILE;
    int pt = paintTex(L.paint);
    Color pc = M(Color(1, 1, 1));
    Color dark = M(Color(0.14f, 0.14f, 0.14f));
    Color metal = M(Color(0.32f, 0.32f, 0.31f));
    float tW = S.trackW * T, tH = S.zF * T;
    float hl = (S.x1 - S.x0) * T, xc = (S.x0 + S.x1) * 0.5f * T;
    bool ht = L.kind == LK_HALFTRACK;
    // ---- running gear
    if (ht) {
        float xa = S.xT * T, xb = (S.xT + (S.xN - S.xT) * 0.58f) * T;
        runningGear(iso, L, f, phase, pc, pt, detail, xa, xb, (S.trackIn + S.trackW) * T, tW, tH * 0.8f, 5, WS_INTERLEAVED, false, true);
        float r = 0.075f, wx = (S.x1 - 0.8f) * T;
        for (int s = -1; s <= 1; s += 2) {
            float y0 = s * S.trackIn * T, y1 = s * (S.trackIn * T + 0.065f);
            roadWheel(iso, f, wx, r, y0, y1, r, pc, pt, detail);
            float mg[8] = {wx - 0.11f, 2 * r, wx - 0.07f, 2 * r + 0.025f, wx + 0.08f, 2 * r + 0.025f, wx + 0.12f, 2 * r - 0.02f};
            iso.prismY(f, mg, 4, y0 - s * 0.005f, y1 + s * 0.005f, pc, pt, true);
        }
    } else bpRunningGear(iso, L, f, phase, pc, pt, detail, S);
    (void)tW;
    // ---- hull
    drawTris(iso, f, B.hull, pc, pt);
    if (!B.open.empty()) drawTris(iso, f, B.open, M(Color(0.17f, 0.16f, 0.15f)), TX_PLANKS);
    if (L.nSeats > 0 && detail) { // crew and passengers seen in an open compartment
        float fa = std::atan2(f.sa, f.ca);
        for (int i = 0; i < L.nSeats; i++) {
            P3 p = f(L.seat[i][0], L.seat[i][1], 0);
            float z = L.seat[i][2] + 0.12f / M_PER_TILE;
            int wpn = L.seatType[i] == PA_PASSENGER ? W_RIFLE : W_NONE;
            drawSoldier(iso, p.x, p.y, z, fa, L.faction, SP_SEATED, 0, wpn, g_fx.hit);
        }
    }
    if (detail && !ht) {
        float upH = std::max(0.1f, S.zR - S.zF);
        // driver's visor and the hull MG on the front plate
        float vzM = S.zF + upH * 0.62f, hw = S.halfWAt(vzM) * T;
        float vx = S.frontAt(vzM) * T, vz = vzM * T;
        iso.boxL(f, vx - 0.012f, vx + 0.018f, 0.15f * hw, 0.55f * hw, vz - 0.018f, vz + 0.014f, metal, TX_STEEL);
        if (L.hullMG) {
            iso.dome(f, vx + 0.004f, -0.45f * hw, vz - 0.02f, 0.022f, 0.022f, 0.012f, 6, pc, pt);
            iso.rod(f, {vx, -0.45f * hw, vz - 0.015f}, {vx + 0.07f, -0.45f * hw, vz - 0.018f}, 0.008f, dark);
        }
        // hatches on the roof behind the front plate
        if (!S.openTop) {
            float hx = S.frontAt(S.zR - 0.01f) - 0.3f, hz = S.topAt(hx);
            float rw = S.halfWAt(S.zR - 0.01f) * T;
            if (std::fabs(hz - S.zR) < 0.05f && hx > S.x0 + 0.4f)
                for (int sd = -1; sd <= 1; sd += 2) iso.dome(f, hx * T, sd * 0.45f * rw, hz * T, 0.04f, 0.035f, 0.008f, 8, pc, pt);
        }
        // headlights
        float lz = S.zF + 0.08f, lx = S.frontAt(lz) * T, ly = S.halfWAt(lz) * T * 0.75f;
        iso.cyl(f, {lx - 0.02f, ly, lz * T + 0.015f}, {lx + 0.015f, ly, lz * T + 0.015f}, 0.014f, 0.016f, 6, dark);
        float rx = S.rearAt(S.zF * 0.75f) * T;
        if (L.faction == F_GERMANY) {
            // exhaust silencer across the rear
            float ew = S.halfWAt(S.zF * 0.75f) * T * 0.6f;
            iso.cyl(f, {rx - 0.03f, -ew, 0.6f * tH}, {rx - 0.03f, ew, 0.6f * tH}, 0.025f, 0.025f, 8, M(Color(0.35f, 0.24f, 0.18f)), TX_STEEL);
            // cross on the sides if they are upright
            float zm = S.zF + upH * 0.5f;
            float w0 = S.halfWAt(S.zF + 0.05f), w1 = S.halfWAt(S.zR - 0.05f);
            if (std::fabs(w0 - w1) < 0.2f * upH) {
                float y = S.halfWAt(zm) * T + 0.003f;
                balkenkreuz(iso, f, xc - 0.12f * hl, zm * T, y, 1, upH * T * 0.32f);
                balkenkreuz(iso, f, xc - 0.12f * hl, zm * T, -y, -1, upH * T * 0.32f);
            }
            float ax = S.x0 + (S.x1 - S.x0) * 0.12f;
            P3 a0 = f(ax * T, -0.7f * S.halfWAt(S.zR - 0.01f) * T, S.topAt(ax) * T), a1 = f(ax * T - 0.02f, -0.7f * S.halfWAt(S.zR - 0.01f) * T, S.topAt(ax) * T + 0.55f);
            iso.line3(a0.x, a0.y, a0.z, a1.x, a1.y, a1.z, 1.0f, M(Color(0.15f, 0.15f, 0.15f)));
        } else {
            float ez = S.zF + upH * 0.45f, ex = S.rearAt(ez) * T, ew = S.halfWAt(ez) * T * 0.5f;
            for (int sd = -1; sd <= 1; sd += 2)
                iso.cyl(f, {ex + 0.03f, sd * ew, ez * T}, {ex - 0.03f, sd * ew, ez * T - 0.01f}, 0.02f, 0.02f, 6, dark);
        }
    }
    // ---- machine guns placed in the hull
    for (int i = 0; i < L.nMG; i++)
        if (L.mg[i][3] < 0.5f) mgModel(iso, f, L.mg[i][0], L.mg[i][1], L.mg[i][2], detail);
    // ---- gun: open mount, casemate or turret
    float rec = g_fx.recoil;
    if (!S.turret) {
        if (S.openTop && (L.gun > 0 || L.coax)) { // gun on a pedestal above the open compartment
            float gr = std::clamp(turretRel, -0.7f, 0.7f);
            float top = S.topAt(S.tx) * T;
            Xf gf = f.sub(S.tx * T, 0, top, gr);
            float gz = std::max(0.05f, B.gunZ - top);
            iso.cyl(gf, {0, 0, -0.02f}, {0, 0, gz - 0.01f}, 0.03f, 0.025f, 6, M(Color(0.3f, 0.3f, 0.3f)), TX_STEEL);
            iso.boxL(gf, 0.06f, 0.075f, -0.12f, 0.12f, gz - 0.07f, gz + 0.06f, pc, pt); // gun shield
            if (L.gun > 0) barrel(iso, gf, 0.02f, 0, gz, L.gun, rec, L.muzzleBrake, pc, pt, 0.9f);
            else iso.rod(gf, {-0.06f, 0, gz}, {0.12f, 0, gz}, 0.012f, M(Color(0.12f, 0.12f, 0.12f)));
            return;
        }
        if (L.gun <= 0 && B.gunX == 0) return;
        float gr = std::clamp(turretRel, -0.2f, 0.2f);
        Xf gf = f.sub(B.gunX, 0, B.gunZ, gr);
        iso.dome(gf, -0.01f, 0, -0.045f, 0.055f, 0.06f, 0.075f, 8, pc, pt); // mantlet
        if (L.gun > 0) barrel(iso, gf, 0.03f, 0, 0, L.gun, rec, L.muzzleBrake, pc, pt);
        if (detail && !S.openTop) { // commander's hatch
            float cx = S.x0 + (S.x1 - S.x0) * 0.3f;
            iso.cyl(f, {cx * T, 0.4f * S.halfWAt(S.zR) * T, S.topAt(cx) * T}, {cx * T, 0.4f * S.halfWAt(S.zR) * T, S.topAt(cx) * T + 0.035f}, 0.04f, 0.036f, 8, pc, pt);
        }
        return;
    }
    Xf tf = f.sub(S.tx * T, 0, S.tz0 * T, turretRel);
    drawTris(iso, tf, B.tur, pc, pt);
    for (int i = 0; i < L.nMG; i++)
        if (L.mg[i][3] >= 0.5f) mgModel(iso, tf, L.mg[i][0], L.mg[i][1], L.mg[i][2], detail);
    float h = S.tH * T, gx = B.gunX, gz = B.gunZ, tw = S.tw * T;
    bool mainGun = L.gun > 0 || L.coax; // a turret with only placed MGs has no main gun or mantlet
    float mw = std::min(0.32f * tw + 0.03f, tw * 0.7f), mz0 = std::max(0.01f, gz - 0.28f * h), mz1 = std::min(h * 0.95f, gz + 0.28f * h);
    if (!mainGun) {}
    else if (S.cast) iso.dome(tf, gx - 0.01f, 0, mz0, 0.05f, mw, (mz1 - mz0) * 0.9f, 8, pc, pt);
    else iso.boxL(tf, gx - 0.02f, gx + 0.035f, -mw, mw, mz0, mz1, pc, pt);
    if (L.cupola) {
        float top = S.tH - 0.01f, cx = 0.45f * S.tRearAt(top) * T, cy = 0.45f * S.tHalfWAt(top) * T;
        iso.cyl(tf, {cx, cy, h - 0.01f}, {cx, cy, h + 0.04f}, 0.05f, 0.045f, 10, pc, pt);
        iso.dome(tf, cx, cy, h + 0.04f, 0.04f, 0.04f, 0.01f, 8, pc, pt);
    } else if (detail) {
        float top = S.tH - 0.01f, cx = 0.4f * S.tRearAt(top) * T, cy = 0.35f * S.tHalfWAt(top) * T;
        iso.dome(tf, cx, cy, h, 0.045f, 0.045f, 0.015f, 8, pc, pt);
        iso.dome(tf, cx, -cy, h, 0.045f, 0.045f, 0.015f, 8, pc, pt);
    }
    if (detail && L.faction == F_GERMANY && !S.cast && L.tLen > 0.38f) { // stowage bin on the turret rear
        float rx = S.tRearAt(S.tH * 0.45f) * T;
        iso.boxL(tf, rx - 0.09f, rx + 0.005f, -tw * 0.75f, tw * 0.75f, h * 0.15f, h * 0.75f, pc, pt);
    }
    if (mainGun) barrel(iso, tf, gx + 0.035f, 0, gz, L.gun, rec, L.muzzleBrake, pc, pt);
    if (detail && L.gun > 0 && L.coax) iso.rod(tf, {gx, 0.05f * L.turretS, gz - 0.01f}, {gx + 0.06f, 0.05f * L.turretS, gz - 0.01f}, 0.008f, dark); // coax MG
}

// ------------------------------------------------------------------ tank
static void drawTank(Iso& iso, const Look& L, const Xf& f, float turretRel, float phase, bool detail) {
    if (L.mesh) { drawBpVehicle(iso, L, f, turretRel, phase, detail); return; }
    int pt = paintTex(L.paint);
    Color pc = M(Color(1, 1, 1));
    float len = L.len, W = L.wid, tW = L.trackW, tH = L.trackH, hH = L.hullH;
    float xa = -0.5f * len, xb = 0.5f * len;
    runningGear(iso, L, f, phase, pc, pt, detail, xa, xb, W * 0.5f, tW, tH, L.wheels, L.wheelStyle, L.returnRollers, L.frontDrive);

    // lower hull between the tracks
    float hw = std::max(0.05f, W * 0.5f - tW - 0.004f);
    if (L.bp) {
        float zb0 = BP_CLEAR / M_PER_TILE, lh = std::max(0.02f, tH - zb0);
        float xbf = 0.5f * len - lh * std::tan(std::clamp(L.lfp, 0.0f, 75.0f) * PI_F / 180);
        float xbr = -0.5f * len + lh * std::tan(std::clamp(L.rearL, 0.0f, 75.0f) * PI_F / 180);
        if (xbf - xbr < 0.07f) { float m = (xbf + xbr) * 0.5f; xbf = m + 0.035f; xbr = m - 0.035f; }
        float lp[8] = {xbr, zb0, xbf, zb0, 0.497f * len, tH, -0.497f * len, tH};
        iso.prismY(f, lp, 4, -hw, hw, pc, pt, true);
    } else {
        float lp[12] = {-0.46f * len, 0.07f, 0.36f * len, 0.07f, 0.49f * len, 0.75f * tH, 0.49f * len, tH, -0.48f * len, tH, -0.48f * len, 0.4f * tH};
        iso.prismY(f, lp, 6, -hw, hw, pc, pt, true);
    }

    // upper hull: glacis, sloped or vertical sides, rear plate
    float zb = tH - 0.004f, zt = tH + hH;
    float g = std::clamp(L.glacis, 0.0f, 70.0f) * PI_F / 180;
    float xfTop = std::max(0.08f * len, 0.5f * len - hH * std::tan(g));
    float xrTop = -0.5f * len + hH * std::tan(std::clamp(L.rearSlope, 0.0f, 60.0f) * PI_F / 180);
    float w0 = W * 0.5f + 0.008f;
    float w1 = std::max(0.08f, w0 - hH * std::tan(std::clamp(L.sideSlope, 0.0f, 55.0f) * PI_F / 180));
    if (L.bp) {
        if (xfTop - xrTop < 0.07f) { float m = (xfTop + xrTop) * 0.5f; xfTop = m + 0.035f; xrTop = m - 0.035f; }
        float up[8] = {0.5f * len, zb, xfTop, zt, xrTop, zt, -0.5f * len, zb};
        solidY(iso, f, up, 4, zb, zt, w0, w1, pc, pt);
        if (L.openTop) { // open fighting compartment
            float x0 = xrTop + 0.02f, x1 = xfTop - 0.02f, yy = std::max(0.02f, w1 - 0.012f);
            P3 loc[4] = {{x0, -yy, zt + 0.002f}, {x1, -yy, zt + 0.002f}, {x1, yy, zt + 0.002f}, {x0, yy, zt + 0.002f}};
            P3 w[4] = {f(loc[0]), f(loc[1]), f(loc[2]), f(loc[3])};
            iso.face(w, 4, M(Color(0.16f, 0.15f, 0.14f)), TX_PLANKS, loc);
        }
    } else {
        float up[10] = {0.5f * len, zb, xfTop, zt, -0.15f * len, zt, xrTop, zt - hH * 0.1f, -0.5f * len, zb};
        if (xrTop > -0.16f * len) up[4] = (xrTop + xfTop) * 0.5f; // keep the outline convex
        solidY(iso, f, up, 5, zb, zt, w0, w1, pc, pt);
    }
    if (L.bp && L.nSeats > 0 && detail) { // crew and passengers seen in an open compartment
        float fa = std::atan2(f.sa, f.ca);
        for (int i = 0; i < L.nSeats; i++) {
            P3 p = f(L.seat[i][0], L.seat[i][1], 0);
            float z = L.seat[i][2] + 0.12f / M_PER_TILE;
            int wpn = L.seatType[i] == PA_PASSENGER ? W_RIFLE : W_NONE;
            drawSoldier(iso, p.x, p.y, z, fa, L.faction, SP_SEATED, 0, wpn, g_fx.hit);
        }
    }

    // hull details
    Color dark = M(Color(0.14f, 0.14f, 0.14f));
    Color metal = M(Color(0.32f, 0.32f, 0.31f));
    if (detail) {
        // engine deck grilles (two small louvred hatches)
        float gx0 = std::max(xrTop + 0.04f, -0.42f * len), gx1 = std::min(-0.22f * len, gx0 + 0.16f);
        if (gx1 > gx0)
            for (int sd = -1; sd <= 1; sd += 2) {
                float ya = sd * w1 * 0.12f, yb = sd * w1 * 0.5f;
                iso.boxL(f, gx0, gx1, std::min(ya, yb), std::max(ya, yb), zt - 0.002f, zt + 0.008f, M(Color(0.72f, 0.72f, 0.7f)), pt);
            }
        // driver's visor and hull MG on the front plate
        float t = 0.62f;
        float vx = 0.5f * len + (xfTop - 0.5f * len) * t, vz = zb + hH * t;
        iso.boxL(f, vx - 0.012f, vx + 0.018f, 0.06f * W, 0.22f * W, vz - 0.018f, vz + 0.014f, metal, TX_STEEL);
        if (L.hullMG) {
            iso.dome(f, vx + 0.004f, -0.16f * W, vz - 0.02f, 0.022f, 0.022f, 0.012f, 6, pc, pt);
            iso.rod(f, {vx, -0.16f * W, vz - 0.015f}, {vx + 0.07f, -0.16f * W, vz - 0.018f}, 0.008f, dark);
        }
        // hatches on the hull roof
        iso.dome(f, xfTop - 0.07f, 0.2f * W, zt, 0.04f, 0.035f, 0.008f, 8, pc, pt);
        iso.dome(f, xfTop - 0.07f, -0.2f * W, zt, 0.04f, 0.035f, 0.008f, 8, pc, pt);
        // headlights
        iso.cyl(f, {0.48f * len, w0 - 0.03f, zt + 0.0f}, {0.5f * len + 0.02f, w0 - 0.03f, zt + 0.0f}, 0.014f, 0.016f, 6, dark);
        if (L.faction == F_GERMANY) {
            // exhaust silencers across the rear
            iso.cyl(f, {-0.5f * len - 0.03f, -0.25f * W, 0.6f * tH}, {-0.5f * len - 0.03f, 0.25f * W, 0.6f * tH}, 0.025f, 0.025f, 8, M(Color(0.35f, 0.24f, 0.18f)), TX_STEEL);
            // spare track links on the nose
            iso.boxL(f, 0.5f * len - 0.01f, 0.5f * len + 0.012f, -0.3f * W, 0.3f * W, zb - 0.05f, zb - 0.005f, M(Color(0.35f, 0.33f, 0.3f)), TX_TRACK);
            if (L.superstructure && L.sideSlope < 12) balkenkreuz(iso, f, -0.12f * len, zb + hH * 0.5f, w0, 1, hH * 0.32f),
                                                     balkenkreuz(iso, f, -0.12f * len, zb + hH * 0.5f, -w0, -1, hH * 0.32f);
            // radio antenna
            P3 a0 = f(-0.38f * len, -0.38f * W, zt), a1 = f(-0.4f * len, -0.38f * W, zt + 0.55f);
            iso.line3(a0.x, a0.y, a0.z, a1.x, a1.y, a1.z, 1.0f, M(Color(0.15f, 0.15f, 0.15f)));
        } else {
            // twin exhaust pipes on the sloped rear plate and external fuel drums on the sides
            iso.cyl(f, {xrTop - 0.02f, 0.25f * W, zt - hH * 0.5f}, {-0.5f * len - 0.03f, 0.25f * W, zt - hH * 0.55f}, 0.02f, 0.02f, 6, dark);
            iso.cyl(f, {xrTop - 0.02f, -0.25f * W, zt - hH * 0.5f}, {-0.5f * len - 0.03f, -0.25f * W, zt - hH * 0.55f}, 0.02f, 0.02f, 6, dark);
            if (len > 1.1f) {
                float ys = (w0 + w1) * 0.5f + 0.02f;
                for (int sd = -1; sd <= 1; sd += 2) {
                    iso.cyl(f, {-0.42f * len, sd * ys, zb + hH * 0.55f}, {-0.2f * len, sd * ys, zb + hH * 0.55f}, 0.04f, 0.04f, 8, pc, pt);
                }
            }
        }
    }
    // armour skirts (Schürzen)
    if (L.skirts) {
        for (int sd = -1; sd <= 1; sd += 2) {
            float y = sd * (w0 + 0.025f);
            for (int p = 0; p < 5; p++) {
                float x0 = (-0.42f + p * 0.17f) * len, x1 = x0 + 0.165f * len;
                iso.boxL(f, x0, x1, y - 0.004f, y + 0.004f, tH * 0.32f, zt - hH * 0.15f, pc, pt);
            }
        }
    }

    // turret or casemate with the gun
    float rec = g_fx.recoil;
    if (L.bp && (L.casemate || L.turret == TS_NONE)) {
        if (L.openTop) { // gun on a pedestal above the open compartment
            float gr = std::clamp(turretRel, -0.35f, 0.35f);
            Xf gf = f.sub(L.turretX * len, 0, zt, gr);
            iso.cyl(gf, {0, 0, -0.02f}, {0, 0, 0.09f}, 0.03f, 0.025f, 6, M(Color(0.3f, 0.3f, 0.3f)), TX_STEEL);
            iso.boxL(gf, 0.06f, 0.075f, -0.12f, 0.12f, 0.03f, 0.16f, pc, pt); // gun shield
            if (L.gun > 0) barrel(iso, gf, 0.02f, 0, 0.1f, L.gun, rec, L.muzzleBrake, pc, pt, 0.9f);
            else iso.rod(gf, {-0.06f, 0, 0.1f}, {0.12f, 0, 0.1f}, 0.012f, M(Color(0.12f, 0.12f, 0.12f)));
            return;
        }
        // casemate: the gun sits in the glacis
        float gz = zb + hH * 0.55f;
        float gx = 0.5f * len - (gz - zb) * std::tan(g);
        float gr = std::clamp(turretRel, -0.2f, 0.2f);
        Xf gf = f.sub(gx, 0, gz, gr);
        iso.dome(gf, -0.01f, 0, -0.045f, 0.055f, 0.06f, 0.075f, 8, pc, pt); // mantlet
        if (L.gun > 0) barrel(iso, gf, 0.03f, 0, 0, L.gun, rec, L.muzzleBrake, pc, pt);
        if (detail) iso.cyl(f, {xrTop + 0.08f, 0.22f * W, zt}, {xrTop + 0.08f, 0.22f * W, zt + 0.035f}, 0.04f, 0.036f, 8, pc, pt); // commander's hatch
        return;
    }
    if (L.casemate || L.turret == TS_NONE) {
        float cw = w1 - 0.015f;
        float fp[8] = {0.38f * len, -cw, 0.38f * len, cw, -0.18f * len, cw, -0.18f * len, -cw};
        float ch = 0.15f + 0.02f * L.gun;
        iso.frustum(f, fp, 4, zt, zt + ch, 0.84f, pc, pt);
        float gr = std::clamp(turretRel, -0.2f, 0.2f);
        Xf gf = f.sub(0.37f * len, -0.03f, zt + ch * 0.42f, gr);
        iso.dome(gf, 0.0f, 0.0f, -0.05f, 0.06f, 0.06f, 0.06f, 8, pc, pt); // "pig's head" mantlet (approximately)
        barrel(iso, gf, 0.02f, 0, 0, L.gun, rec, L.muzzleBrake, pc, pt);
        if (L.cupola) iso.cyl(f, {-0.06f * len, 0.25f * W, zt + ch}, {-0.06f * len, 0.25f * W, zt + ch + 0.04f}, 0.045f, 0.04f, 8, pc, pt);
        return;
    }
    Xf tf = f.sub(L.turretX * len, 0, zt, turretRel);
    GunMount gm = (L.turret == TS_BP_WELDED || L.turret == TS_BP_CAST) ? bpTurret(iso, L, tf, pc, pt, detail) : turretBody(iso, L, tf, pc, pt, detail);
    barrel(iso, tf, gm.x, 0, gm.z, L.gun, rec, L.muzzleBrake, pc, pt);
    if (detail) iso.rod(tf, {gm.x - 0.01f, 0.05f * L.turretS, gm.z - 0.01f}, {gm.x + 0.05f, 0.05f * L.turretS, gm.z - 0.01f}, 0.008f, dark); // coax MG
}

// ------------------------------------------------------------------ half-track (Sd.Kfz. 251 style)
static void drawHalftrack(Iso& iso, const Look& L, const Xf& f, float turretRel, float phase, bool detail) {
    if (L.mesh) { drawBpVehicle(iso, L, f, turretRel, phase, detail); return; }
    int pt = paintTex(L.paint);
    Color pc = M(Color(1, 1, 1));
    float len = L.len, W = L.wid;
    float tW = 0.085f, tH = 0.16f;
    // rear track units with interleaved wheels
    runningGear(iso, L, f, phase, pc, pt, detail, -0.5f * len, 0.1f * len, W * 0.5f - 0.01f, tW, tH, 5, WS_INTERLEAVED, false, true);
    // steered front wheels with mudguards
    for (int s = -1; s <= 1; s += 2) {
        float y0 = s * (W * 0.5f - 0.075f), y1 = s * (W * 0.5f - 0.01f);
        roadWheel(iso, f, 0.36f * len, 0.075f, y0, y1, 0.075f, pc, pt, detail);
        float mg[8] = {0.25f * len, 0.15f, 0.29f * len, 0.175f, 0.44f * len, 0.175f, 0.48f * len, 0.13f};
        iso.prismY(f, mg, 4, y0 - s * 0.005f, y1 + s * 0.005f, pc, pt, true);
    }
    // armoured body: lower tub, engine bonnet, open crew compartment
    float lower[12] = {-0.5f * len, 0.09f, 0.42f * len, 0.09f, 0.5f * len, 0.15f, 0.5f * len, 0.19f, 0.2f * len, 0.25f, -0.5f * len, 0.25f};
    solidY(iso, f, lower, 6, 0.09f, 0.25f, W * 0.5f - 0.1f, W * 0.5f - 0.02f, pc, pt);
    float bonnet[10] = {0.05f * len, 0.24f, 0.5f * len, 0.185f, 0.5f * len, 0.21f, 0.1f * len, 0.34f, 0.05f * len, 0.34f};
    solidY(iso, f, bonnet, 5, 0.185f, 0.34f, W * 0.5f - 0.03f, W * 0.5f - 0.08f, pc, pt);
    float x0 = -0.5f * len, x1 = 0.05f * len, zf = 0.25f, zw = 0.37f;
    float wl = W * 0.5f - 0.02f, wh = W * 0.5f - 0.06f;
    Color inner = M(Color(0.55f, 0.55f, 0.52f));
    for (int s = -1; s <= 1; s += 2) {
        P3 loc[4] = {{x0, s * wl, zf}, {x1, s * wl, zf}, {x1, s * wh, zw}, {x0, s * wh, zw}};
        P3 w[4] = {f(loc[0]), f(loc[1]), f(loc[2]), f(loc[3])};
        iso.face(w, 4, pc, pt, loc);
    }
    {
        P3 loc[4] = {{x0, -wl, zf}, {x0, wl, zf}, {x0 + 0.03f, wh, zw}, {x0 + 0.03f, -wh, zw}};
        P3 w[4] = {f(loc[0]), f(loc[1]), f(loc[2]), f(loc[3])};
        iso.face(w, 4, pc, pt, loc);
        P3 fl[4] = {{x0 + 0.01f, -wl + 0.01f, zf + 0.004f}, {x1, -wl + 0.01f, zf + 0.004f}, {x1, wl - 0.01f, zf + 0.004f}, {x0 + 0.01f, wl - 0.01f, zf + 0.004f}};
        P3 fw[4] = {f(fl[0]), f(fl[1]), f(fl[2]), f(fl[3])};
        iso.face(fw, 4, M(Color(0.22f, 0.21f, 0.2f)), TX_PLANKS, fl);
    }
    (void)inner;
    // crew
    int fac = L.faction;
    if (detail && L.nSeats > 0) {
        for (int i = 0; i < L.nSeats; i++) {
            P3 p = f(L.seat[i][0], L.seat[i][1], 0);
            float z = std::max(zf, L.seat[i][2] + 0.12f / M_PER_TILE);
            drawSoldier(iso, p.x, p.y, z, std::atan2(f.sa, f.ca), fac, SP_SEATED, 0, L.seatType[i] == PA_PASSENGER ? W_RIFLE : W_NONE, g_fx.hit);
        }
    } else if (detail) {
        drawSoldier(iso, f(-0.36f * len, 0.1f, 0).x, f(-0.36f * len, 0.1f, 0).y, zf, std::atan2(f.sa, f.ca), fac, SP_SEATED, 0, W_RIFLE, g_fx.hit);
        drawSoldier(iso, f(-0.2f * len, -0.1f, 0).x, f(-0.2f * len, -0.1f, 0).y, zf, std::atan2(f.sa, f.ca), fac, SP_SEATED, 0, W_NONE, g_fx.hit);
    }
    // weapon: an MG behind a shield, or a gun on a pedestal
    float rec = g_fx.recoil;
    if (L.gun <= 0) {
        float gr = std::clamp(turretRel, -0.8f, 0.8f);
        Xf gf = f.sub(x1 - 0.02f, 0, zw + 0.03f, gr);
        float sh[8] = {-0.005f, -0.0f, 0.005f, 0.0f, 0.005f, 0.09f, -0.005f, 0.09f};
        (void)sh;
        iso.boxL(gf, -0.004f, 0.004f, -0.09f, 0.09f, -0.03f, 0.07f, pc, pt);
        iso.rod(gf, {-0.06f, 0, 0.03f}, {0.12f, 0, 0.03f}, 0.012f, M(Color(0.12f, 0.12f, 0.12f)));
    } else {
        float gr = std::clamp(turretRel, -0.7f, 0.7f);
        Xf gf = f.sub(L.bp ? std::clamp(L.turretX, -0.45f, 0.05f) * len : -0.08f * len, 0, zf, gr);
        iso.cyl(gf, {0, 0, 0}, {0, 0, 0.16f}, 0.03f, 0.025f, 6, M(Color(0.3f, 0.3f, 0.3f)), TX_STEEL);
        iso.boxL(gf, 0.06f, 0.075f, -0.13f, 0.13f, 0.08f, 0.24f, pc, pt); // gun shield
        barrel(iso, gf, 0.02f, 0, 0.18f, L.gun, rec, L.muzzleBrake, pc, pt, 0.9f);
    }
}

// ------------------------------------------------------------------ armoured car (Sd.Kfz. 222 / BA-64 style)
static void drawArmouredCar(Iso& iso, const Look& L, const Xf& f, float turretRel, float phase, bool detail) {
    int pt = paintTex(L.paint);
    Color pc = M(Color(1, 1, 1));
    float len = L.len, W = L.wid;
    for (int s = -1; s <= 1; s += 2)
        for (int a = -1; a <= 1; a += 2) {
            float y0 = s * (W * 0.5f - 0.075f), y1 = s * (W * 0.5f);
            roadWheel(iso, f, a * 0.3f * len, 0.085f, y0, y1, 0.085f, pc, pt, detail);
        }
    (void)phase;
    float lower[8] = {-0.47f * len, 0.09f, 0.45f * len, 0.09f, 0.5f * len, 0.17f, -0.5f * len, 0.17f};
    solidY(iso, f, lower, 4, 0.09f, 0.17f, W * 0.5f - 0.08f, W * 0.5f - 0.01f, pc, pt);
    float upper[8] = {-0.5f * len, 0.17f, 0.5f * len, 0.17f, 0.28f * len, 0.3f, -0.32f * len, 0.3f};
    solidY(iso, f, upper, 4, 0.17f, 0.3f, W * 0.5f - 0.01f, W * 0.5f * 0.62f, pc, pt);
    if (detail) {
        Color dark = M(Color(0.14f, 0.14f, 0.14f));
        // vision slits on the sloped front plate
        P3 a = f(0.4f * len, 0, 0.23f);
        (void)a;
        iso.boxL(f, 0.385f * len, 0.4f * len, -0.08f, 0.08f, 0.225f, 0.24f, dark);
        iso.cyl(f, {0.46f * len, W * 0.4f, 0.2f}, {0.52f * len, W * 0.4f, 0.2f}, 0.014f, 0.016f, 6, dark);
        iso.cyl(f, {0.46f * len, -W * 0.4f, 0.2f}, {0.52f * len, -W * 0.4f, 0.2f}, 0.014f, 0.016f, 6, dark);
    }
    Look T = L;
    if (T.turret == TS_NONE) T.turret = TS_OPEN;
    Xf tf = f.sub(L.turretX * len - 0.04f * len, 0, 0.3f, turretRel);
    GunMount gm = turretBody(iso, T, tf, pc, pt, detail);
    iso.rod(tf, {gm.x - 0.06f, 0, gm.z}, {gm.x + 0.14f, 0, gm.z}, 0.014f, M(Color(0.12f, 0.12f, 0.12f)));
}

void drawVehicleModel(Iso& iso, const Look& L, float x, float y, float facing, float turret, float trackPhase, const ModelFx& fx) {
    g_fx = fx;
    float ts = iso.texScale;
    iso.texScale = 2.8f; // finer camouflage than buildings
    Xf f(x, y, 0, facing);
    float rel = turret - facing;
    bool detail = iso.cam.zoom > 0.45f;
    switch (L.kind) {
        case LK_HALFTRACK: drawHalftrack(iso, L, f, rel, trackPhase, detail); break;
        case LK_ARMCAR: drawArmouredCar(iso, L, f, rel, trackPhase, detail); break;
        case LK_ATGUN: drawATGunModel(iso, L, x, y, facing, turret, 0, fx); break;
        default: drawTank(iso, L, f, rel, trackPhase, detail); break;
    }
    iso.texScale = ts;
    g_fx = ModelFx{};
}

// ------------------------------------------------------------------ anti-tank gun
void drawATGunModel(Iso& iso, const Look& L, float x, float y, float facing, float turret, int crew, const ModelFx& fx) {
    g_fx = fx;
    float ts = iso.texScale;
    iso.texScale = 2.8f;
    int pt = paintTex(L.paint);
    Color pc = M(Color(1, 1, 1));
    Color dark = M(Color(0.15f, 0.15f, 0.15f));
    int tier = std::clamp(L.gun, 1, 5);
    float big = 0.75f + 0.1f * tier;
    Xf f(x, y, 0, facing);
    bool detail = iso.cam.zoom > 0.45f;
    // carriage: axle, wheels, trails with spades
    float wr = 0.085f * big, wy = 0.2f * big;
    for (int s = -1; s <= 1; s += 2) roadWheel(iso, f, 0, wr, s * (wy - 0.03f), s * (wy + 0.02f), wr, pc, pt, detail);
    if (L.atWheels > 2)
        for (int s = -1; s <= 1; s += 2) roadWheel(iso, f, -0.18f * big, wr * 0.85f, s * (wy - 0.03f), s * (wy + 0.02f), wr * 0.85f, pc, pt, detail);
    iso.rod(f, {0, -wy, wr}, {0, wy, wr}, 0.025f, pc);
    if (L.splitTrail) {
        for (int s = -1; s <= 1; s += 2) {
            iso.cyl(f, {-0.03f, s * 0.05f, wr}, {-0.78f * big, s * 0.3f * big, 0.03f}, 0.022f * big, 0.016f * big, 6, pc, pt);
            iso.boxL(f.sub(-0.8f * big, s * 0.31f * big, 0, 0), -0.03f, 0.03f, -0.05f, 0.05f, 0.0f, 0.06f, dark, TX_STEEL); // spade
        }
    } else {
        iso.cyl(f, {-0.03f, 0, wr}, {-0.82f * big, 0, 0.03f}, 0.028f * big, 0.02f * big, 6, pc, pt);
        iso.boxL(f.sub(-0.84f * big, 0, 0, 0), -0.03f, 0.03f, -0.06f, 0.06f, 0.0f, 0.06f, dark, TX_STEEL);
    }
    // the gun traverses a little on its carriage
    float rel = std::clamp(turret - facing, -0.5f, 0.5f);
    Xf gf = f.sub(0, 0, 0, rel);
    float gz = wr + 0.08f * big;
    iso.boxL(gf, -0.1f * big, 0.12f * big, -0.05f, 0.05f, wr - 0.01f, gz + 0.02f, pc, pt); // cradle
    barrel(iso, gf, 0.04f, 0, gz, tier, fx.recoil, L.muzzleBrake, pc, pt);
    if (detail) iso.cyl(gf, {-0.06f, 0, gz + 0.04f}, {0.2f * big, 0, gz + 0.04f}, 0.018f * big, 0.018f * big, 6, pc, pt); // recuperator
    // double armoured shield, angled back and outwards
    if (L.shield > 0 && L.bp) {
        float sh = L.shieldH, hw = L.shieldW * 0.5f, lean = sh * std::tan(std::clamp(L.shieldA, 0.0f, 50.0f) * PI_F / 180);
        float z0 = 0.035f, x0 = 0.09f;
        for (int s = -1; s <= 1; s += 2) {
            P3 loc[4] = {{x0, s * 0.02f, z0}, {x0 - 0.04f, s * hw, z0}, {x0 - 0.04f - lean, s * hw * 0.95f, z0 + sh}, {x0 - lean, s * 0.02f, z0 + sh}};
            P3 w[4] = {gf(loc[0]), gf(loc[1]), gf(loc[2]), gf(loc[3])};
            iso.face(w, 4, pc, pt, loc);
        }
    } else if (L.shield > 0) {
        float sh = (0.24f + 0.006f * std::min(L.shield, 20)) * big;
        for (int s = -1; s <= 1; s += 2) {
            P3 loc[4] = {{0.1f * big, s * 0.03f, 0.05f}, {0.05f * big, s * 0.3f * big, 0.05f},
                         {0.0f, s * 0.28f * big, sh}, {0.05f * big, s * 0.03f, sh}};
            P3 w[4] = {gf(loc[0]), gf(loc[1]), gf(loc[2]), gf(loc[3])};
            iso.face(w, 4, pc, pt, loc);
        }
    }
    // crew behind the shield
    float fa = facing + rel;
    if (L.bp && L.nSeats > 0) { // crew where the designer put them
        for (int i = 0; i < crew && i < L.nSeats; i++) {
            P3 p = f(L.seat[i][0], L.seat[i][1], 0);
            int ty = L.seatType[i];
            int pose = ty == PA_LOADER ? SP_LOADER : SP_KNEEL;
            drawSoldier(iso, p.x, p.y, 0, fa, L.faction, pose, 0, ty == PA_PASSENGER || ty == PA_COMMANDER ? W_RIFLE : W_NONE, fx.hit);
        }
        iso.texScale = ts;
        g_fx = ModelFx{};
        return;
    }
    static const float cx[4] = {-0.28f, -0.3f, -0.52f, -0.55f};
    static const float cy[4] = {0.17f, -0.17f, 0.25f, -0.06f};
    static const int pose[4] = {SP_KNEEL, SP_KNEEL, SP_LOADER, SP_KNEEL};
    for (int i = 0; i < crew && i < 4; i++) {
        P3 p = f(cx[i] * big, cy[i] * big, 0);
        drawSoldier(iso, p.x, p.y, 0, fa, L.faction, pose[i], 0, i == 3 ? W_RIFLE : W_NONE, fx.hit);
    }
    iso.texScale = ts;
    g_fx = ModelFx{};
}

// ------------------------------------------------------------------ truck
void drawTruckModel(Iso& iso, float x, float y, float facing, int faction, float wheelPhase, const ModelFx& fx) {
    g_fx = fx;
    Xf f(x, y, 0, facing);
    bool de = faction == F_GERMANY;
    int pt = de ? TX_GREY_DE : TX_GREEN_SU;
    Color pc = M(Color(1, 1, 1));
    Color dark = M(Color(0.12f, 0.12f, 0.12f));
    bool detail = iso.cam.zoom > 0.45f;
    float len = 1.25f, W = 0.46f;
    (void)wheelPhase;
    // wheels: one front axle, twin rear wheels
    for (int s = -1; s <= 1; s += 2) {
        roadWheel(iso, f, 0.3f * len, 0.085f, s * (W * 0.5f - 0.07f), s * (W * 0.5f - 0.01f), 0.085f, pc, pt, detail);
        roadWheel(iso, f, -0.24f * len, 0.085f, s * (W * 0.5f - 0.1f), s * (W * 0.5f - 0.01f), 0.085f, pc, pt, detail);
    }
    iso.boxL(f, -0.5f * len, 0.47f * len, -0.13f, 0.13f, 0.1f, 0.15f, dark, TX_STEEL); // chassis frame
    // bonnet and radiator
    float bon[8] = {0.5f * len, 0.15f, 0.5f * len, 0.31f, 0.2f * len, 0.34f, 0.2f * len, 0.15f};
    solidY(iso, f, bon, 4, 0.15f, 0.34f, 0.13f, 0.12f, pc, pt);
    iso.boxL(f, 0.5f * len, 0.505f * len, -0.1f, 0.1f, 0.17f, 0.29f, M(Color(0.3f, 0.3f, 0.3f)), TX_BELT);
    // fenders
    for (int s = -1; s <= 1; s += 2) {
        float fe[8] = {0.18f * len, 0.15f, 0.22f * len, 0.2f, 0.42f * len, 0.2f, 0.48f * len, 0.14f};
        iso.prismY(f, fe, 4, s * 0.13f, s * (W * 0.5f), pc, pt, true);
    }
    // cab
    iso.boxL(f, 0.02f * len, 0.2f * len, -0.21f, 0.21f, 0.15f, 0.46f, pc, pt);
    iso.boxL(f, 0.2f * len, 0.202f * len + 0.003f, -0.18f, 0.18f, 0.34f, 0.43f, M(Color(0.25f, 0.3f, 0.35f)), TX_GLASS);
    // cargo bed with canvas tilt
    iso.boxL(f, -0.5f * len, 0.0f, -0.23f, 0.23f, 0.15f, 0.27f, M(Color(0.85f, 0.85f, 0.8f)), TX_PLANKS);
    P3 ra[7], rb[7];
    const float prof[14] = {-0.23f, 0.27f, -0.23f, 0.46f, -0.17f, 0.53f, 0.0f, 0.56f, 0.17f, 0.53f, 0.23f, 0.46f, 0.23f, 0.27f};
    for (int i = 0; i < 7; i++) {
        ra[i] = {-0.5f * len, prof[i * 2], prof[i * 2 + 1]};
        rb[i] = {-0.01f, prof[i * 2], prof[i * 2 + 1]};
    }
    Color canvas = M(de ? Color(0.72f, 0.7f, 0.62f) : Color(0.62f, 0.62f, 0.45f));
    iso.loft(f, ra, rb, 7, canvas, TX_CANVAS, true, true);
    g_fx = ModelFx{};
}

// ------------------------------------------------------------------ soldier
void drawSoldier(Iso& iso, float x, float y, float z, float facing, int faction, int pose, float phase, int weapon, float hit) {
    ModelFx save = g_fx;
    g_fx.hit = hit;
    g_fx.burnt = 0;
    Xf f(x, y, z, facing);
    const float k = 0.40f / 1.8f; // metres -> tiles
    auto P = [&](float a, float b, float c) { return P3{a * k, b * k, c * k}; };
    bool de = faction == F_GERMANY;
    Color tunic = M(de ? Color(0.40f, 0.44f, 0.37f) : Color(0.56f, 0.52f, 0.35f));
    Color trousers = M(de ? Color(0.35f, 0.38f, 0.34f) : Color(0.47f, 0.44f, 0.31f));
    Color boots = M(Color(0.09f, 0.08f, 0.07f));
    Color skin = M(Color(0.86f, 0.67f, 0.53f));
    Color helmet = M(de ? Color(0.31f, 0.34f, 0.30f) : Color(0.29f, 0.36f, 0.22f));
    Color webbing = M(de ? Color(0.12f, 0.1f, 0.08f) : Color(0.38f, 0.3f, 0.18f));
    Color wood = M(Color(0.42f, 0.26f, 0.13f));
    Color metal = M(Color(0.14f, 0.14f, 0.15f));

    P3 hip[2], knee[2], ank[2], toe[2], sh[2], el[2], hand[2];
    P3 pelvis, chest, neck, head;
    P3 gunA{0, 0, 0}, gunB{0, 0, 0};
    bool gun = weapon != W_NONE;
    bool horizontalBody = false;
    switch (pose) {
        case SP_WALK:
        case SP_STAND: {
            float a = pose == SP_WALK ? std::sin(phase) * 0.5f : 0.0f;
            float bob = pose == SP_WALK ? 0.03f * std::fabs(std::cos(phase)) : 0.0f;
            pelvis = P(0, 0, 0.93f + bob); chest = P(0.03f, 0, 1.42f + bob); neck = P(0.03f, 0, 1.5f + bob); head = P(0.04f, 0, 1.63f + bob);
            for (int s = 0; s < 2; s++) {
                float sg = s == 0 ? 1.0f : -1.0f;
                float ang = sg * a;
                float bend = pose == SP_WALK ? 0.55f * std::max(0.0f, std::sin(phase * sg + 1.4f)) : 0.05f;
                hip[s] = P(0, sg * 0.1f, 0.93f + bob);
                knee[s] = P(std::sin(ang) * 0.45f, sg * 0.11f, 0.93f + bob - std::cos(ang) * 0.45f);
                ank[s] = P(std::sin(ang) * 0.45f + std::sin(ang - bend) * 0.42f, sg * 0.11f, 0.93f + bob - std::cos(ang) * 0.45f - std::cos(ang - bend) * 0.42f);
                toe[s] = ank[s] + P(0.15f, 0, -0.03f);
                sh[s] = P(0.03f, sg * 0.2f, 1.42f + bob);
            }
            if (gun) { // rifle held across the chest (port arms)
                el[0] = P(0.12f, 0.24f, 1.2f + bob); hand[0] = P(0.3f, 0.08f, 1.28f + bob);
                el[1] = P(0.02f, -0.25f, 1.15f + bob); hand[1] = P(0.22f, -0.12f, 1.05f + bob);
                gunA = P(0.12f, -0.18f, 0.88f + bob); gunB = P(0.38f, 0.16f, 1.62f + bob);
            } else {
                float sw = pose == SP_WALK ? std::sin(phase) * 0.35f : 0.0f;
                for (int s = 0; s < 2; s++) {
                    float sg = s == 0 ? 1.0f : -1.0f;
                    el[s] = sh[s] + P(-std::sin(sg * sw) * 0.3f, sg * 0.04f, -0.3f);
                    hand[s] = el[s] + P(-std::sin(sg * sw) * 0.2f + 0.08f, 0, -0.27f);
                }
            }
            break;
        }
        case SP_AIM:
            pelvis = P(0, 0, 0.93f); chest = P(0.05f, 0, 1.41f); neck = P(0.07f, 0, 1.49f); head = P(0.1f, -0.04f, 1.6f);
            hip[0] = P(0, 0.1f, 0.93f); knee[0] = P(0.15f, 0.13f, 0.5f); ank[0] = P(0.25f, 0.14f, 0.09f);
            hip[1] = P(0, -0.1f, 0.93f); knee[1] = P(-0.05f, -0.13f, 0.5f); ank[1] = P(-0.18f, -0.15f, 0.09f);
            toe[0] = ank[0] + P(0.15f, 0, -0.04f); toe[1] = ank[1] + P(0.13f, -0.05f, -0.04f);
            sh[0] = P(0.05f, 0.19f, 1.42f); sh[1] = P(0.03f, -0.19f, 1.42f);
            el[0] = P(0.32f, 0.13f, 1.18f); hand[0] = P(0.5f, 0.0f, 1.33f);
            el[1] = P(0.02f, -0.3f, 1.25f); hand[1] = P(0.2f, -0.08f, 1.34f);
            gunA = P(-0.02f, -0.1f, 1.38f); gunB = P(1.12f, -0.02f, 1.36f);
            break;
        case SP_KNEEL:
        case SP_LOADER:
            pelvis = P(-0.1f, 0, 0.55f); chest = P(-0.02f, 0, 1.02f); neck = P(0.0f, 0, 1.1f); head = P(0.04f, -0.03f, 1.21f);
            hip[0] = P(-0.1f, 0.1f, 0.55f); knee[0] = P(0.32f, 0.13f, 0.5f); ank[0] = P(0.3f, 0.14f, 0.08f); toe[0] = ank[0] + P(0.15f, 0, -0.04f);
            hip[1] = P(-0.1f, -0.1f, 0.55f); knee[1] = P(-0.1f, -0.12f, 0.06f); ank[1] = P(-0.5f, -0.13f, 0.12f); toe[1] = ank[1] + P(-0.1f, 0, -0.08f);
            sh[0] = P(-0.02f, 0.19f, 1.02f); sh[1] = P(-0.03f, -0.19f, 1.02f);
            if (pose == SP_LOADER) { // carrying a shell
                el[0] = P(0.12f, 0.2f, 0.8f); hand[0] = P(0.32f, 0.08f, 0.72f);
                el[1] = P(0.12f, -0.2f, 0.8f); hand[1] = P(0.32f, -0.08f, 0.72f);
            } else if (gun) {
                el[0] = P(0.26f, 0.12f, 0.78f); hand[0] = P(0.44f, 0.0f, 0.92f);
                el[1] = P(-0.04f, -0.3f, 0.85f); hand[1] = P(0.16f, -0.08f, 0.93f);
                gunA = P(-0.06f, -0.1f, 0.98f); gunB = P(1.06f, -0.02f, 0.94f);
            } else { // hands on the gun's traverse wheel
                el[0] = P(0.16f, 0.22f, 0.8f); hand[0] = P(0.36f, 0.12f, 0.78f);
                el[1] = P(0.16f, -0.22f, 0.8f); hand[1] = P(0.36f, -0.12f, 0.78f);
            }
            break;
        case SP_PRONE:
            horizontalBody = true;
            pelvis = P(-0.5f, 0, 0.14f); chest = P(0.05f, 0, 0.21f); neck = P(0.14f, 0, 0.26f); head = P(0.26f, 0, 0.33f);
            for (int s = 0; s < 2; s++) {
                float sg = s == 0 ? 1.0f : -1.0f;
                hip[s] = P(-0.5f, sg * 0.1f, 0.13f);
                knee[s] = P(-0.95f, sg * 0.16f, 0.08f);
                ank[s] = P(-1.42f, sg * 0.2f, 0.08f);
                toe[s] = ank[s] + P(-0.04f, 0, -0.06f);
                sh[s] = P(0.05f, sg * 0.2f, 0.22f);
                el[s] = P(0.28f, sg * 0.24f, 0.05f);
                hand[s] = P(0.45f, sg * 0.07f, 0.17f);
            }
            gunA = P(0.12f, -0.05f, 0.22f); gunB = P(weapon == W_ATRIFLE ? 2.0f : 1.3f, -0.05f, 0.26f);
            break;
        case SP_DIG: { // kneeling, driving an entrenching tool into the ground
            float sw = std::sin(phase);
            pelvis = P(-0.1f, 0, 0.55f); chest = P(0.2f, 0, 0.97f); neck = P(0.28f, 0, 1.04f); head = P(0.37f, 0, 1.1f);
            hip[0] = P(-0.1f, 0.1f, 0.55f); knee[0] = P(0.32f, 0.13f, 0.5f); ank[0] = P(0.3f, 0.14f, 0.08f); toe[0] = ank[0] + P(0.15f, 0, -0.04f);
            hip[1] = P(-0.1f, -0.1f, 0.55f); knee[1] = P(-0.1f, -0.12f, 0.06f); ank[1] = P(-0.5f, -0.13f, 0.12f); toe[1] = ank[1] + P(-0.1f, 0, -0.08f);
            sh[0] = P(0.18f, 0.19f, 0.97f); sh[1] = P(0.18f, -0.19f, 0.97f);
            float hz = 0.6f + 0.2f * sw, hx = 0.48f + 0.1f * sw;
            hand[0] = P(hx, 0.05f, hz); hand[1] = P(hx - 0.14f, -0.04f, hz + 0.2f);
            el[0] = P(0.3f, 0.24f, 0.74f + 0.1f * sw); el[1] = P(0.2f, -0.26f, 0.86f + 0.1f * sw);
            gunA = hand[1] + P(-0.04f, 0, 0.06f);
            gunB = P(hx + 0.3f, 0.02f, 0.04f + 0.18f * std::max(0.0f, sw));
            break;
        }
        case SP_DEAD: { // lying on his back, limbs sprawled, the rifle dropped beside him
            horizontalBody = true;
            pelvis = P(-0.45f, 0, 0.1f); chest = P(0.05f, 0, 0.12f); neck = P(0.15f, 0, 0.12f); head = P(0.28f, 0.05f, 0.12f);
            for (int s = 0; s < 2; s++) {
                float sg = s == 0 ? 1.0f : -1.0f;
                hip[s] = P(-0.45f, sg * 0.1f, 0.1f);
                knee[s] = P(-0.9f, sg * (s ? 0.3f : 0.15f), s ? 0.08f : 0.25f);
                ank[s] = P(-1.35f, sg * (s ? 0.42f : 0.2f), 0.06f);
                toe[s] = ank[s] + P(0.02f, 0, 0.13f);
                sh[s] = P(0.05f, sg * 0.2f, 0.12f);
            }
            el[0] = P(0.18f, 0.5f, 0.06f); hand[0] = P(0.42f, 0.66f, 0.05f);
            el[1] = P(-0.18f, -0.42f, 0.06f); hand[1] = P(-0.42f, -0.5f, 0.05f);
            gunA = P(0.15f, 0.8f, 0.04f); gunB = P(-0.95f, 0.95f, 0.04f);
            break;
        }
        default: // SP_SEATED (z = seat height)
            pelvis = P(0, 0, 0.08f); chest = P(0.02f, 0, 0.56f); neck = P(0.03f, 0, 0.64f); head = P(0.04f, 0, 0.77f);
            for (int s = 0; s < 2; s++) {
                float sg = s == 0 ? 1.0f : -1.0f;
                hip[s] = P(0, sg * 0.1f, 0.06f);
                knee[s] = P(0.42f, sg * 0.11f, 0.1f);
                ank[s] = P(0.44f, sg * 0.11f, -0.32f);
                toe[s] = ank[s] + P(0.14f, 0, -0.03f);
                sh[s] = P(0.02f, sg * 0.2f, 0.56f);
                el[s] = P(0.12f, sg * 0.24f, 0.32f);
                hand[s] = P(0.36f, sg * 0.09f, 0.3f);
            }
            gunA = P(0.38f, 0.0f, -0.15f); gunB = P(0.44f, 0.0f, 0.92f);
            break;
    }
    bool detail = iso.cam.zoom > 0.6f;
    // legs and boots
    for (int s = 0; s < 2; s++) {
        iso.rod(f, hip[s], knee[s], 0.16f * k, trousers);
        iso.rod(f, knee[s], ank[s], 0.13f * k, de ? boots : trousers); // German jackboots / Soviet puttees
        iso.rod(f, ank[s], toe[s], 0.11f * k, boots);
    }
    // torso with belt, kit on the back
    iso.cyl(f, pelvis, chest, 0.15f * k, 0.18f * k, 6, tunic, TX_CLOTH, true);
    P3 bA = pelvis + (chest - pelvis) * 0.18f, bB = pelvis + (chest - pelvis) * 0.28f;
    iso.cyl(f, bA, bB, 0.158f * k, 0.162f * k, 6, webbing, TX_WHITE, false);
    iso.rod(f, sh[0], sh[1], 0.13f * k, tunic);
    if (detail) {
        P3 up = norm3(chest - pelvis);
        P3 back = horizontalBody ? P3{0, 0, 1} : P3{-1, 0, 0};
        P3 c0 = pelvis + (chest - pelvis) * 0.45f + back * (0.17f * k), c1 = c0 + up * (0.25f * k);
        iso.cyl(f, c0, c1, 0.09f * k, 0.09f * k, 4, de ? M(Color(0.45f, 0.4f, 0.28f)) : webbing, TX_CANVAS, true); // pack / bread bag
    }
    // arms
    for (int s = 0; s < 2; s++) {
        iso.rod(f, sh[s], el[s], 0.11f * k, tunic);
        iso.rod(f, el[s], hand[s], 0.095f * k, tunic);
        if (detail) iso.rod(f, hand[s] - (hand[s] - el[s]) * 0.15f, hand[s] + (hand[s] - el[s]) * 0.12f, 0.085f * k, skin);
    }
    // head and helmet
    iso.rod(f, neck, neck + (head - neck) * 0.6f, 0.09f * k, skin);
    P3 hd = head;
    iso.cyl(f, hd - P(0, 0, 0.1f), hd + P(0, 0, 0.02f), 0.085f * k, 0.105f * k, 6, skin);
    if (de) { // Stahlhelm: flared skirt and a deep dome
        iso.cyl(f, hd - P(0, 0, 0.03f), hd + P(0, 0, 0.03f), 0.16f * k, 0.13f * k, 8, helmet, TX_WHITE, true);
        iso.dome(f, hd.x, hd.y, hd.z + 0.03f * k, 0.13f * k, 0.13f * k, 0.1f * k, 8, helmet);
    } else { // SSh-40: rounder dome with a small brim
        iso.cyl(f, hd - P(0, 0, 0.0f), hd + P(0, 0, 0.02f), 0.14f * k, 0.13f * k, 8, helmet, TX_WHITE, true);
        iso.dome(f, hd.x, hd.y, hd.z + 0.02f * k, 0.13f * k, 0.13f * k, 0.13f * k, 8, helmet);
    }
    // weapon
    if (pose == SP_LOADER) {
        iso.cyl(f, P(0.18f, 0, 0.74f), P(0.62f, 0, 0.72f), 0.05f * k, 0.03f * k, 6, M(Color(0.75f, 0.6f, 0.25f))); // brass shell
    } else if (pose == SP_DIG) { // entrenching tool: wooden haft, steel blade
        P3 bl = gunA + (gunB - gunA) * 0.78f;
        iso.rod(f, gunA, bl, 0.04f * k, wood);
        iso.rod(f, bl, gunB, 0.12f * k, metal);
    } else if (gun) {
        if (weapon == W_MG) {
            iso.rod(f, gunA, gunB, 0.08f * k, metal);
            P3 bp = gunA + (gunB - gunA) * 0.8f;
            if (pose == SP_PRONE) {
                iso.rod(f, bp, bp + P(0.05f, 0.14f, -bp.z / k), 0.03f * k, metal);
                iso.rod(f, bp, bp + P(0.05f, -0.14f, -bp.z / k), 0.03f * k, metal);
            }
        } else if (weapon == W_ATRIFLE) {
            iso.rod(f, gunA, gunA + (gunB - gunA) * 0.35f, 0.09f * k, wood);
            iso.rod(f, gunA + (gunB - gunA) * 0.35f, gunB, 0.06f * k, metal);
            P3 bp = gunA + (gunB - gunA) * 0.6f;
            if (pose == SP_PRONE) {
                iso.rod(f, bp, bp + P(0.05f, 0.16f, -bp.z / k), 0.03f * k, metal);
                iso.rod(f, bp, bp + P(0.05f, -0.16f, -bp.z / k), 0.03f * k, metal);
            }
        } else {
            P3 mid = gunA + (gunB - gunA) * 0.62f;
            iso.rod(f, gunA, mid, 0.065f * k, wood);
            iso.rod(f, mid, gunB, 0.04f * k, metal);
        }
    }
    g_fx = save;
}

// ------------------------------------------------------------------ train
// rotating wheel with spokes and a crank pin; axis along the local y axis
static void trainWheel(Iso& iso, const Xf& f, float x, float z, float y0, float y1, float r, float rot, Color rim, Color body, bool detail) {
    iso.cyl(f, {x, y0, z}, {x, y1, z}, r, r, detail ? 12 : 8, rim, TX_STEEL, true);
    if (!detail) return;
    float out = y1 > y0 ? 0.003f : -0.003f;
    discY(iso, f, x, z, y1 + out, r * 0.84f, 12, body);
    Color spoke = rim;
    for (int i = 0; i < 3; i++) {
        float a = rot + i * PI_F / 3;
        P3 p0 = {x + std::cos(a) * r * 0.8f, y1 + out * 2, z + std::sin(a) * r * 0.8f};
        P3 p1 = {x - std::cos(a) * r * 0.8f, y1 + out * 2, z - std::sin(a) * r * 0.8f};
        iso.rod(f, p0, p1, r * 0.12f, spoke);
    }
}

static void bogie(Iso& iso, const Xf& f, float x, float dist, bool detail) {
    Color steel = Color(0.3f, 0.3f, 0.3f);
    float r = 0.12f;
    float rot = -dist / r;
    for (int s = -1; s <= 1; s += 2)
        for (int a = -1; a <= 1; a += 2)
            trainWheel(iso, f, x + a * 0.2f, r, s * 0.33f, s * 0.38f, r, rot, steel, steel * 1.3f, detail);
    iso.boxL(f, x - 0.3f, x + 0.3f, -0.42f, -0.38f, 0.08f, 0.2f, steel, TX_STEEL);
    iso.boxL(f, x - 0.3f, x + 0.3f, 0.38f, 0.42f, 0.08f, 0.2f, steel, TX_STEEL);
}

static void locomotive(Iso& iso, const Xf& f, float dist, bool detail) {
    Color black = Color(0.27f, 0.27f, 0.29f);
    Color red = Color(0.62f, 0.12f, 0.09f);
    Color steel = Color(0.5f, 0.5f, 0.5f);
    // frame and buffer beams
    iso.boxL(f, -1.12f, 1.12f, -0.3f, 0.3f, 0.2f, 0.33f, black, TX_STEEL);
    iso.boxL(f, 1.1f, 1.16f, -0.38f, 0.38f, 0.2f, 0.36f, red);
    iso.boxL(f, -1.16f, -1.1f, -0.38f, 0.38f, 0.2f, 0.36f, red);
    for (int s = -1; s <= 1; s += 2) {
        iso.cyl(f, {1.16f, s * 0.27f, 0.28f}, {1.26f, s * 0.27f, 0.28f}, 0.04f, 0.05f, 6, black);
        iso.cyl(f, {-1.16f, s * 0.27f, 0.28f}, {-1.26f, s * 0.27f, 0.28f}, 0.04f, 0.05f, 6, black);
    }
    // wheels: leading pony truck + 4 coupled driving wheels (red, as on DRG/NKPS engines)
    float dr = 0.2f;
    float rot = -dist / dr;
    static const float wx[4] = {0.56f, 0.12f, -0.32f, -0.76f};
    for (int s = -1; s <= 1; s += 2) {
        trainWheel(iso, f, 0.95f, 0.12f, s * 0.33f, s * 0.38f, 0.12f, -dist / 0.12f, black, red, detail);
        for (int i = 0; i < 4; i++) trainWheel(iso, f, wx[i], dr, s * 0.33f, s * 0.38f, dr, rot, black, red, detail);
        // coupling rod through the crank pins (the two sides are 90 degrees apart) and the connecting rod
        float ph = rot + (s > 0 ? 0 : PI_F * 0.5f);
        float px = std::cos(ph) * dr * 0.5f, pz = std::sin(ph) * dr * 0.5f;
        float ry = s * 0.405f;
        iso.boxL(f, wx[3] + px - 0.02f, wx[0] + px + 0.02f, ry - 0.012f, ry + 0.012f, dr + pz - 0.018f, dr + pz + 0.018f, steel, TX_STEEL);
        float cross = 0.9f + px * 0.3f; // crosshead slides in the guide
        iso.rod(f, {cross, ry + s * 0.02f, 0.3f}, {wx[1] + px, ry + s * 0.02f, dr + pz}, 0.03f, steel);
        // cylinder
        iso.cyl(f, {0.82f, s * 0.4f, 0.32f}, {1.05f, s * 0.4f, 0.32f}, 0.075f, 0.075f, 8, black, TX_STEEL);
    }
    // boiler, smokebox, chimney and domes
    iso.cyl(f, {-0.3f, 0, 0.62f}, {0.92f, 0, 0.62f}, 0.27f, 0.27f, 14, black, TX_STEEL);
    iso.cyl(f, {0.92f, 0, 0.62f}, {1.08f, 0, 0.62f}, 0.29f, 0.29f, 14, Color(0.2f, 0.2f, 0.21f), TX_STEEL);
    iso.cyl(f, {1.07f, 0, 0.62f}, {1.1f, 0, 0.62f}, 0.2f, 0.2f, 12, Color(0.16f, 0.16f, 0.16f));
    iso.cyl(f, {0.68f, 0, 0.8f}, {0.68f, 0, 1.06f}, 0.075f, 0.09f, 10, Color(0.18f, 0.18f, 0.18f));
    iso.cyl(f, {0.68f, 0, 1.06f}, {0.68f, 0, 1.11f}, 0.1f, 0.1f, 10, Color(0.18f, 0.18f, 0.18f));
    // boiler bands
    for (int i = 0; i < 3; i++) iso.cyl(f, {0.0f + i * 0.35f, 0, 0.62f}, {0.025f + i * 0.35f, 0, 0.62f}, 0.275f, 0.275f, 14, Color(0.55f, 0.5f, 0.35f));
    iso.dome(f, 0.25f, 0, 0.84f, 0.1f, 0.1f, 0.12f, 10, black);
    iso.dome(f, -0.05f, 0, 0.84f, 0.08f, 0.08f, 0.08f, 10, black);
    // side water tanks along the boiler (tank engine), smoke deflectors
    for (int s = -1; s <= 1; s += 2) {
        iso.boxL(f, -0.25f, 0.62f, s * 0.2f, s * 0.38f, 0.33f, 0.72f, black, TX_STEEL);
        iso.boxL(f, 0.82f, 1.05f, s * 0.36f, s * 0.38f, 0.45f, 0.86f, black);
    }
    // cab with windows, coal bunker behind it
    iso.boxL(f, -0.78f, -0.28f, -0.38f, 0.38f, 0.33f, 1.02f, black, TX_STEEL);
    float roof[8] = {-0.82f, 1.02f, -0.24f, 1.02f, -0.24f, 1.06f, -0.82f, 1.06f};
    (void)roof;
    iso.boxL(f, -0.84f, -0.22f, -0.4f, 0.4f, 1.02f, 1.06f, Color(0.18f, 0.18f, 0.19f));
    for (int s = -1; s <= 1; s += 2) iso.boxL(f, -0.7f, -0.4f, s * 0.38f - 0.003f, s * 0.38f + 0.003f, 0.7f, 0.92f, Color(0.35f, 0.4f, 0.45f), TX_GLASS);
    iso.boxL(f, -1.1f, -0.78f, -0.34f, 0.34f, 0.33f, 0.8f, black, TX_STEEL);
    iso.boxL(f, -1.06f, -0.82f, -0.3f, 0.3f, 0.8f, 0.86f, Color(0.08f, 0.08f, 0.08f), TX_PILE);
    // lamps and a red stripe on the running board
    iso.cyl(f, {1.1f, 0.2f, 0.42f}, {1.14f, 0.2f, 0.42f}, 0.035f, 0.035f, 6, Color(0.95f, 0.9f, 0.7f));
    iso.cyl(f, {1.1f, -0.2f, 0.42f}, {1.14f, -0.2f, 0.42f}, 0.035f, 0.035f, 6, Color(0.95f, 0.9f, 0.7f));
}

static void wagon(Iso& iso, const Xf& f, Item cargo, int count, float dist, bool detail) {
    Color frame(0.15f, 0.15f, 0.15f);
    bogie(iso, f, 0.62f, dist, detail);
    bogie(iso, f, -0.62f, dist, detail);
    iso.boxL(f, -1.05f, 1.05f, -0.35f, 0.35f, 0.22f, 0.32f, frame, TX_STEEL);
    for (int s = -1; s <= 1; s += 2)
        for (int e = -1; e <= 1; e += 2)
            iso.cyl(f, {e * 1.05f, s * 0.26f, 0.27f}, {e * 1.14f, s * 0.26f, 0.27f}, 0.035f, 0.045f, 6, frame);
    float fill = std::clamp(count / (float)std::max(1, ITEMS[cargo].wagonCap), 0.0f, 1.0f);
    if (cargo == I_ORE || cargo == I_COAL) {
        // open hopper wagon with a heap that shrinks while unloading
        Color body(0.36f, 0.22f, 0.16f);
        iso.boxL(f, -1.0f, 1.0f, -0.4f, 0.4f, 0.32f, 0.36f, body, TX_PLANKS);
        iso.boxL(f, -1.0f, 1.0f, 0.36f, 0.4f, 0.36f, 0.78f, body, TX_PLANKS);
        iso.boxL(f, -1.0f, 1.0f, -0.4f, -0.36f, 0.36f, 0.78f, body, TX_PLANKS);
        iso.boxL(f, 0.96f, 1.0f, -0.36f, 0.36f, 0.36f, 0.78f, body, TX_PLANKS);
        iso.boxL(f, -1.0f, -0.96f, -0.36f, 0.36f, 0.36f, 0.78f, body, TX_PLANKS);
        if (fill > 0.01f) {
            Color c = ITEMS[cargo].col;
            float fp[8] = {-0.95f, -0.35f, 0.95f, -0.35f, 0.95f, 0.35f, -0.95f, 0.35f};
            float top = 0.4f + 0.48f * fill;
            iso.frustum(f, fp, 4, 0.36f, top, 0.55f, c * 1.4f, TX_PILE);
        }
    } else if (cargo == I_WOOD) {
        // flat wagon with stakes and a stack of logs
        iso.boxL(f, -1.0f, 1.0f, -0.38f, 0.38f, 0.32f, 0.37f, Color(0.42f, 0.3f, 0.2f), TX_PLANKS);
        for (int s = -1; s <= 1; s += 2)
            for (int i = -2; i <= 2; i++) iso.boxL(f, i * 0.45f - 0.02f, i * 0.45f + 0.02f, s * 0.36f - 0.02f, s * 0.36f + 0.02f, 0.37f, 0.8f, Color(0.3f, 0.22f, 0.14f));
        int logs = (int)std::ceil(fill * 9);
        int idx = 0;
        for (int row = 0; row < 3 && idx < logs; row++)
            for (int c = 0; c < 4 - row && idx < logs; c++, idx++) {
                float yy = (-0.24f + c * 0.16f + row * 0.08f), zz = 0.45f + row * 0.14f;
                iso.cyl(f, {-0.95f, yy, zz}, {0.95f, yy, zz}, 0.075f, 0.075f, 7, Color(0.55f, 0.38f, 0.22f), TX_PLANKS);
            }
    } else {
        // covered goods wagon (boxcar) with an arched roof
        Color body(0.42f, 0.19f, 0.13f);
        iso.boxL(f, -1.0f, 1.0f, -0.38f, 0.38f, 0.32f, 0.92f, body, TX_PLANKS);
        float roofP[10] = {-0.42f, 0.92f, -0.3f, 0.99f, 0.0f, 1.02f, 0.3f, 0.99f, 0.42f, 0.92f};
        P3 ra[5], rb[5];
        for (int i = 0; i < 5; i++) {
            ra[i] = {-1.03f, roofP[i * 2], roofP[i * 2 + 1]};
            rb[i] = {1.03f, roofP[i * 2], roofP[i * 2 + 1]};
        }
        iso.loft(f, ra, rb, 5, Color(0.35f, 0.35f, 0.35f), TX_ROOF, true, true);
        for (int s = -1; s <= 1; s += 2) iso.boxL(f, -0.25f, 0.25f, s * 0.38f - 0.004f, s * 0.38f + 0.004f, 0.36f, 0.88f, body * 0.8f, TX_PLANKS);
    }
}

void drawTrainModel(Iso& iso, const Train& t) {
    if (t.state < 2) return;
    bool detail = iso.cam.zoom > 0.4f;
    float face = PI_F * 0.5f; // the train runs towards +y
    float ly = t.y - 1.3f;
    if (ly > -4 && ly < MAP_H + 4) locomotive(iso, Xf(1.0f, ly, 0, face), t.dist, detail);
    for (int i = 0; i < (int)t.wagons.size(); i++) {
        float cy = t.y - 1.3f - (i + 1) * 2.35f;
        if (cy < -4 || cy > MAP_H + 4) continue;
        wagon(iso, Xf(1.0f, cy, 0, face), t.wagons[i].first, t.wagons[i].second, t.dist, detail);
    }
}
