// Soldiers drawn as people. A skeleton is posed for each stance (two-bone IK for arms and legs), then dressed:
// smooth-shaded tapered tubes and ellipsoids with a man's proportions (1.78 m), each army's uniform, helmet and
// kit, and the weapon in his hands. Detail drops with his size on screen.
#include <algorithm>
#include <cmath>
#include <vector>

#include "models.h"

namespace {

constexpr float PI = 3.14159265f;
constexpr float MT = 0.40f / 1.8f; // metres -> tiles (as in models.cpp: a man is about 0.4 tiles)

P3 V3(float x, float y, float z) { return P3{x, y, z}; }
float len3(P3 a) { return std::sqrt(dot3(a, a)); }
P3 nrmz(P3 a, P3 fb = P3{0, 0, 1}) {
    float l = len3(a);
    return l > 1e-6f ? a * (1.0f / l) : fb;
}
P3 lerp3(P3 a, P3 b, float t) { return a + (b - a) * t; }
P3 across(P3 v, P3 a) { return v - a * dot3(v, a); } // the part of v square to the unit axis a
P3 yawDir(float yaw, float pitch = 0) { return {std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), std::sin(pitch)}; }
P3 rotZ(P3 p, float a) {
    float c = std::cos(a), s = std::sin(a);
    return {p.x * c - p.y * s, p.x * s + p.y * c, p.z};
}
float smooth01(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
// cos / sin of j * 2pi / n, for the rings of every part (n up to 32)
struct Ring {
    float c[32], s[32];
};
const Ring& ring(int n) {
    static Ring tab[33];
    static bool done[33] = {};
    n = std::clamp(n, 3, 32);
    if (!done[n]) {
        for (int j = 0; j < n; j++) { tab[n].c[j] = std::cos(j * 2 * PI / n); tab[n].s[j] = std::sin(j * 2 * PI / n); }
        done[n] = true;
    }
    return tab[n];
}
// any unit vector square to a
P3 perpTo(P3 a) { return nrmz(std::fabs(a.z) < 0.9f ? cross3(a, V3(0, 0, 1)) : cross3(a, V3(1, 0, 0))); }

// two-bone IK: the joint between root and end (bones l1, l2), bent toward `hint`; end is pulled in if out of reach
void solveIK(P3 root, P3& end, float l1, float l2, P3 hint, P3& joint) {
    P3 d = end - root;
    float dl = len3(d);
    P3 dn = nrmz(d, V3(0, 0, -1));
    float dc = std::clamp(dl, std::fabs(l1 - l2) + 0.01f, l1 + l2 - 0.005f);
    end = root + dn * dc;
    float a = (l1 * l1 - l2 * l2 + dc * dc) / (2 * dc);
    float h = std::sqrt(std::max(0.0f, l1 * l1 - a * a));
    P3 hp = across(hint, dn);
    hp = len3(hp) > 1e-4f ? nrmz(hp) : perpTo(dn);
    joint = root + dn * a + hp * h;
}

// ------------------------------------------------------------------ drawing
struct Sec {
    float t, w, d, fo; // along the part (0..1), half width (side), half depth (front), offset toward the front
};

struct Painter {
    Iso& iso;
    Xf f;
    float hit = 0, alpha = 1;
    int seg = 8;   // around a limb
    std::vector<P3> pts, nrm;
    std::vector<V2> sv;
    std::vector<Color> sc;

    Painter(Iso& i, const Xf& x) : iso(i), f(x) {}
    Color tint(Color c) const {
        if (hit > 0) {
            float k = hit * 0.6f;
            c = Color(c.r + (1 - c.r) * k, c.g + (1 - c.g) * k, c.b + (1 - c.b) * k, c.a);
        }
        c.a *= alpha;
        return c;
    }
    void vert(P3 p, P3 n, Color c, V2& s, Color& col) const {
        P3 w = iso.tp(f(p * MT));
        P3 wn = iso.tn(P3{n.x * f.ca - n.y * f.sa, n.x * f.sa + n.y * f.ca, n.z});
        s = iso.cam.toScreen(w.x, w.y, w.z);
        if (iso.cam.shadow) { col = c; return; } // the shadow pass only needs the shape
        col = c * shadeFor(nrmz(wn));
        col.a = c.a;
    }
    // rows x cols points with a normal each (Gouraud shaded); cols wrap around when `wrap`
    void grid(int rows, int cols, Color c, bool wrap) {
        c = tint(c);
        int N = rows * cols;
        sv.resize(N);
        sc.resize(N);
        for (int i = 0; i < N; i++) vert(pts[i], nrm[i], c, sv[i], sc[i]);
        static const float uv[6] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
        int cmax = wrap ? cols : cols - 1;
        for (int r = 0; r + 1 < rows; r++)
            for (int j = 0; j < cmax; j++) {
                int j2 = (j + 1) % cols;
                int a = r * cols + j, b = r * cols + j2, cc = (r + 1) * cols + j2, d = (r + 1) * cols + j;
                iso.b.triT(TX_WHITE, sv[a], sv[b], sv[cc], uv, sc[a], sc[b], sc[cc]);
                iso.b.triT(TX_WHITE, sv[a], sv[cc], sv[d], uv, sc[a], sc[cc], sc[d]);
            }
    }
    // normals of the current grid from its own shape, pointing away from `centre`
    void autoNormals(int rows, int cols, bool wrap, P3 centre) {
        nrm.resize(pts.size());
        for (int r = 0; r < rows; r++)
            for (int j = 0; j < cols; j++) {
                int jl = wrap ? (j + cols - 1) % cols : std::max(0, j - 1), jr = wrap ? (j + 1) % cols : std::min(cols - 1, j + 1);
                int ru = std::max(0, r - 1), rd = std::min(rows - 1, r + 1);
                P3 du = pts[r * cols + jr] - pts[r * cols + jl], dv = pts[rd * cols + j] - pts[ru * cols + j];
                P3 n = cross3(du, dv);
                P3 out = pts[r * cols + j] - centre;
                if (len3(n) < 1e-9f) n = out;
                if (dot3(n, out) < 0) n = n * -1.0f;
                nrm[r * cols + j] = nrmz(n);
            }
    }
    // a tapered tube from a to b with elliptical sections; `front` picks which way the depth (d) faces.
    // Closed ends become small rounded caps.
    void tube(P3 a, P3 b, P3 front, const Sec* s, int ns, Color c, bool capA = true, bool capB = true, int sg = 0) {
        if (sg <= 0) sg = seg;
        P3 A = b - a;
        float L = len3(A);
        if (L < 1e-5f) return;
        A = A * (1.0f / L);
        P3 F = across(front, A);
        F = len3(F) > 1e-4f ? nrmz(F) : perpTo(A);
        P3 S = cross3(A, F);
        int rows = ns + (capA ? 1 : 0) + (capB ? 1 : 0);
        pts.resize(rows * sg);
        nrm.resize(rows * sg);
        int r = 0;
        auto cap = [&](const Sec& q, float sign) {
            P3 cpt = a + A * (q.t * L) + F * q.fo + A * (sign * 0.35f * std::min(q.w, q.d));
            for (int j = 0; j < sg; j++) { pts[r * sg + j] = cpt; nrm[r * sg + j] = A * sign; }
            r++;
        };
        if (capA) cap(s[0], -1);
        for (int i = 0; i < ns; i++) {
            const Sec& q = s[i];
            const Sec& qa = s[std::max(0, i - 1)];
            const Sec& qb = s[std::min(ns - 1, i + 1)];
            float dt = std::max(1e-4f, (qb.t - qa.t) * L);
            float slope = ((qb.w + qb.d) - (qa.w + qa.d)) * 0.5f / dt;
            P3 ctr = a + A * (q.t * L) + F * q.fo;
            const Ring& R = ring(sg);
            float iw = 1.0f / q.w, id = 1.0f / q.d;
            for (int j = 0; j < sg; j++) {
                float cs = R.c[j], sn = R.s[j];
                pts[r * sg + j] = ctr + S * (cs * q.w) + F * (sn * q.d);
                P3 n = S * (cs * iw) + F * (sn * id);
                nrm[r * sg + j] = n * (1.0f / len3(n)) - A * slope; // (the light normalises it)
            }
            r++;
        }
        if (capB) cap(s[ns - 1], 1);
        grid(rows, sg, c, true);
    }
    void rodT(P3 a, P3 b, float ra, float rb, Color c, int sg = 0, P3 front = V3(0, 0, 1)) {
        Sec s[2] = {{0, ra, ra, 0}, {1, rb, rb, 0}};
        tube(a, b, front, s, 2, c, true, true, sg);
    }
    // ellipsoid with half axes X, Y, Z (vectors); phi0 > -pi/2 cuts off the bottom
    void blob(P3 c, P3 X, P3 Y, P3 Z, Color col, int rings = 0, int sg = 0, float phi0 = -PI / 2) {
        if (sg <= 0) sg = seg;
        if (rings <= 0) rings = std::max(3, seg / 2);
        float x2 = dot3(X, X), y2 = dot3(Y, Y), z2 = dot3(Z, Z);
        if (x2 < 1e-12f || y2 < 1e-12f || z2 < 1e-12f) return;
        int rows = rings + 1;
        pts.resize(rows * sg);
        nrm.resize(rows * sg);
        const Ring& R = ring(sg);
        float ix = 1.0f / x2, iy = 1.0f / y2, iz = 1.0f / z2;
        for (int r = 0; r < rows; r++) {
            float ph = phi0 + (PI / 2 - phi0) * r / rings;
            float cp = std::cos(ph), sp = std::sin(ph);
            for (int j = 0; j < sg; j++) {
                float ct = R.c[j], st = R.s[j];
                pts[r * sg + j] = c + X * (cp * ct) + Y * (cp * st) + Z * sp;
                nrm[r * sg + j] = X * (cp * ct * ix) + Y * (cp * st * iy) + Z * (sp * iz);
            }
        }
        grid(rows, sg, col, true);
    }
    // box with half-axis vectors (flat faces)
    void box(P3 c, P3 X, P3 Y, P3 Z, Color col) {
        const P3 ax[3] = {X, Y, Z};
        for (int k = 0; k < 3; k++)
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                P3 n = ax[k] * (float)sgn, u = ax[(k + 1) % 3], v = ax[(k + 2) % 3];
                P3 o = c + n;
                pts.assign({o - u - v, o + u - v, o - u + v, o + u + v});
                P3 nn = nrmz(n);
                nrm.assign({nn, nn, nn, nn});
                grid(2, 2, col, false);
            }
    }
};

// ------------------------------------------------------------------ the skeleton
struct Skel {
    P3 pelvis{0, 0, 0.95f}, chest{0, 0, 1.43f}, head{0.02f, 0, 1.64f}; // chest = between the shoulder joints
    P3 fHip{1, 0, 0}, fChest{1, 0, 0}, fHead{1, 0, 0};                 // which way hips, shoulders and face point
    P3 ankle[2], toe[2], kneeHint[2];                                    // 0 = left, 1 = right
    P3 hand[2], elbowHint[2];
    bool gun = false;      // holding the weapon (butt gB, along gD, its top gU)
    P3 gB, gD{1, 0, 0}, gU{0, 0, 1};
    bool bipod = false;    // MG / AT rifle down on its bipod
    bool gunLoose = false; // dropped beside a dead man
    bool shell = false;    // a loader carrying a round
    bool spade = false;    // digging
    P3 spA, spB;
};

// where the hands hold each weapon (0 = left hand, 1 = right)
float gunLen(int w, bool de) {
    if (w == W_MG) return de ? 1.22f : 1.27f;
    if (w == W_ATRIFLE) return de ? 1.62f : 2.0f;
    return de ? 1.11f : 1.23f;
}
void grips(int w, const Skel& k, P3& left, P3& right) {
    float rt = w == W_ATRIFLE ? 0.24f : (w == W_MG ? 0.3f : 0.29f);
    float lt = w == W_ATRIFLE ? 0.06f : (w == W_MG ? 0.1f : 0.62f);
    right = k.gB + k.gD * rt - k.gU * 0.05f;
    left = w == W_MG || w == W_ATRIFLE ? k.gB + k.gD * lt + k.gU * 0.02f : k.gB + k.gD * lt - k.gU * 0.03f;
}

// legs of a walking / running man; phase in radians (one cycle = two steps)
void gait(Skel& k, float ph, float stride, float lift, float stanceW) {
    for (int s = 0; s < 2; s++) {
        float p = ph + (s ? PI : 0);
        float sy = s == 0 ? 1.0f : -1.0f;
        float swing = std::max(0.0f, std::cos(p)); // the foot moves forward in the air while cos > 0
        k.ankle[s] = V3(stride * std::sin(p), sy * stanceW, 0.08f + swing * lift);
        float toeUp = swing * 0.35f - (std::sin(p) < -0.6f ? 0.3f : 0.0f);
        k.toe[s] = k.ankle[s] + nrmz(V3(1, sy * 0.12f, toeUp)) * 0.2f;
        k.kneeHint[s] = V3(1, 0, 0);
    }
}

void poseRifleCarry(Skel& k, float lean) { // port arms: diagonal across the chest
    k.gun = true;
    k.gB = k.pelvis + V3(0.15f + lean * 0.3f, -0.13f, -0.02f);
    k.gD = nrmz(V3(0.28f + lean, 0.42f, 0.86f));
    k.gU = nrmz(across(V3(1, 0, 0), k.gD));
}

void makePose(Skel& k, int pose, float ph, int weapon, bool de, int variant) {
    bool gun = weapon != W_NONE;
    for (int s = 0; s < 2; s++) {
        float sy = s == 0 ? 1.0f : -1.0f;
        k.ankle[s] = V3(0.0f, sy * 0.12f, 0.08f);
        k.toe[s] = k.ankle[s] + nrmz(V3(1, sy * 0.18f, 0)) * 0.2f;
        k.kneeHint[s] = V3(1, 0, 0);
        k.elbowHint[s] = V3(-0.3f, sy * 0.6f, -1);
        k.hand[s] = V3(0.03f, sy * 0.25f, 0.8f);
    }
    switch (pose) {
        case SP_STAND:
        case SP_WALK:
        case SP_RUN:
        case SP_CROUCH:
        case SP_CROUCHWALK: {
            bool run = pose == SP_RUN, crouch = pose == SP_CROUCH || pose == SP_CROUCHWALK;
            bool move = pose == SP_WALK || run || pose == SP_CROUCHWALK;
            float lean = run ? 0.22f : (crouch ? 0.42f : 0.03f);
            float pz = crouch ? 0.64f : 0.95f;
            if (move) {
                float stride = run ? 0.5f : (crouch ? 0.26f : 0.3f);
                gait(k, ph, stride, run ? 0.26f : (crouch ? 0.1f : 0.12f), 0.1f);
                float bob = std::fabs(std::cos(ph));
                pz = crouch ? 0.6f + 0.03f * bob : (run ? 0.86f + 0.08f * bob : 0.9f + 0.045f * bob);
                if (crouch) for (int s = 0; s < 2; s++) k.ankle[s].x += 0.05f;
            } else if (crouch) {
                k.ankle[0] = V3(0.24f, 0.15f, 0.08f); k.toe[0] = k.ankle[0] + V3(0.2f, 0.02f, 0);
                k.ankle[1] = V3(-0.2f, -0.15f, 0.12f); k.toe[1] = k.ankle[1] + nrmz(V3(0.8f, -0.2f, -0.45f)) * 0.2f;
            }
            k.pelvis = V3(crouch ? -0.06f : 0.0f, 0, pz);
            float tw = move ? 0.12f * std::sin(ph) : 0.0f; // hips and shoulders twist against each other
            k.fHip = yawDir(-tw);
            k.fChest = yawDir(tw * 0.8f);
            k.chest = k.pelvis + nrmz(V3(lean, 0, 1)) * 0.48f;
            k.head = k.chest + nrmz(V3(lean * 0.6f + 0.05f, 0, 1)) * 0.21f;
            k.fHead = nrmz(V3(1, 0, crouch ? 0.15f : (run ? 0.1f : -0.05f)));
            if (gun) {
                if (crouch) { // at the ready, pointing ahead and a little down
                    k.gun = true;
                    k.gB = k.chest + V3(0.06f, -0.15f, -0.12f);
                    k.gD = nrmz(V3(1, 0.06f, -0.16f));
                    k.gU = nrmz(across(V3(0, 0, 1), k.gD));
                } else poseRifleCarry(k, run ? 0.25f : 0.0f);
                if (weapon == W_MG || weapon == W_ATRIFLE) { // heavy weapon on the right shoulder
                    k.gB = k.chest + V3(-0.35f, -0.2f, 0.02f);
                    k.gD = nrmz(V3(1, 0.0f, run ? -0.3f : -0.18f));
                    k.gU = nrmz(across(V3(0, 0, 1), k.gD));
                    k.hand[1] = k.gB + k.gD * 0.55f - k.gU * 0.03f;
                    k.hand[0] = k.chest + V3(0.1f, 0.25f, -0.55f) + V3(-0.25f * std::sin(ph), 0, 0);
                    k.elbowHint[1] = V3(0, -1, -0.5f);
                } else {
                    grips(weapon, k, k.hand[0], k.hand[1]);
                    k.elbowHint[0] = V3(0, 0.6f, -1);
                    k.elbowHint[1] = V3(-0.2f, -1, -0.8f);
                }
                if (move && !crouch) { // the rifle rides with the step
                    float b = 0.02f * std::sin(ph * 2);
                    k.gB.z += b; k.hand[0].z += b; k.hand[1].z += b;
                }
            } else {
                float sw = move ? std::sin(ph) * (run ? 0.5f : 0.3f) : 0.0f;
                for (int s = 0; s < 2; s++) {
                    float sy = s == 0 ? 1.0f : -1.0f;
                    P3 sh = k.chest + V3(0, sy * 0.2f, -0.03f);
                    float a = -sy * sw; // arms swing against the legs
                    k.hand[s] = sh + V3(std::sin(a) * 0.55f + (run ? 0.12f : 0.0f), sy * 0.06f, -std::cos(a) * 0.55f + (run ? 0.2f : 0.0f));
                    k.elbowHint[s] = V3(run ? -1.0f : -0.4f, sy * 0.2f, run ? -0.2f : -1.0f);
                }
            }
            break;
        }
        case SP_AIM: { // standing, rifle in the shoulder, the body turned side-on
            k.pelvis = V3(0.0f, 0.0f, 0.93f);
            k.fHip = yawDir(-0.65f);
            k.fChest = yawDir(-0.5f);
            k.chest = k.pelvis + nrmz(V3(0.06f, 0.0f, 1)) * 0.48f;
            k.head = k.chest + V3(0.08f, -0.06f, 0.18f);
            k.fHead = nrmz(V3(1, 0.15f, -0.12f));
            k.ankle[0] = V3(0.24f, 0.13f, 0.08f); k.toe[0] = k.ankle[0] + nrmz(V3(1, 0.25f, 0)) * 0.2f;
            k.ankle[1] = V3(-0.22f, -0.15f, 0.08f); k.toe[1] = k.ankle[1] + nrmz(V3(0.35f, -1, 0)) * 0.2f;
            k.kneeHint[1] = V3(0.3f, -1, 0);
            k.gun = gun;
            k.gB = k.chest + V3(-0.02f, -0.08f, 0.06f);
            k.gD = nrmz(V3(1, 0.02f, 0.01f));
            k.gU = V3(0, 0, 1);
            if (weapon == W_MG || weapon == W_ATRIFLE) k.gB = k.gB + V3(0, 0, -0.08f); // firing from the hip / shoulder
            grips(weapon, k, k.hand[0], k.hand[1]);
            k.elbowHint[0] = V3(0, 0.3f, -1);
            k.elbowHint[1] = V3(0, -1, -0.4f);
            break;
        }
        case SP_KNEEL:
        case SP_LOADER: { // right knee down, left foot planted
            k.pelvis = V3(-0.12f, 0.0f, 0.57f);
            k.fHip = yawDir(-0.35f);
            k.fChest = yawDir(pose == SP_LOADER ? 0.0f : -0.45f);
            k.chest = k.pelvis + nrmz(V3(0.18f, 0, 1)) * 0.48f;
            k.head = k.chest + V3(0.07f, -0.04f, 0.19f);
            k.fHead = nrmz(V3(1, 0.1f, -0.08f));
            k.ankle[0] = V3(0.3f, 0.12f, 0.08f); k.toe[0] = k.ankle[0] + nrmz(V3(1, 0.1f, 0)) * 0.2f;
            k.kneeHint[0] = V3(1, 0, 1);
            k.ankle[1] = V3(-0.52f, -0.16f, 0.12f); k.toe[1] = k.ankle[1] + nrmz(V3(-0.6f, 0, -0.8f)) * 0.18f;
            k.kneeHint[1] = V3(0.6f, 0, -1);
            if (pose == SP_LOADER) {
                k.shell = true;
                k.hand[0] = k.chest + V3(0.32f, 0.1f, -0.3f);
                k.hand[1] = k.chest + V3(0.32f, -0.1f, -0.3f);
                k.elbowHint[0] = V3(0, 1, -1); k.elbowHint[1] = V3(0, -1, -1);
            } else if (gun) {
                k.gun = true;
                k.gB = k.chest + V3(-0.02f, -0.08f, 0.06f);
                k.gD = nrmz(V3(1, 0.02f, 0.0f));
                k.gU = V3(0, 0, 1);
                if (variant % 2) { // waiting: rifle at the ready on the knee
                    k.gB = k.chest + V3(0.04f, -0.15f, -0.22f);
                    k.gD = nrmz(V3(1, 0.15f, 0.35f));
                    k.gU = nrmz(across(V3(0, 0, 1), k.gD));
                    k.fChest = yawDir(-0.1f);
                    k.fHead = nrmz(V3(1, 0.1f, 0.0f));
                }
                grips(weapon, k, k.hand[0], k.hand[1]);
                k.elbowHint[0] = V3(0, 0.3f, -1);
                k.elbowHint[1] = V3(0, -1, -0.4f);
            } else { // hands on the gun's traverse wheel
                k.hand[0] = k.chest + V3(0.35f, 0.1f, -0.42f);
                k.hand[1] = k.chest + V3(0.35f, -0.1f, -0.42f);
            }
            break;
        }
        case SP_PRONE:
        case SP_CRAWL: { // lying on the belly, up on the elbows
            bool crawl = pose == SP_CRAWL;
            float c = crawl ? std::sin(ph) : 0.0f;
            k.pelvis = V3(-0.52f, 0.0f, 0.15f);
            k.chest = V3(0.0f, 0.0f, 0.25f);
            k.fHip = V3(0, 0, -1);
            k.fChest = nrmz(V3(0.25f, 0, -1));
            k.head = V3(0.16f, -0.02f, 0.38f);
            k.fHead = nrmz(V3(1, 0.05f, -0.05f));
            for (int s = 0; s < 2; s++) {
                float sy = s == 0 ? 1.0f : -1.0f;
                float cs = crawl ? sy * c : 0.0f;
                k.ankle[s] = V3(-1.36f + 0.3f * std::max(0.0f, cs), sy * (0.22f + 0.1f * std::max(0.0f, cs)), 0.09f);
                k.toe[s] = k.ankle[s] + nrmz(V3(0.1f, sy * 0.3f, -1)) * 0.18f;
                k.kneeHint[s] = V3(0, sy * 0.6f, -1);
                k.elbowHint[s] = V3(-0.2f, sy * 0.6f, -1);
            }
            k.gun = gun;
            k.gB = V3(0.07f, -0.12f, 0.33f);
            k.gD = nrmz(V3(1, 0.02f, 0.02f));
            k.gU = V3(0, 0, 1);
            if (weapon == W_MG || weapon == W_ATRIFLE) {
                k.gB = V3(0.1f, -0.06f, 0.3f);
                k.gD = nrmz(V3(1, 0.0f, -0.01f));
                k.bipod = !crawl;
            }
            if (crawl && gun) { // dragging the rifle along, cradled in the arms
                k.gB = V3(0.05f + 0.1f * c, -0.18f, 0.15f);
                k.gD = nrmz(V3(1, 0.1f, 0.02f));
                k.bipod = false;
            }
            grips(weapon, k, k.hand[0], k.hand[1]);
            if (!gun) {
                k.hand[0] = V3(0.45f, 0.18f, 0.05f);
                k.hand[1] = V3(0.45f, -0.18f, 0.05f);
            }
            if (crawl) { k.hand[0].x += 0.15f * c; k.hand[1].x -= 0.15f * c; }
            break;
        }
        case SP_DIG: { // kneeling, driving an entrenching tool into the ground
            float sw = std::sin(ph);
            k.pelvis = V3(-0.12f, 0.0f, 0.57f);
            k.chest = k.pelvis + nrmz(V3(0.55f, 0, 1)) * 0.48f;
            k.head = k.chest + V3(0.13f, 0, 0.15f);
            k.fHead = nrmz(V3(1, 0, -0.6f));
            k.ankle[0] = V3(0.3f, 0.12f, 0.08f); k.toe[0] = k.ankle[0] + V3(0.2f, 0, 0);
            k.kneeHint[0] = V3(1, 0, 1);
            k.ankle[1] = V3(-0.52f, -0.16f, 0.12f); k.toe[1] = k.ankle[1] + nrmz(V3(-0.6f, 0, -0.8f)) * 0.18f;
            k.kneeHint[1] = V3(0.6f, 0, -1);
            float hz = 0.62f + 0.2f * sw, hx = 0.5f + 0.1f * sw;
            k.hand[1] = V3(hx, -0.04f, hz);
            k.hand[0] = V3(hx - 0.14f, 0.05f, hz + 0.2f);
            k.spade = true;
            k.spA = k.hand[0] + V3(-0.05f, 0, 0.08f);
            k.spB = V3(hx + 0.32f, 0.0f, 0.03f + 0.18f * std::max(0.0f, sw));
            break;
        }
        case SP_DEAD: { // three ways to lie, the weapon dropped beside him
            k.gunLoose = gun;
            if (variant % 3 == 0) { // on his back
                k.pelvis = V3(-0.45f, 0, 0.12f); k.chest = V3(0.03f, 0.0f, 0.13f);
                k.fHip = V3(0, 0, 1); k.fChest = V3(0, 0, 1);
                k.head = V3(0.24f, 0.05f, 0.11f); k.fHead = nrmz(V3(0.2f, 0.4f, 1));
                k.ankle[0] = V3(-1.3f, 0.3f, 0.07f); k.ankle[1] = V3(-1.32f, -0.14f, 0.09f);
                k.toe[0] = k.ankle[0] + nrmz(V3(-0.1f, 0.6f, 1)) * 0.18f; k.toe[1] = k.ankle[1] + nrmz(V3(-0.1f, -0.3f, 1)) * 0.18f;
                k.kneeHint[0] = V3(0, 0.3f, 1); k.kneeHint[1] = V3(0, 0, 1);
                k.hand[0] = V3(0.22f, 0.62f, 0.05f); k.hand[1] = V3(-0.25f, -0.46f, 0.05f);
                k.elbowHint[0] = V3(0, 0, 1); k.elbowHint[1] = V3(0, 0, 1);
            } else if (variant % 3 == 1) { // face down, one arm under him
                k.pelvis = V3(-0.45f, 0, 0.13f); k.chest = V3(0.03f, 0.03f, 0.14f);
                k.fHip = V3(0, 0, -1); k.fChest = V3(0, 0, -1);
                k.head = V3(0.25f, 0.0f, 0.12f); k.fHead = nrmz(V3(0.1f, 0.9f, -0.5f));
                k.ankle[0] = V3(-1.32f, 0.22f, 0.08f); k.ankle[1] = V3(-1.25f, -0.28f, 0.08f);
                k.toe[0] = k.ankle[0] + nrmz(V3(0.1f, 0.2f, -1)) * 0.18f; k.toe[1] = k.ankle[1] + nrmz(V3(0.1f, -0.4f, -1)) * 0.18f;
                k.kneeHint[0] = V3(0, 1, -1); k.kneeHint[1] = V3(0, 0, -1);
                k.hand[0] = V3(0.5f, 0.35f, 0.05f); k.hand[1] = V3(-0.1f, -0.1f, 0.05f);
                k.elbowHint[0] = V3(0, 1, 0.3f); k.elbowHint[1] = V3(0, -1, 0.2f);
            } else { // on his side, curled up
                k.pelvis = V3(-0.4f, 0, 0.17f); k.chest = V3(0.05f, 0.08f, 0.19f);
                k.fHip = V3(0, -1, 0); k.fChest = V3(0, -1, 0.2f);
                k.head = V3(0.26f, 0.12f, 0.12f); k.fHead = nrmz(V3(0.3f, -1, 0.1f));
                k.ankle[0] = V3(-0.75f, -0.38f, 0.16f); k.ankle[1] = V3(-0.86f, -0.32f, 0.07f);
                k.toe[0] = k.ankle[0] + nrmz(V3(0.2f, -1, 0)) * 0.18f; k.toe[1] = k.ankle[1] + nrmz(V3(0.2f, -1, -0.2f)) * 0.18f;
                k.kneeHint[0] = V3(0.3f, -1, 0.3f); k.kneeHint[1] = V3(0.3f, -1, 0);
                k.hand[0] = V3(0.3f, -0.3f, 0.12f); k.hand[1] = V3(0.25f, -0.2f, 0.05f);
                k.elbowHint[0] = V3(-0.5f, -1, 0); k.elbowHint[1] = V3(-0.5f, -1, -0.5f);
            }
            k.gB = V3(0.0f, 0.75f + 0.1f * (variant % 2), 0.04f);
            k.gD = nrmz(V3(-1, 0.15f, 0));
            k.gU = V3(0, 0, 1);
            break;
        }
        default: { // SP_SEATED (z = the seat)
            k.pelvis = V3(0, 0, 0.1f);
            k.chest = k.pelvis + nrmz(V3(0.04f, 0, 1)) * 0.48f;
            k.head = k.chest + V3(0.02f, 0, 0.21f);
            for (int s = 0; s < 2; s++) {
                float sy = s == 0 ? 1.0f : -1.0f;
                k.ankle[s] = V3(0.46f, sy * 0.12f, -0.33f);
                k.toe[s] = k.ankle[s] + V3(0.2f, 0, -0.02f);
                k.kneeHint[s] = V3(0, 0, 1);
                k.hand[s] = V3(0.36f, sy * 0.1f, 0.28f);
                k.elbowHint[s] = V3(-0.3f, sy * 0.5f, -1);
            }
            if (gun) { // rifle upright between his knees
                k.gun = true;
                k.gB = V3(0.38f, 0.0f, -0.22f);
                k.gD = nrmz(V3(0.05f, 0, 1));
                k.gU = V3(-1, 0, 0);
                k.hand[1] = k.gB + k.gD * 0.55f;
                k.hand[0] = k.gB + k.gD * 0.75f;
            }
            break;
        }
    }
}

// ------------------------------------------------------------------ the uniform
struct Kit {
    Color tunic, trousers, boots, skin, helmet, belt, leather, canvas, wood, metal, puttee;
};

// lod: 0 a few pixels (and the shadow), 1 the usual battle view, 2 close, 3 the closest zoom
void drawWeapon(Painter& p, const Skel& k, int w, bool de, int lod) {
    if (!(k.gun || k.gunLoose)) return;
    Color wood(0.43f, 0.27f, 0.14f), metal(0.16f, 0.16f, 0.17f), dark(0.1f, 0.1f, 0.1f);
    P3 B = k.gB, D = k.gD, U = k.gU;
    P3 R = nrmz(cross3(D, U)); // the gun's right side
    float L = gunLen(w, de);
    int sg = lod >= 3 ? 6 : 4;
    bool fine = lod >= 3;
    auto at = [&](float t, float up) { return B + D * t + U * up; };
    if (lod <= 1) { // a stock and a barrel
        bool heavy = w == W_MG || w == W_ATRIFLE;
        Sec st[2] = {{0, 0.02f, 0.05f, -0.035f}, {1, 0.018f, 0.024f, -0.01f}};
        p.tube(B, at(heavy ? 0.4f : L * 0.8f, 0), U, st, 2, w == W_MG && de ? dark : (w == W_ATRIFLE ? metal : wood), lod >= 1, lod >= 1, 4);
        p.rodT(at(heavy ? 0.4f : 0.3f, 0), at(L, 0), heavy ? 0.022f : 0.012f, heavy ? 0.014f : 0.009f, metal, 4);
        if (w == W_MG && !de && lod >= 1) p.box(at(0.46f, 0.05f), D * 0.12f, R * 0.12f, U * 0.015f, Color(0.24f, 0.25f, 0.22f));
    } else if (w == W_MG) {
        if (de) { // MG 34: round perforated jacket, black stock, drum on the left
            Sec st[3] = {{0, 0.018f, 0.06f, -0.045f}, {0.7f, 0.016f, 0.03f, -0.015f}, {1, 0.02f, 0.035f, -0.01f}};
            p.tube(B, at(0.28f, 0), U, st, 3, dark, true, true, 4);
            p.box(at(0.4f, -0.005f), D * 0.12f, R * 0.027f, U * 0.04f, metal);
            p.rodT(at(0.52f, 0), at(1.04f, 0), 0.022f, 0.022f, metal, sg);
            p.rodT(at(1.04f, 0), at(L, 0), 0.011f, 0.009f, metal, 4);
            if (fine) p.blob(at(0.38f, -0.04f) + R * -0.07f, D * 0.06f, R * 0.035f, U * 0.06f, Color(0.3f, 0.32f, 0.28f), 3, 6);
        } else { // DP-27: wooden stock, flat pan magazine on top, finned shroud
            Sec st[3] = {{0, 0.02f, 0.06f, -0.045f}, {0.7f, 0.017f, 0.03f, -0.015f}, {1, 0.02f, 0.035f, -0.01f}};
            p.tube(B, at(0.34f, 0), U, st, 3, wood, true, true, 4);
            p.box(at(0.45f, 0), D * 0.11f, R * 0.025f, U * 0.035f, metal);
            Sec pan[2] = {{0, 0.13f, 0.13f, 0}, {1, 0.13f, 0.13f, 0}};
            p.tube(at(0.46f, 0.035f), at(0.46f, 0.07f), D, pan, 2, Color(0.24f, 0.25f, 0.22f), true, true, fine ? 10 : 8);
            p.rodT(at(0.56f, 0), at(1.0f, 0), 0.026f, 0.024f, metal, sg);
            p.rodT(at(1.0f, 0), at(L, 0), 0.011f, 0.01f, metal, 4);
        }
        if (fine) p.box(at(0.33f, -0.07f), D * 0.02f, R * 0.012f, U * 0.035f, dark); // pistol grip
    } else if (w == W_ATRIFLE) { // PTRD / PzB 39: long barrel, muzzle brake, padded butt
        p.box(at(0.04f, -0.03f), D * 0.05f, R * 0.025f, U * 0.07f, Color(0.25f, 0.2f, 0.12f));
        p.rodT(at(0.08f, -0.01f), at(0.55f, 0), 0.022f, 0.03f, metal, sg);
        p.rodT(at(0.55f, 0), at(L - 0.06f, 0), 0.017f, 0.015f, metal, sg);
        p.box(at(L - 0.03f, 0), D * 0.04f, R * 0.035f, U * 0.022f, metal);
        if (!de && fine) p.box(at(0.45f, -0.06f), D * 0.08f, R * 0.02f, U * 0.03f, wood);
    } else { // Kar 98k / Mosin: stock with a drop at the butt, barrel, bolt
        Sec st[4] = {{0, 0.021f, 0.062f, -0.052f}, {0.27f, 0.016f, 0.028f, -0.03f}, {0.34f, 0.02f, 0.032f, -0.018f}, {1, 0.016f, 0.02f, -0.01f}};
        p.tube(B, at(L * (de ? 0.83f : 0.8f), 0), U, st, 4, wood, true, true, 4);
        p.rodT(at(0.3f, 0), at(L, 0), 0.012f, 0.009f, metal, 4);
        if (fine) {
            p.box(at(0.36f, 0.012f), D * 0.06f, R * 0.016f, U * 0.016f, metal);
            p.rodT(at(0.38f, 0.01f), at(0.38f, 0.0f) + R * 0.065f, 0.006f, 0.011f, metal, 4); // bolt handle
        }
        if (!de) p.rodT(at(L, 0) + U * -0.01f, at(L + 0.42f, -0.01f), 0.007f, 0.002f, Color(0.5f, 0.5f, 0.52f), 4); // bayonet
    }
    if (k.bipod && lod >= 1) { // legs splayed down to the ground
        float t = w == W_ATRIFLE ? L * 0.6f : L * 0.8f;
        P3 top = at(t, -0.01f);
        for (int s = -1; s <= 1; s += 2) {
            P3 foot = top + R * (0.13f * s) + D * 0.05f;
            foot.z = 0.0f;
            p.rodT(top, foot, 0.008f, 0.007f, metal, 4);
        }
    }
}

void drawMan(Iso& iso, float x, float y, float z, float facing, int faction, int pose, float phase, int weapon, float hit, float alpha) {
    // size on screen picks the detail (a man is ~16 px tall at zoom 1)
    V2 sp = iso.S(x, y, z + 0.2f);
    if (sp.w <= 0) return;
    float px = 16.0f * iso.cam.zoomAt(sp); // about his height in pixels
    bool shadow = iso.cam.shadow;
    int lod = px > 52 ? 3 : (px > 26 ? 2 : (px > 11 ? 1 : 0));
    if (pose == SP_DEAD) lod = std::max(0, lod - 1); // the dead are many and lie still
    bool de = faction == F_GERMANY;
    int variant = pose == SP_DEAD ? (int)std::fabs(phase) : (int)(std::fabs(phase) * 0.15f);
    Skel k;
    makePose(k, pose, phase, weapon, de, variant);

    Painter p(iso, Xf(x, y, z, facing));
    p.hit = hit;
    p.alpha = alpha;
    static const int SEG[4] = {4, 5, 6, 8};
    p.seg = shadow ? 4 : SEG[lod];
    if (shadow) lod = 0;
    bool kit = lod >= 2, fine = lod >= 3;

    Kit c;
    c.tunic = de ? Color(0.40f, 0.43f, 0.36f) : Color(0.55f, 0.5f, 0.34f);
    c.trousers = de ? Color(0.36f, 0.38f, 0.35f) : Color(0.5f, 0.46f, 0.32f);
    c.boots = de ? Color(0.1f, 0.09f, 0.08f) : Color(0.17f, 0.12f, 0.09f);
    c.skin = Color(0.88f, 0.68f, 0.55f);
    c.helmet = de ? Color(0.32f, 0.35f, 0.31f) : Color(0.3f, 0.37f, 0.24f);
    c.belt = de ? Color(0.1f, 0.09f, 0.08f) : Color(0.38f, 0.26f, 0.15f);
    c.leather = de ? Color(0.12f, 0.1f, 0.08f) : Color(0.35f, 0.25f, 0.15f);
    c.canvas = de ? Color(0.44f, 0.42f, 0.31f) : Color(0.47f, 0.44f, 0.32f);
    c.puttee = Color(0.42f, 0.4f, 0.32f);

    // ---- frames
    P3 U = nrmz(k.chest - k.pelvis);
    P3 Fh = nrmz(across(k.fHip, U), perpTo(U)), Fc = nrmz(across(k.fChest, U), Fh);
    P3 Sh = cross3(U, Fh), Sc = cross3(U, Fc); // left
    float spine = len3(k.chest - k.pelvis);

    // ---- legs (IK from the hip joints)
    for (int s = 0; s < 2; s++) {
        float sy = s == 0 ? 1.0f : -1.0f;
        P3 hip = k.pelvis + Sh * (0.09f * sy) - U * 0.03f;
        P3 ank = k.ankle[s], knee;
        solveIK(hip, ank, 0.45f, 0.44f, k.kneeHint[s], knee);
        P3 legF = Fh;
        if (lod <= 1) { // thigh, then a boot (German jackboots reach the knee) or a puttee-wrapped shin
            Sec th[2] = {{0, 0.085f, 0.09f, 0}, {1, 0.058f, 0.06f, 0}};
            p.tube(hip, knee, legF, th, 2, c.trousers, false, false);
            Sec sh[2] = {{0, 0.058f, 0.06f, 0}, {1, 0.046f, 0.048f, 0}};
            p.tube(knee, ank, legF, sh, 2, de ? c.boots : c.puttee, false, false);
        } else if (de) {
            Sec th[3] = {{0, 0.085f, 0.09f, 0}, {0.5f, 0.072f, 0.078f, 0.005f}, {1, 0.056f, 0.058f, 0}};
            p.tube(hip, knee, legF, th, 3, c.trousers, false, true);
            P3 bootTop = lerp3(knee, ank, 0.22f);
            Sec sh0[2] = {{0, 0.054f, 0.055f, 0}, {1, 0.056f, 0.058f, 0}};
            p.tube(knee, bootTop, legF, sh0, 2, c.trousers, false, false);
            Sec bt[3] = {{0, 0.06f, 0.062f, 0}, {0.5f, 0.055f, 0.057f, 0}, {1, 0.045f, 0.047f, 0}}; // jackboot shaft
            p.tube(bootTop, ank, legF, bt, fine ? 3 : 2, c.boots, true, false);
        } else {
            Sec th[3] = {{0, 0.086f, 0.09f, 0}, {0.4f, 0.09f, 0.092f, 0.006f}, {1, 0.054f, 0.056f, 0}}; // breeches flare
            p.tube(hip, knee, legF, th, 3, c.trousers, false, true);
            P3 wrap = lerp3(knee, ank, 0.4f);
            Sec sh0[2] = {{0, 0.053f, 0.054f, 0}, {1, 0.052f, 0.054f, 0}};
            p.tube(knee, wrap, legF, sh0, 2, c.trousers, false, false);
            Sec pt[2] = {{0, 0.05f, 0.052f, 0}, {1, 0.042f, 0.044f, 0}}; // puttees
            p.tube(wrap, ank, legF, pt, 2, c.puttee, true, false);
        }
        if (shadow) continue;
        // the boot: from the heel to the toe
        P3 td = nrmz(k.toe[s] - ank, Fh);
        P3 fs = nrmz(across(Sh, td), perpTo(td));
        P3 fu = cross3(td, fs);
        if (dot3(fu, U) < 0 && pose != SP_PRONE && pose != SP_CRAWL) fu = fu * -1.0f;
        p.blob(ank + td * 0.065f - fu * 0.035f, td * 0.135f, fs * 0.05f, fu * 0.048f, c.boots, lod >= 2 ? 3 : 2, lod >= 2 ? p.seg : 4);
    }

    // ---- torso: hips, tunic skirt, belt, chest, shoulders, the base of the neck
    {
        static const float SS[8] = {-0.17f, -0.07f, 0.03f, 0.13f, 0.27f, 0.39f, 0.47f, 0.53f};
        static const float WW[8] = {0.168f, 0.172f, 0.168f, 0.158f, 0.172f, 0.19f, 0.16f, 0.07f};
        static const float DD[8] = {0.122f, 0.118f, 0.112f, 0.104f, 0.118f, 0.112f, 0.09f, 0.058f};
        static const float FO[8] = {0.0f, -0.008f, -0.005f, 0.0f, 0.016f, 0.008f, -0.01f, 0.0f};
        static const int FEW[5] = {0, 2, 4, 5, 7};
        static const int SHADOW_ROWS[3] = {0, 4, 7};
        int nr = shadow ? 3 : (lod >= 2 ? 8 : 5);
        int sg = shadow ? 4 : (lod >= 2 ? p.seg + 2 : 6);
        int rows = nr + 1;
        p.pts.resize(rows * sg);
        p.nrm.resize(rows * sg);
        P3 ctrAll = k.pelvis + U * 0.2f;
        for (int r = 0; r < nr; r++) {
            int q = shadow ? SHADOW_ROWS[r] : (nr == 8 ? r : FEW[r]);
            float t = std::clamp(SS[q] / 0.48f, 0.0f, 1.0f);
            P3 F = nrmz(across(lerp3(Fh, Fc, t), U), Fh);
            P3 S = cross3(U, F);
            P3 ctr = k.pelvis + U * (SS[q] * spine / 0.48f) + F * FO[q];
            const Ring& R = ring(sg);
            for (int j = 0; j < sg; j++) {
                float dk = R.s[j] < 0 ? 0.9f : 1.0f; // a flatter back, rounder chest
                p.pts[r * sg + j] = ctr + S * (R.c[j] * WW[q]) + F * (R.s[j] * DD[q] * dk);
            }
        }
        for (int j = 0; j < sg; j++) p.pts[nr * sg + j] = k.pelvis + U * (0.56f * spine / 0.48f);
        p.autoNormals(rows, sg, true, ctrAll);
        for (int j = 0; j < sg; j++) p.nrm[nr * sg + j] = U;
        p.grid(rows, sg, c.tunic, true);
        if (kit) {
            Sec bl[2] = {{0, 0.163f, 0.11f, 0}, {1, 0.162f, 0.109f, 0}};
            P3 b0 = k.pelvis + U * (0.1f * spine / 0.48f), b1 = k.pelvis + U * (0.155f * spine / 0.48f);
            p.tube(b0, b1, lerp3(Fh, Fc, 0.25f), bl, 2, c.belt, false, false, sg); // belt
            P3 F = nrmz(across(lerp3(Fh, Fc, 0.27f), U)), S = cross3(U, F);
            P3 bm = lerp3(b0, b1, 0.5f);
            P3 back = nrmz(across(Fh, U)) * -1.0f;
            if (fine) p.box(bm + F * 0.112f, S * 0.025f, F * 0.006f, U * 0.022f, Color(0.45f, 0.45f, 0.42f)); // buckle
            if (de) { // three-pocket ammo pouches either side, Y-straps, gas-mask can, bread bag
                for (int s = -1; s <= 1; s += 2) {
                    P3 pc = bm + F * 0.115f + S * (0.085f * s) + U * 0.02f;
                    if (fine)
                        for (int q = -1; q <= 1; q++) p.box(pc + S * (0.024f * q), S * 0.011f, F * 0.018f, U * 0.03f, c.leather);
                    else p.box(pc, S * 0.036f, F * 0.018f, U * 0.03f, c.leather);
                    if (fine) {
                        P3 sf = bm + F * 0.1f + S * (0.06f * s);
                        P3 st = k.chest + S * (0.12f * s) + U * 0.06f;
                        P3 sb = k.pelvis + U * (0.36f * spine / 0.48f) - Fc * 0.12f;
                        p.rodT(sf, st, 0.01f, 0.01f, c.leather, 4, F);
                        p.rodT(st, sb, 0.01f, 0.01f, c.leather, 4, F);
                    }
                }
                const Sec can[2] = {{0, 0.05f, 0.05f, 0}, {1, 0.05f, 0.05f, 0}}; // gas-mask canister
                p.tube(bm + back * 0.16f + Sh * 0.02f - U * 0.05f, bm + back * 0.16f + Sh * 0.2f + U * 0.05f, back, can, 2,
                       Color(0.33f, 0.36f, 0.3f), true, true, 6);
                p.box(bm + back * 0.1f - Sh * 0.13f - U * 0.08f, Sh * 0.06f, back * 0.035f, U * 0.07f, c.canvas); // bread bag
                if (fine) p.blob(bm + back * 0.06f - Sh * 0.19f - U * 0.07f, U * 0.08f, Sh * 0.04f, back * 0.03f, Color(0.36f, 0.3f, 0.22f), 3, 6);
            } else { // two pouches, gas-mask bag, the rolled greatcoat across the body
                for (int s = -1; s <= 1; s += 2) p.box(bm + F * 0.112f + S * (0.07f * s) + U * 0.015f, S * 0.03f, F * 0.02f, U * 0.03f, c.leather);
                p.box(bm - Sh * 0.16f + back * 0.02f - U * 0.08f, Sh * 0.025f, back * 0.06f, U * 0.08f, c.canvas);
                // skatka: a ring over the left shoulder and under the right arm
                P3 O = k.pelvis + U * (0.3f * spine / 0.48f);
                P3 a1 = nrmz(U + Sc * 0.95f) * 0.33f, a2 = Fc * 0.155f;
                int n = fine ? 14 : 10, sgr = fine ? 5 : 4;
                p.pts.resize((n + 1) * sgr);
                p.nrm.resize((n + 1) * sgr);
                for (int i = 0; i <= n; i++) {
                    float a = i * 2 * PI / n;
                    P3 cpt = O + a1 * std::cos(a) + a2 * std::sin(a);
                    P3 tg = nrmz(a1 * -std::sin(a) + a2 * std::cos(a));
                    P3 rd = nrmz(across(cpt - O, tg));
                    P3 bn = cross3(tg, rd);
                    for (int j = 0; j < sgr; j++) {
                        float th = j * 2 * PI / sgr;
                        P3 nn = rd * std::cos(th) + bn * std::sin(th);
                        p.pts[i * sgr + j] = cpt + nn * 0.048f;
                        p.nrm[i * sgr + j] = nn;
                    }
                }
                p.grid(n + 1, sgr, Color(0.46f, 0.42f, 0.36f), true);
            }
        } else if (lod == 1 && !shadow) { // the belt as a band of colour
            Sec bl[2] = {{0, 0.165f, 0.112f, 0}, {1, 0.164f, 0.111f, 0}};
            p.tube(k.pelvis + U * (0.1f * spine / 0.48f), k.pelvis + U * (0.155f * spine / 0.48f), lerp3(Fh, Fc, 0.25f), bl, 2, c.belt, false, false, 6);
        }
    }

    // ---- arms (IK from the shoulders to the hands)
    for (int s = 0; s < 2; s++) {
        float sy = s == 0 ? 1.0f : -1.0f;
        P3 sh = k.chest + Sc * (0.185f * sy) - U * 0.035f;
        P3 hd = k.hand[s], el;
        solveIK(sh, hd, 0.3f, 0.29f, k.elbowHint[s], el);
        P3 wr = lerp3(el, hd, 0.86f);
        if (shadow) {
            Sec ar[2] = {{0, 0.06f, 0.06f, 0}, {1, 0.04f, 0.04f, 0}};
            p.tube(sh, el, Fc, ar, 2, c.tunic, false, false, 4);
            p.tube(el, hd, Fc, ar, 2, c.tunic, false, false, 4);
            continue;
        }
        if (lod <= 1) {
            Sec ua[2] = {{0, 0.062f, 0.064f, 0}, {1, 0.05f, 0.052f, 0}};
            p.tube(sh, el, Fc, ua, 2, c.tunic, lod == 1, false, 4);
            Sec fa[2] = {{0, 0.05f, 0.05f, 0}, {1, 0.036f, 0.034f, 0}};
            p.tube(el, lod == 1 ? wr : hd, Fc, fa, 2, c.tunic, false, false, 4);
            if (lod == 1) p.rodT(wr, hd + nrmz(hd - el) * 0.04f, 0.035f, 0.03f, c.skin, 4);
            continue;
        }
        Sec ua[3] = {{0, 0.062f, 0.064f, 0}, {0.5f, 0.056f, 0.058f, 0}, {1, 0.048f, 0.05f, 0}};
        p.tube(sh, el, Fc, ua, fine ? 3 : 2, c.tunic, true, true);
        Sec fa[3] = {{0, 0.048f, 0.048f, 0}, {0.35f, 0.047f, 0.044f, 0}, {1, 0.038f, 0.033f, 0}};
        p.tube(el, wr, Fc, fa, fine ? 3 : 2, c.tunic, false, true);
        // the hand: a mitt with the thumb side toward the body
        P3 ad = nrmz(hd - el, Fc);
        P3 hs = perpTo(ad);
        p.blob(wr + ad * 0.055f, ad * 0.055f, hs * 0.042f, nrmz(cross3(ad, hs)) * 0.024f, c.skin, fine ? 3 : 2, fine ? 6 : 4);
    }

    // ---- neck, head, helmet
    P3 nb = k.chest + U * 0.05f;
    P3 Uh = nrmz(k.head - nb, U);
    P3 Fk = nrmz(across(k.fHead, Uh), Fc);
    P3 Sk = cross3(Uh, Fk);
    {
        if (lod >= 1 && !shadow) {
            Sec nk[2] = {{0, 0.055f, 0.055f, 0}, {1, 0.05f, 0.05f, 0}};
            p.tube(nb, k.head - Uh * 0.07f + Fk * 0.01f, Fk, nk, 2, c.skin, false, false, lod >= 2 ? 6 : 4);
        }
        static const int HR[4] = {2, 3, 3, 5};
        if (!shadow) p.blob(k.head, Fk * 0.098f, Sk * 0.077f, Uh * 0.112f, c.skin, HR[lod], lod >= 2 ? p.seg : 5, lod >= 2 ? -PI / 2 : -1.1f);
        if (fine) {
            p.blob(k.head + Fk * 0.03f - Uh * 0.075f, Fk * 0.055f, Sk * 0.058f, Uh * 0.045f, c.skin, 3, p.seg); // jaw
            p.blob(k.head + Fk * 0.098f - Uh * 0.012f, Fk * 0.018f, Sk * 0.012f, Uh * 0.025f, c.skin * 0.95f, 2, 4); // nose
            for (int s = -1; s <= 1; s += 2) p.blob(k.head + Sk * (0.077f * s) - Uh * 0.01f, Fk * 0.022f, Sk * 0.01f, Uh * 0.03f, c.skin * 0.92f, 2, 4);
            Color brow = c.skin * 0.55f;
            for (int s = -1; s <= 1; s += 2) p.box(k.head + Fk * 0.09f + Sk * (0.028f * s) + Uh * 0.018f, Fk * 0.004f, Sk * 0.016f, Uh * 0.006f, brow); // eyes in shadow
        }
        // helmet: a dome, then the rim - the German one flares out over the ears and neck
        static const int COLS[4] = {6, 8, 12, 16}, DOME[4] = {2, 2, 3, 4}, RIM[4] = {1, 2, 2, 3};
        int cols = shadow ? 5 : COLS[lod], domeRows = shadow ? 1 : DOME[lod], rimRows = RIM[lod];
        int rows = domeRows + rimRows + 1;
        p.pts.resize(rows * cols);
        P3 hc = k.head + Uh * 0.035f - Fk * 0.004f;
        float Rx = de ? 0.124f : 0.122f, Ry = de ? 0.117f : 0.12f, Rz = de ? 0.105f : 0.118f;
        const Ring& RH = ring(cols);
        for (int j = 0; j < cols; j++) {
            float ct = RH.c[j], st = RH.s[j];
            float back = (1 - ct) * 0.5f; // 0 front .. 1 back
            float drop = de ? 0.026f + 0.06f * smooth01(0.12f, 0.45f, back) + 0.012f * back : 0.022f + 0.03f * back;
            float flare = de ? 0.05f + 0.16f * smooth01(0.15f, 0.45f, back) : 0.06f;
            for (int r = 0; r < rows; r++) {
                P3 q;
                if (r <= domeRows) {
                    float ph = PI * 0.5f * (1 - r / (float)domeRows);
                    float rr = std::cos(ph);
                    q = hc + Fk * (ct * Rx * rr) + Sk * (st * Ry * rr) + Uh * (Rz * std::sin(ph));
                } else {
                    float t = (r - domeRows) / (float)rimRows;
                    float g = 1 + flare * t * t;
                    q = hc + Fk * (ct * Rx * g) + Sk * (st * Ry * g) - Uh * (drop * t);
                }
                p.pts[r * cols + j] = q;
            }
        }
        p.autoNormals(rows, cols, true, hc - Uh * 0.05f);
        p.grid(rows, cols, c.helmet, true);
    }

    // ---- what he holds
    if (shadow) {
        if (k.gun) {
            float L = gunLen(weapon, de);
            Sec g[2] = {{0, 0.025f, 0.025f, 0}, {1, 0.012f, 0.012f, 0}};
            p.tube(k.gB, k.gB + k.gD * L, k.gU, g, 2, Color(0, 0, 0), false, false, 3);
        }
        return;
    }
    drawWeapon(p, k, weapon, de, lod);
    if (k.shell) p.rodT(lerp3(k.hand[0], k.hand[1], 0.5f) - Fc * 0.2f, lerp3(k.hand[0], k.hand[1], 0.5f) + Fc * 0.24f, 0.042f, 0.03f, Color(0.76f, 0.6f, 0.25f), p.seg);
    if (k.spade) {
        P3 bl = lerp3(k.spA, k.spB, 0.75f);
        p.rodT(k.spA, bl, 0.014f, 0.014f, Color(0.43f, 0.27f, 0.14f), 4);
        p.box(lerp3(bl, k.spB, 0.5f), (k.spB - bl) * 0.5f, perpTo(nrmz(k.spB - bl)) * 0.07f, nrmz(cross3(k.spB - bl, perpTo(nrmz(k.spB - bl)))) * 0.006f, Color(0.2f, 0.2f, 0.21f));
    }
}

} // namespace

void drawHuman(Iso& iso, float x, float y, float z, float facing, int faction, int pose, float phase, int weapon, float hit, float alpha) {
    drawMan(iso, x, y, z, facing, faction, pose, phase, weapon, hit, alpha);
}
