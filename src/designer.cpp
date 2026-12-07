// Design Bureau: a small CAD editor for tanks, half-tracks and AT guns.
// Three orthographic views (side, front, top) plus a 3D view. The hull and turret are free-form: the side view
// edits their side outline and the front view their cross-section. Drag a corner (white square) to move it, drag
// a small dot on a plate to add a corner there (or double-click the plate), right-click a corner to take it away.
// Click a plate to set its thickness and slope. Road wheels can be dragged along the hull, added and removed.
// Seats and modules are dragged in from the palette.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "app.h"
#include "imgui.h"
#include "models.h"

namespace {

enum ViewKind { VK_SIDE, VK_FRONT, VK_TOP };

struct View {
    int kind = VK_SIDE;
    ImVec2 o, sz;    // screen rectangle
    float s = 40;    // pixels per metre
    float cu = 0, cv = 0; // world (u,v) at the centre of the view
    ImVec2 S(float u, float v) const { return ImVec2(o.x + sz.x * 0.5f + (u - cu) * s, o.y + sz.y * 0.5f - (v - cv) * s); }
    void W(ImVec2 p, float& u, float& v) const {
        u = (p.x - o.x - sz.x * 0.5f) / s + cu;
        v = -(p.y - o.y - sz.y * 0.5f) / s + cv;
    }
    // hull frame -> view axes. Side: seen from the right (x to the right, z up). Front: seen from ahead (the
    // vehicle's left on the right). Top: from above (forward to the right, left side up).
    void uv(float x, float y, float z, float& u, float& v) const {
        if (kind == VK_SIDE) { u = x; v = z; }
        else if (kind == VK_FRONT) { u = y; v = z; }
        else { u = x; v = y; }
    }
};

// what the mouse can take hold of
enum GrabKind { G_NONE, G_CORNER, G_MID, G_WHEEL, G_TRACK, G_GUN, G_SH_TOP, G_SH_W };
struct Grab {
    int kind = G_NONE;
    int body = 0, prof = 0, idx = 0; // body 0 hull / 1 turret, prof 0 side outline / 1 cross-section
    bool mirror = false;              // the cross-section's copy on the other side
    int view = VK_SIDE;
    float u = 0, v = 0;
};

struct EdState {
    int design = -1;
    int selPlate = -1;                 // AT gun shield
    int selB = -1, selP = 0, selI = 0; // selected hull / turret plate
    int selPart = -1;
    int drag = 0;                      // 1 grab, 2 part, 3 turret / mount
    Grab grab;
    int dragView = -1;
    float grabU = 0, grabV = 0;
    bool snap = true;
    std::vector<Design> undo;
    std::string msg;                   // why the last edit was refused
    float msgT = 0;
    float zoom = 1;                    // mouse wheel in the 2D views
    float panU[3] = {0, 0, 0}, panV[3] = {0, 0, 0};
    int panView = -1;                  // middle-dragging this view
};
EdState E;

const char* DEG = "\xc2\xb0";

float deg(float r) { return r * 180.0f / PI_F; }
float snapTo(float v, float step) { return E.snap ? std::round(v / step) * step : v; }

void pushUndo(const Design& d) {
    E.undo.push_back(d);
    if (E.undo.size() > 80) E.undo.erase(E.undo.begin());
}
void refuse(const char* why) { E.msg = why; E.msgT = 2.5f; }
void clearSel() { E.selB = -1; E.selPlate = -1; E.selPart = -1; }

ImU32 col32(Color c, float a = 1) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, c.a * a)); }
// thin plates red, thick green
ImU32 plateCol(float t, float a = 1) {
    float k = std::clamp(t / 100.0f, 0.0f, 1.0f);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(k < 0.5f ? 1.0f : 1.0f - (k - 0.5f) * 1.3f, k < 0.5f ? 0.35f + k * 1.2f : 0.95f, 0.3f, a));
}

void rectUV(ImDrawList* dl, const View& V, float u0, float v0, float u1, float v1, ImU32 col, float rounding = 0) {
    ImVec2 a = V.S(u0, v0), b = V.S(u1, v1);
    dl->AddRectFilled(ImVec2(std::min(a.x, b.x), std::min(a.y, b.y)), ImVec2(std::max(a.x, b.x), std::max(a.y, b.y)), col, rounding);
}

float segDist(ImVec2 p, ImVec2 a, ImVec2 b) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0f, 1.0f) : 0.0f;
    float qx = a.x + dx * t - p.x, qy = a.y + dy * t - p.y;
    return std::sqrt(qx * qx + qy * qy);
}

Body& bodyOf(Design& d, int body) { return body == 0 ? d.bp.hull : d.bp.tur; }
const Body& bodyOf(const Design& d, int body) { return body == 0 ? d.bp.hull : d.bp.tur; }
std::vector<BPt>& ptsOf(Design& d, int body, int prof) { Body& B = bodyOf(d, body); return prof == 0 ? B.side : B.cross; }
const std::vector<BPt>& ptsOf(const Design& d, int body, int prof) { const Body& B = bodyOf(d, body); return prof == 0 ? B.side : B.cross; }

// a body corner in view coordinates
void toView(const HullShape& S, int body, int prof, bool mirror, const BPt& p, float& u, float& v) {
    float ox = body == 1 ? S.tx : 0.0f, oz = body == 1 ? S.tz0 : 0.0f;
    if (prof == 0) { u = p.u + ox; v = p.v + oz; }
    else { u = mirror ? -p.u : p.u; v = p.v + oz; }
}

// ---------------------------------------------------------------- editing the outlines
// move one corner; a move that would make plates cross is refused
bool moveCorner(Design& d, const HullShape& S, int body, int prof, int idx, bool mirror, float u, float v) {
    Body nb = bodyOf(d, body);
    if (prof == 0) {
        if (idx < 0 || idx >= (int)nb.side.size()) return false;
        BPt& p = nb.side[idx];
        float pu = body == 1 ? u - S.tx : u, pv = body == 1 ? v - S.tz0 : v;
        p.u = snapTo(std::clamp(pu, -6.0f, 6.0f), 0.05f);
        p.v = snapTo(std::clamp(pv, body == 1 ? 0.0f : 0.1f, 4.0f), 0.05f);
        if (!outlineSimple(nb.side)) { refuse("Can't put the corner there: the plates would cross or fold"); return false; }
        if (body == 1) { // the turret stands on its base
            float a0, a1, b0, b1;
            outlineBounds(nb.side, a0, a1, b0, b1);
            if (b0 > 0) {
                for (auto& q : nb.side) q.v -= b0;
                for (auto& q : nb.cross) q.v -= b0;
            }
        }
    } else {
        if (idx < 0 || idx >= (int)nb.cross.size()) return false;
        BPt& p = nb.cross[idx];
        p.u = snapTo(std::clamp(mirror ? -u : u, 0.05f, 2.2f), 0.05f);
        p.u = std::max(0.05f, p.u);
        if (idx > 0 && idx + 1 < (int)nb.cross.size()) {
            float lo = nb.cross[idx - 1].v, hi = nb.cross[idx + 1].v;
            float pv = body == 1 ? v - S.tz0 : v;
            p.v = std::clamp(snapTo(std::clamp(pv, lo, hi), 0.05f), lo, hi);
        }
    }
    fixBody(nb);
    bodyOf(d, body) = nb;
    return true;
}

// a new corner on plate idx at t (0..1 along it); returns its index
int insertCorner(Design& d, int body, int prof, int idx, float t) {
    auto& P = ptsOf(d, body, prof);
    int n = (int)P.size();
    if (idx < 0 || idx >= n || (prof == 1 && idx + 1 >= n)) return -1;
    const BPt a = P[idx], c = P[(idx + 1) % n];
    BPt q{a.u + (c.u - a.u) * t, a.v + (c.v - a.v) * t, a.t};
    P.insert(P.begin() + idx + 1, q);
    if (E.selB == body && E.selP == prof) E.selB = -1;
    return idx + 1;
}

bool deleteCorner(Design& d, int body, int prof, int idx) {
    Body nb = bodyOf(d, body);
    auto& P = prof == 0 ? nb.side : nb.cross;
    if ((prof == 0 && P.size() <= 3) || (prof == 1 && P.size() <= 2)) { refuse("An outline needs at least 3 corners (a cross-section 2)"); return false; }
    if (idx < 0 || idx >= (int)P.size()) return false;
    P.erase(P.begin() + idx);
    if (prof == 0 && !outlineSimple(P)) { refuse("Removing that corner would fold the outline"); return false; }
    fixBody(nb);
    bodyOf(d, body) = nb;
    if (E.selB == body && E.selP == prof) E.selB = -1;
    return true;
}

// tilt a plate to `a` degrees from vertical: the corner further out stays, the other slides sideways
bool setEdgeSlope(Design& d, int body, int prof, int idx, float a) {
    Body nb = bodyOf(d, body);
    auto& P = prof == 0 ? nb.side : nb.cross;
    int n = (int)P.size();
    if (idx < 0 || idx >= n || (prof == 1 && idx + 1 >= n)) return false;
    BPt& p0 = P[idx];
    BPt& p1 = P[(idx + 1) % n];
    float dv = p1.v - p0.v;
    if (std::fabs(dv) < 1e-3f) return false;
    float out = prof == 0 ? (dv > 0 ? 1.0f : -1.0f) : 1.0f; // which way the plate faces
    bool keep0 = p0.u * out >= p1.u * out;
    BPt& keep = keep0 ? p0 : p1;
    BPt& mv = keep0 ? p1 : p0;
    mv.u = keep.u - out * std::fabs(dv) * std::tan(std::clamp(a, 0.0f, 80.0f) * PI_F / 180);
    if (prof == 1) mv.u = std::max(0.05f, mv.u);
    if (prof == 0 && !outlineSimple(P)) { refuse("That slope would make the plate cut through another one"); return false; }
    fixBody(nb);
    bodyOf(d, body) = nb;
    return true;
}

void materializeWheels(Design& d, const HullShape& S) {
    if ((int)d.wheelX.size() == d.roadWheels) return;
    std::vector<float> w;
    Design tmp = d;
    tmp.wheelX.clear();
    wheelPositions(tmp, S, w);
    d.wheelX = w;
}

void scaleBody(Body& B, int axis, float k, float pivot) {
    if (axis == 0) for (auto& p : B.side) p.u = pivot + (p.u - pivot) * k;
    else if (axis == 1) for (auto& p : B.cross) p.u = std::max(0.05f, p.u * k);
    else {
        for (auto& p : B.side) p.v = pivot + (p.v - pivot) * k;
        for (auto& p : B.cross) p.v = pivot + (p.v - pivot) * k;
    }
    fixBody(B);
}

// ---------------------------------------------------------------- what is drawn and picked in the views
struct Edge { int body, prof, idx; bool mirror; float u0, v0, u1, v1; };

void bodyEdges(const Design& d, const HullShape& S, int view, std::vector<Edge>& out, std::vector<Edge>& closing) {
    out.clear();
    closing.clear();
    if (d.kind == DK_ATGUN || view == VK_TOP) return;
    for (int body = 0; body < 2; body++) {
        if (body == 1 && !S.turret) break;
        int prof = view == VK_SIDE ? 0 : 1;
        const auto& P = ptsOf(d, body, prof);
        int n = (int)P.size();
        int ne = prof == 0 ? n : n - 1;
        for (int m = 0; m < (prof == 1 ? 2 : 1); m++)
            for (int i = 0; i < ne; i++) {
                Edge e{body, prof, i, m == 1, 0, 0, 0, 0};
                toView(S, body, prof, m == 1, P[i], e.u0, e.v0);
                toView(S, body, prof, m == 1, P[(i + 1) % n], e.u1, e.v1);
                out.push_back(e);
            }
        if (prof == 1 && n >= 2) { // the floor and the roof seen end-on
            float oz = body == 1 ? S.tz0 : 0.0f;
            closing.push_back({body, -1, 0, false, -P[0].u, P[0].v + oz, P[0].u, P[0].v + oz});
            closing.push_back({body, -1, 1, false, -P[n - 1].u, P[n - 1].v + oz, P[n - 1].u, P[n - 1].v + oz});
        }
    }
}

void buildGrabs(const Design& d, const HullShape& S, std::vector<Grab>& out) {
    out.clear();
    if (d.kind == DK_ATGUN) {
        float x0 = 0.4f, z0 = 0.16f, lean = d.shieldH * std::tan(d.shieldA * PI_F / 180);
        Grab g;
        g.kind = G_SH_TOP; g.view = VK_SIDE; g.u = x0 - lean; g.v = z0 + d.shieldH;
        out.push_back(g);
        g.kind = G_SH_W; g.view = VK_TOP; g.u = x0; g.v = d.shieldW * 0.5f;
        out.push_back(g);
        return;
    }
    for (int body = 0; body < 2; body++) {
        if (body == 1 && !S.turret) break;
        for (int prof = 0; prof < 2; prof++) {
            const auto& P = ptsOf(d, body, prof);
            int n = (int)P.size();
            int ne = prof == 0 ? n : n - 1;
            for (int m = 0; m < (prof == 1 ? 2 : 1); m++) {
                for (int i = 0; i < n; i++) {
                    Grab g;
                    g.kind = G_CORNER; g.body = body; g.prof = prof; g.idx = i; g.mirror = m == 1;
                    g.view = prof == 0 ? VK_SIDE : VK_FRONT;
                    toView(S, body, prof, m == 1, P[i], g.u, g.v);
                    out.push_back(g);
                }
                for (int i = 0; i < ne; i++) {
                    Grab g;
                    g.kind = G_MID; g.body = body; g.prof = prof; g.idx = i; g.mirror = m == 1;
                    g.view = prof == 0 ? VK_SIDE : VK_FRONT;
                    float u0, v0, u1, v1;
                    toView(S, body, prof, m == 1, P[i], u0, v0);
                    toView(S, body, prof, m == 1, P[(i + 1) % n], u1, v1);
                    g.u = (u0 + u1) * 0.5f; g.v = (v0 + v1) * 0.5f;
                    out.push_back(g);
                }
            }
        }
    }
    if (d.kind == DK_TANK) {
        std::vector<float> wx;
        wheelPositions(d, S, wx);
        float r = wheelRadius(d.wheelStyle, S.zF);
        for (int i = 0; i < (int)wx.size(); i++) {
            Grab g;
            g.kind = G_WHEEL; g.idx = i; g.view = VK_SIDE; g.u = wx[i]; g.v = r + 0.05f;
            out.push_back(g);
        }
        Grab g;
        g.kind = G_TRACK; g.view = VK_SIDE; g.u = (S.xT + S.xN) * 0.5f; g.v = S.zF;
        out.push_back(g);
    }
    float br[6];
    if (d.gun > 0 && breechBox(d, br)) {
        Grab g;
        g.kind = G_GUN; g.view = VK_SIDE; g.u = br[1]; g.v = (br[4] + br[5]) * 0.5f;
        out.push_back(g);
    }
}

const char* grabTip(const Grab& g) {
    switch (g.kind) {
        case G_CORNER:
            return g.prof == 0 ? "Corner of the outline: drag to move it, right-click to remove it"
                               : "Corner of the cross-section (both sides move together): drag, right-click to remove";
        case G_MID: return "Drag to add a corner here (bend or step the plate); click to edit the plate";
        case G_WHEEL: return "Road wheel: drag along the track, right-click to remove it";
        case G_TRACK: return "Top of the track run: drag up or down";
        case G_GUN: return "Gun trunnion: drag up or down to raise or lower the gun";
        case G_SH_TOP: return "Shield top: drag sideways to lean it back, up/down for height";
        case G_SH_W: return "Shield edge: drag for width";
        default: return "";
    }
}

// drag a grab to (u, v)
bool applyGrab(Design& d, const HullShape& S, Grab& g, float u, float v) {
    float lin = 0.05f;
    switch (g.kind) {
        case G_CORNER: return moveCorner(d, S, g.body, g.prof, g.idx, g.mirror, u, v);
        case G_WHEEL: {
            materializeWheels(d, S);
            if (g.idx < 0 || g.idx >= (int)d.wheelX.size()) return false;
            d.wheelX[g.idx] = snapTo(std::clamp(u, S.xT - 0.3f, S.xN + 0.3f), lin);
            return true;
        }
        case G_TRACK: d.bp.trackH = snapTo(std::clamp(v, S.zB + 0.15f, std::max(S.zB + 0.2f, S.zR)), lin); return true;
        case G_GUN: d.bp.gunZ = snapTo(std::max(0.0f, S.turret ? v - S.tz0 : v), lin); return true;
        case G_SH_TOP:
            d.shieldH = snapTo(std::clamp(v - 0.16f, 0.4f, 1.8f), lin);
            d.shieldA = snapTo(std::clamp(deg(std::atan2(0.4f - u, d.shieldH)), 0.0f, 45.0f), 1);
            return true;
        case G_SH_W: d.shieldW = snapTo(std::clamp(2 * std::fabs(v), 0.6f, 3.0f), lin); return true;
        default: return false;
    }
}

// ---------------------------------------------------------------- AT gun shield (the old fixed plate)
struct AtEdge { float u0, v0, u1, v1; bool label; };
void atEdges(const Design& d, int view, std::vector<AtEdge>& out) {
    out.clear();
    float x0 = 0.4f, z0 = 0.16f, lean = d.shieldH * std::tan(d.shieldA * PI_F / 180);
    if (view == VK_SIDE) out.push_back({x0, z0, x0 - lean, z0 + d.shieldH, true});
    if (view == VK_TOP) out.push_back({x0, -d.shieldW * 0.5f, x0, d.shieldW * 0.5f, true});
    if (view == VK_FRONT) {
        float w = d.shieldW * 0.5f;
        out.push_back({-w, z0, w, z0, false});
        out.push_back({w, z0, w * 0.95f, z0 + d.shieldH, false});
        out.push_back({w * 0.95f, z0 + d.shieldH, -w * 0.95f, z0 + d.shieldH, false});
        out.push_back({-w * 0.95f, z0 + d.shieldH, -w, z0, false});
    }
}

void partUV(const View& V, const float b[6], float& u0, float& v0, float& u1, float& v1) {
    if (V.kind == VK_SIDE) { u0 = b[0]; u1 = b[1]; v0 = b[4]; v1 = b[5]; }
    else if (V.kind == VK_FRONT) { u0 = b[2]; u1 = b[3]; v0 = b[4]; v1 = b[5]; }
    else { u0 = b[0]; u1 = b[1]; v0 = b[2]; v1 = b[3]; }
}

// nearest part under the mouse (the one closest to the viewer)
int pickPart(const Design& d, const View& V, float u, float v) {
    int best = -1;
    float bestDepth = -1e9f;
    for (int i = 0; i < (int)d.bp.parts.size(); i++) {
        float b[6];
        partBox(d, d.bp.parts[i], b);
        float u0, v0, u1, v1;
        partUV(V, b, u0, v0, u1, v1);
        if (u < u0 || u > u1 || v < v0 || v > v1) continue;
        float depth = V.kind == VK_SIDE ? -b[2] : (V.kind == VK_FRONT ? b[1] : b[5]);
        if (depth > bestDepth) { bestDepth = depth; best = i; }
    }
    return best;
}

bool insideTurretUV(const HullShape& S, const View& V, float u, float v) {
    if (!S.turret) return false;
    if (V.kind == VK_SIDE) return inOutline(S.tur.side, u - S.tx, v - S.tz0);
    if (V.kind == VK_TOP) return u >= S.tx0 && u <= S.tx1 && std::fabs(v) <= S.tw;
    return false;
}

void drawGrid(ImDrawList* dl, const View& V) {
    dl->AddRectFilled(V.o, ImVec2(V.o.x + V.sz.x, V.o.y + V.sz.y), IM_COL32(28, 34, 40, 255));
    float u0, v0, u1, v1;
    V.W(V.o, u0, v1);
    V.W(ImVec2(V.o.x + V.sz.x, V.o.y + V.sz.y), u1, v0);
    for (float u = std::floor(u0 / 0.5f) * 0.5f; u <= u1; u += 0.5f) {
        bool major = std::fabs(std::fmod(std::fabs(u), 1.0f)) < 0.01f;
        ImVec2 a = V.S(u, v0), b = V.S(u, v1);
        dl->AddLine(ImVec2(a.x, V.o.y), ImVec2(b.x, V.o.y + V.sz.y), major ? IM_COL32(60, 72, 84, 255) : IM_COL32(42, 50, 58, 255));
    }
    for (float v = std::floor(v0 / 0.5f) * 0.5f; v <= v1; v += 0.5f) {
        bool major = std::fabs(std::fmod(std::fabs(v), 1.0f)) < 0.01f;
        ImVec2 a = V.S(u0, v);
        dl->AddLine(ImVec2(V.o.x, a.y), ImVec2(V.o.x + V.sz.x, a.y), major ? IM_COL32(60, 72, 84, 255) : IM_COL32(42, 50, 58, 255));
    }
    if (V.kind != VK_TOP) { // ground
        ImVec2 g = V.S(0, 0);
        dl->AddLine(ImVec2(V.o.x, g.y), ImVec2(V.o.x + V.sz.x, g.y), IM_COL32(120, 100, 70, 255), 2);
    }
    static const char* names[3] = {"SIDE  (outline: drag corners, drag dots to add)", "FRONT  (cross-section)", "TOP  (wheel: zoom, middle button: pan)"};
    dl->AddText(ImVec2(V.o.x + 6, V.o.y + 4), IM_COL32(150, 170, 190, 255), names[V.kind]);
}

// widest half width of a body anywhere above x (top view)
float topHalfW(const Body& B, float x) {
    std::vector<float> vs;
    size_t n = B.side.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const BPt& a = B.side[i];
        const BPt& b = B.side[j];
        if ((a.u > x) != (b.u > x)) vs.push_back(a.v + (x - a.u) * (b.v - a.v) / (b.u - a.u));
    }
    std::sort(vs.begin(), vs.end());
    float best = 0;
    for (size_t k = 0; k + 1 < vs.size(); k += 2) {
        best = std::max({best, crossHalfW(B.cross, vs[k], 1), crossHalfW(B.cross, vs[k + 1], -1)});
        for (auto& q : B.cross) if (q.v > vs[k] && q.v < vs[k + 1]) best = std::max(best, q.u);
    }
    return best;
}

void topOutline(ImDrawList* dl, const View& V, const Body& B, float ox, ImU32 fill, ImU32 line) {
    float u0, u1, v0, v1;
    outlineBounds(B.side, u0, u1, v0, v1);
    const int N = 48;
    ImVec2 pts[2 * N + 2];
    for (int i = 0; i <= N; i++) {
        float x = u0 + (u1 - u0) * (i + 0.0f) / N;
        float xs = std::clamp(x, u0 + 1e-3f, u1 - 1e-3f);
        float w = topHalfW(B, xs);
        pts[i] = V.S(x + ox, w);
        pts[2 * N + 1 - i] = V.S(x + ox, -w);
    }
    dl->AddConcavePolyFilled(pts, 2 * N + 2, fill);
    dl->AddPolyline(pts, 2 * N + 2, line, ImDrawFlags_Closed, 1.5f);
}

// running gear, gun and the turret ring: context drawn under the plates
void drawContext(ImDrawList* dl, const Design& d, const HullShape& S, const View& V) {
    ImU32 gear = IM_COL32(70, 70, 66, 255), gearL = IM_COL32(105, 105, 98, 255);
    if (d.kind == DK_ATGUN) {
        float wr = 0.42f + 0.03f * d.gun;
        if (V.kind == VK_SIDE) {
            dl->AddCircleFilled(V.S(0, wr), wr * V.s, gear, 20);
            dl->AddCircle(V.S(0, wr), wr * V.s, gearL, 20, 2);
            dl->AddLine(V.S(0, wr), V.S(-2.6f, 0.05f), gearL, std::max(2.0f, 0.12f * V.s));
            if (d.atWheels == 4) dl->AddCircleFilled(V.S(-0.8f, wr * 0.85f), wr * 0.85f * V.s, gear, 20);
        } else if (V.kind == VK_TOP) {
            for (int s = -1; s <= 1; s += 2) {
                rectUV(dl, V, -wr, s * 0.95f, wr, s * 0.8f, gear);
                if (d.splitTrail) dl->AddLine(V.S(-0.1f, s * 0.15f), V.S(-2.6f, s * 1.1f), gearL, std::max(2.0f, 0.1f * V.s));
            }
            if (!d.splitTrail) dl->AddLine(V.S(-0.1f, 0), V.S(-2.6f, 0), gearL, std::max(2.0f, 0.14f * V.s));
            dl->AddLine(V.S(0, -0.85f), V.S(0, 0.85f), gearL, 3);
        } else {
            for (int s = -1; s <= 1; s += 2) rectUV(dl, V, s * 0.8f, 0, s * 0.95f, 2 * wr, gear);
        }
    } else if (d.kind == DK_HALFTRACK) {
        float xb = S.xT + (S.xN - S.xT) * 0.58f, fx = S.x1 - 0.8f;
        if (V.kind == VK_SIDE) {
            rectUV(dl, V, S.xT, 0, xb, S.zF * 0.8f, gear, 0.2f * V.s);
            dl->AddCircleFilled(V.S(fx, 0.34f), 0.34f * V.s, gear, 18);
        } else if (V.kind == VK_TOP) {
            for (int s = -1; s <= 1; s += 2) {
                rectUV(dl, V, S.xT, s * S.trackIn, xb, s * (S.trackIn + S.trackW), gear);
                rectUV(dl, V, fx - 0.35f, s * S.trackIn, fx + 0.35f, s * (S.trackIn + 0.3f), gear);
            }
        } else {
            for (int s = -1; s <= 1; s += 2) rectUV(dl, V, s * S.trackIn, 0, s * (S.trackIn + S.trackW), S.zF * 0.8f, gear);
        }
    } else {
        if (V.kind == VK_SIDE) {
            rectUV(dl, V, S.xT, 0, S.xN, S.zF, gear, 0.35f * V.s);
            std::vector<float> wx;
            wheelPositions(d, S, wx);
            float r = wheelRadius(d.wheelStyle, S.zF);
            for (size_t i = 0; i < wx.size(); i++) {
                bool inner = d.wheelStyle == WS_INTERLEAVED && i % 2 == 1;
                dl->AddCircle(V.S(wx[i], r + 0.05f), r * V.s, inner ? IM_COL32(90, 90, 84, 255) : gearL, 18, 1.5f);
            }
            for (int i = 0; i < d.rollers; i++) {
                float x = S.xT + (S.xN - S.xT) * (d.rollers > 1 ? 0.2f + 0.6f * i / (d.rollers - 1) : 0.5f);
                dl->AddCircleFilled(V.S(x, S.zF - 0.12f), 0.07f * V.s, gearL, 10);
            }
            // the track top (drag the diamond)
            dl->AddLine(V.S(S.xT + 0.2f, S.zF), V.S(S.xN - 0.2f, S.zF), IM_COL32(140, 140, 130, 255), 1.5f);
        } else if (V.kind == VK_TOP) {
            for (int s = -1; s <= 1; s += 2)
                rectUV(dl, V, S.xT, s * S.trackIn, S.xN, s * (S.trackIn + S.trackW), gear);
        } else {
            for (int s = -1; s <= 1; s += 2) rectUV(dl, V, s * S.trackIn, 0, s * (S.trackIn + S.trackW), S.zF, gear);
        }
    }
    // the gun: breech (inside) and barrel
    float br[6];
    if (breechBox(d, br)) {
        float u0, v0, u1, v1;
        partUV(V, br, u0, v0, u1, v1);
        rectUV(dl, V, u0, v1, u1, v0, IM_COL32(90, 92, 98, 200));
        dl->AddRect(V.S(u0, v1), V.S(u1, v0), IM_COL32(170, 172, 180, 255), 0, 0, 1.5f);
        float L = gunLength(d.gun) * M_PER_TILE, r = 0.04f + 0.012f * d.gun;
        float gz = (br[4] + br[5]) * 0.5f;
        if (V.kind == VK_SIDE) rectUV(dl, V, br[1], gz + r, br[1] + L, gz - r, IM_COL32(120, 122, 128, 255));
        else if (V.kind == VK_TOP) rectUV(dl, V, br[1], r, br[1] + L, -r, IM_COL32(120, 122, 128, 255));
        else dl->AddCircleFilled(V.S(0, gz), r * 1.6f * V.s, IM_COL32(20, 20, 20, 255), 12);
    }
}

// hull and turret seen from above (nothing is picked there except the turret, which drags along the hull)
void drawTopOutline(ImDrawList* dl, const Design& d, const HullShape& S, const View& V) {
    if (d.kind == DK_ATGUN) return;
    topOutline(dl, V, S.hull, 0, IM_COL32(64, 74, 60, 120), IM_COL32(150, 160, 170, 255));
    // the roof
    std::vector<float> us;
    outlineSpans(S.hull.side, S.zR - 0.01f, us);
    float rw = crossHalfW(S.hull.cross, S.zR, -1);
    for (size_t k = 0; k + 1 < us.size(); k += 2)
        dl->AddRect(V.S(us[k], rw), V.S(us[k + 1], -rw), IM_COL32(130, 140, 130, 255));
    if (S.turret) {
        ImU32 tc = IM_COL32(170, 180, 150, 255);
        if (S.cast) {
            outlineSpans(S.tur.side, 0.01f, us);
            float f = us.empty() ? 0 : us.back(), r = us.empty() ? 0 : us.front(), w = crossHalfW(S.tur.cross, 0.01f, 1), xm = (f + r) * 0.5f;
            ImVec2 pts[32];
            for (int i = 0; i < 32; i++) {
                float t = i * 2 * PI_F / 32, cc = std::cos(t), ss = std::sin(t);
                float pc = std::pow(std::fabs(cc), 0.55f) * (cc < 0 ? -1 : 1), ps = std::pow(std::fabs(ss), 0.55f) * (ss < 0 ? -1 : 1);
                pts[i] = V.S(S.tx + xm + pc * (cc > 0 ? f - xm : xm - r), ps * w);
            }
            dl->AddConcavePolyFilled(pts, 32, IM_COL32(74, 84, 66, 170));
            dl->AddPolyline(pts, 32, tc, ImDrawFlags_Closed, 2);
        } else topOutline(dl, V, S.tur, S.tx, IM_COL32(74, 84, 66, 170), tc);
        dl->AddCircle(V.S(S.tx, 0), S.ring * 0.5f * V.s, IM_COL32(200, 200, 120, 160), 40, 1.0f);
    }
}

std::string atPlateLabel(const Design& d) {
    char buf[48];
    snprintf(buf, sizeof buf, "%d/%d%s", d.shield, (int)std::lround(d.shieldA), DEG);
    return buf;
}
std::string edgeLabel(float t, float slope) {
    char buf[48];
    if (slope < 1.5f || slope > 88.5f) snprintf(buf, sizeof buf, "%d", (int)std::lround(t));
    else snprintf(buf, sizeof buf, "%d/%d%s", (int)std::lround(t), (int)std::lround(slope), DEG);
    return buf;
}

// ---------------------------------------------------------------- tables
void gunTable(Game& g, Plate p, const char* id) {
    if (!ImGui::BeginTable(id, 4, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) return;
    ImGui::TableSetupColumn("Enemy gun (4 tiles)");
    ImGui::TableSetupColumn("Head-on");
    ImGui::TableSetupColumn("30 off");
    ImGui::TableSetupColumn("60 off");
    ImGui::TableHeadersRow();
    for (int w = W_ATRIFLE; w <= W_GUN5; w++) {
        if (w == W_GUN3) continue;
        const Weapon& W = WEAPONS[w];
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(w == W_ATRIFLE ? "AT rifle" : gunShort(w - W_GUN1 + 1, g.enemyFaction));
        float hs[3] = {0, 30, 60};
        for (float h : hs) {
            ImGui::TableNextColumn();
            ImpactResult sure = resolveImpact(W, p, h, 4, 1.0f, 1.0f);
            ImpactResult rico = resolveImpact(W, p, h, 4, 0.0f, 1.0f);
            char buf[32];
            snprintf(buf, sizeof buf, "%d/%d", (int)sure.penNow, (int)sure.effective);
            if (!sure.pen) ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1), "%s safe", buf);
            else if (rico.ricochet) ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s rico?", buf);
            else ImGui::TextColored(ImVec4(1, 0.45f, 0.35f, 1), "%s PEN", buf);
        }
    }
    ImGui::EndTable();
    ImGui::TextDisabled("penetration / effective thickness, mm");
}

void itemLine(Game& g, int it, int n) {
    ImGui::TextColored(ImVec4(ITEMS[it].col.r, ITEMS[it].col.g, ITEMS[it].col.b, 1), "  %d x %s", n, itemName(it, g.faction));
    ImGui::SameLine(ui(260));
    ImGui::TextDisabled("(HQ %d)", g.stock[it]);
}

const PlateGeo* findPlate(const std::vector<PlateGeo>& P, int prof, int idx) {
    for (auto& g : P) if (g.prof == prof && g.idx == idx) return &g;
    return nullptr;
}

// ---------------------------------------------------------------- panels
void plateEditor(App& a, Design& d, const HullShape& S) {
    Game& g = a.g;
    int body = E.selB;
    if (body == 1 && !S.turret) { E.selB = -1; return; }
    std::vector<PlateGeo> P;
    bodyPlates(bodyOf(d, body), body == 0 && d.bp.openTop, S.zR, P);
    const PlateGeo* pg = findPlate(P, E.selP, E.selI);
    auto& pts = ptsOf(d, body, E.selP);
    if (!pg || E.selI >= (int)pts.size()) { E.selB = -1; return; }
    std::vector<std::string> names;
    bodyPlateNames(P, body == 1, S.zF, names);
    std::string name = names[pg - P.data()];
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "%s%s", body == 1 ? "" : "Hull: ", name.c_str());
    if (E.selP == 1) ImGui::TextDisabled("(left and right side together)");
    if (pg->open) ImGui::TextDisabled("Open top: this plate is left off");
    float roofish = std::fabs(pg->nz) > 0.97f;
    int t = (int)std::lround(pts[E.selI].t);
    int maxT = roofish ? 60 : 250;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##thick", &t, 0, maxT, "%d mm thick")) pts[E.selI].t = (float)t;
    if (ImGui::IsItemActivated()) pushUndo(d);
    if (!roofish) {
        int ang = (int)std::lround(pg->slope);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##slope", &ang, 0, 80, "slope %d\xc2\xb0 from upright")) setEdgeSlope(d, body, E.selP, E.selI, (float)ang);
        if (ImGui::IsItemActivated()) pushUndo(d);
        ImGui::TextDisabled("%s", pg->nz > 0.02f ? "leans back (faces up)" : (pg->nz < -0.02f ? "undercut (faces down)" : "upright"));
    } else ImGui::TextDisabled("Lies flat: only hit from above");
    float k = body == 1 && S.cast ? 0.92f : 1.0f;
    Plate Pl{t * k, roofish ? 0.0f : pg->slope};
    float area = pg->area * (pg->prof == 1 ? 2 : 1);
    if (!roofish) ImGui::Text("Line of sight: %d mm", (int)losThickness(Pl));
    ImGui::Text("Area %.2f m%s, %.2f t of steel", area, "\xc2\xb2", area * t * 0.00785f);
    float w = plateWork(pg->slope);
    if (body == 1 && S.cast) ImGui::TextDisabled("Cast turret: any shape costs the same; cast steel counts as 92%%");
    else if (w <= 0) ImGui::TextColored(ImVec4(0.55f, 0.9f, 0.55f, 1), "%s: plain plate, cheapest to make", roofish ? "Flat" : "Upright");
    else ImGui::TextColored(ImVec4(1, 0.75f, 0.4f, 1), "Sloped: bevelled edges, angled welds, +%d%% work", (int)(w * 200 + 0.5f));
    if (ImGui::Button("Split (add a corner)")) {
        pushUndo(d);
        insertCorner(d, body, E.selP, E.selI, 0.5f);
        fixBody(bodyOf(d, body));
    }
    if (!roofish) {
        ImGui::SameLine();
        if (ImGui::Button("Make upright")) { pushUndo(d); setEdgeSlope(d, body, E.selP, E.selI, 0); }
    }
    {
        int role = plateRole(*pg, body == 1, S.zF);
        char buf[96];
        snprintf(buf, sizeof buf, "Same thickness for every %s", plateName(role));
        if (ImGui::Button(buf)) {
            pushUndo(d);
            setRoleThick(d, role, (float)t);
        }
    }
    if (!roofish && Pl.t > 0) {
        ImGui::Spacing();
        gunTable(g, Pl, "plateguns");
        ImGui::TextWrapped("Sloping a plate makes shells travel through more steel and can make them bounce: "
                           "30 mm at 60%s stops what 50 mm upright would not. But sloped plates take longer to make.", DEG);
    }
}

void selectionPanel(App& a, Design& d, const HullShape& S, const DesignStats& s) {
    Game& g = a.g;
    if (E.selPart >= 0 && E.selPart < (int)d.bp.parts.size()) {
        Part& p = d.bp.parts[E.selPart];
        const PartInfo& I = PARTS[p.type];
        ImGui::TextColored(ImVec4(I.col.r, I.col.g, I.col.b, 1), "%s", partName(p.type, d.kind));
        ImGui::TextWrapped("%s", d.kind == DK_ATGUN ? "Crew position around the gun. Behind the shield = protected from frontal fire." : I.desc);
        std::string why = partProblem(d, E.selPart);
        if (!why.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4f, 0.3f, 1)); ImGui::TextWrapped("X %s", why.c_str()); ImGui::PopStyleColor(); }
        else ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "Placed OK%s", partInTurret(d, p) ? " (in the turret)" : "");
        float pos[3] = {p.x, p.y, p.z};
        ImGui::SetNextItemWidth(-1);
        if (ImGui::DragFloat3("##pos", pos, 0.01f, -5, 5, "%.2f m")) { p.x = pos[0]; p.y = pos[1]; p.z = pos[2]; }
        if (ImGui::IsItemActivated()) pushUndo(d);
        ImGui::TextDisabled("x forward   y left   z bottom");
        if (p.type == PA_ENGINE) {
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##engine", ENGINES[d.engine].name)) {
                for (int i = 0; i < ENGINE_COUNT; i++) {
                    bool lk = (ENGINES[i].tech == 1 && !g.tech.medium) || (ENGINES[i].tech == 2 && !g.tech.heavy);
                    std::string l = std::string(ENGINES[i].name) + (lk ? " (locked)" : "");
                    if (ImGui::Selectable(l.c_str(), d.engine == i, lk ? ImGuiSelectableFlags_Disabled : 0)) { pushUndo(d); d.engine = i; }
                }
                ImGui::EndCombo();
            }
        }
        if (ImGui::Button("Find a free spot")) {
            pushUndo(d);
            int t = p.type;
            d.bp.parts.erase(d.bp.parts.begin() + E.selPart);
            autoPlace(d, t);
            E.selPart = (int)d.bp.parts.size() - 1;
        }
        ImGui::SameLine();
        if (ImGui::Button("Remove (Del)")) {
            pushUndo(d);
            d.bp.parts.erase(d.bp.parts.begin() + E.selPart);
            E.selPart = -1;
        }
        return;
    }
    if (d.kind == DK_ATGUN && E.selPlate == PL_TF) {
        ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Gun shield");
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##thick", &d.shield, 0, 20, "%d mm thick");
        if (ImGui::IsItemActivated()) pushUndo(d);
        int ang = (int)std::lround(d.shieldA);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##slope", &ang, 0, 45, "lean back %d\xc2\xb0")) d.shieldA = (float)ang;
        if (ImGui::IsItemActivated()) pushUndo(d);
        Plate P{(float)d.shield, d.shieldA};
        ImGui::Text("Line of sight: %d mm", (int)losThickness(P));
        gunTable(g, P, "shieldguns");
        return;
    }
    if (E.selB >= 0 && d.kind != DK_ATGUN) {
        plateEditor(a, d, S);
        return;
    }
    if (d.kind == DK_ATGUN) {
        ImGui::TextWrapped("Click the shield to set its thickness, drag the white squares to shape it, drag crew from the palette.");
        (void)s;
        return;
    }
    ImGui::TextWrapped("The hull and turret are yours to shape, plate by plate:");
    ImGui::Bullet(); ImGui::TextWrapped("Drag a white corner to move it. Plates can't cross each other.");
    ImGui::Bullet(); ImGui::TextWrapped("Drag a small dot in the middle of a plate (or double-click the plate) to add a corner: "
                                         "bend it, step it, add as many facets as you like.");
    ImGui::Bullet(); ImGui::TextWrapped("Right-click a corner to remove it.");
    ImGui::Bullet(); ImGui::TextWrapped("SIDE view: the outline (front, rear, roof, floor plates). FRONT view: the cross-section "
                                         "(side plates, sponsons over the tracks), mirrored left and right.");
    ImGui::Bullet(); ImGui::TextWrapped("Click a plate to set its thickness and slope.");
    ImGui::Bullet(); ImGui::TextWrapped("Road wheels (circles): drag along the hull, right-click to remove; the Vehicle tab adds them "
                                         "and picks their type. The diamond sets the track height, the round knob the gun height.");
    ImGui::Bullet(); ImGui::TextWrapped("Drag seats and modules from the palette; right-click a part to remove it. Ctrl+Z undoes.");
    ImGui::Spacing();
    ImGui::TextWrapped("Upright and flat plates are the cheapest to make; every sloped plate needs bevelled edges and "
                       "angled welds, and every extra facet more welding. A cast turret can take any shape at no extra cost.");
}

void vehiclePanel(App& a, Design& d, const HullShape& S) {
    Game& g = a.g;
    ImGui::PushItemWidth(-130);
    int minGun = d.kind == DK_ATGUN ? 1 : 0;
    if (ImGui::BeginCombo("Main gun", gunName(d.gun, g.faction))) {
        for (int i = minGun; i <= 5; i++) {
            bool lk = i > g.tech.gunTier;
            std::string l = gunName(i, g.faction);
            if (i > 0) {
                char buf[64];
                snprintf(buf, sizeof buf, "  [pen %d mm, ring %.2f m]", (int)WEAPONS[gunWeapon(i)].pen, ringNeeded(i));
                l += buf;
            }
            if (lk) l += " (locked)";
            if (ImGui::Selectable(l.c_str(), d.gun == i, lk ? ImGuiSelectableFlags_Disabled : 0)) {
                pushUndo(d);
                if (d.kind == DK_ATGUN && d.name == gunDesignName(d.gun, g.faction)) d.name = gunDesignName(i, g.faction);
                d.gun = i;
            }
        }
        ImGui::EndCombo();
    }
    auto undoOnEdit = [&]() { if (ImGui::IsItemActivated()) pushUndo(d); };
    if (d.kind == DK_ATGUN) {
        ImGui::SeparatorText("Shield");
        ImGui::SliderInt("Thickness mm", &d.shield, 0, 20); undoOnEdit();
        ImGui::SliderFloat("Lean back", &d.shieldA, 0, 45, "%.0f deg"); undoOnEdit();
        ImGui::SliderFloat("Width", &d.shieldW, 0.6f, 3.0f, "%.2f m"); undoOnEdit();
        ImGui::SliderFloat("Height", &d.shieldH, 0.4f, 1.8f, "%.2f m"); undoOnEdit();
        ImGui::SeparatorText("Carriage");
        int wsel = d.atWheels == 4 ? 1 : 0;
        if (ImGui::RadioButton("2 wheels", wsel == 0)) { pushUndo(d); d.atWheels = 2; }
        ImGui::SameLine();
        if (ImGui::RadioButton("4 wheels", wsel == 1)) { pushUndo(d); d.atWheels = 4; }
        if (ImGui::Checkbox("Split trail (wide traverse)", &d.splitTrail)) pushUndo(d);
        ImGui::PopItemWidth();
        return;
    }
    Blueprint& b = d.bp;
    if (d.kind == DK_TANK) {
        if (ImGui::BeginCombo("Turret", turretBPName(b.turret))) {
            for (int i = 0; i < 3; i++) {
                bool lk = i == TB_CAST && !g.tech.cast;
                std::string l = std::string(turretBPName(i)) + (lk ? " (locked)" : "");
                if (ImGui::Selectable(l.c_str(), b.turret == i, lk ? ImGuiSelectableFlags_Disabled : 0)) {
                    pushUndo(d);
                    b.turret = i;
                    if (i != TB_NONE && b.tur.side.size() < 3) { // a fresh turret from the simple numbers
                        Blueprint tmp = b;
                        shapeFromParams(tmp, S.trackW);
                        b.tur = tmp.tur;
                    }
                }
            }
            ImGui::EndCombo();
        }
    }
    if (ImGui::Checkbox("Open top (no hull roof)", &b.openTop)) pushUndo(d);
    if (d.kind == DK_TANK && b.turret != TB_NONE)
        if (ImGui::Checkbox("Coaxial MG", &d.coaxMG)) pushUndo(d);
    ImGui::SeparatorText("Power and running gear");
    if (ImGui::BeginCombo("Engine", ENGINES[std::clamp(d.engine, 0, ENGINE_COUNT - 1)].name)) {
        for (int i = 0; i < ENGINE_COUNT; i++) {
            bool lk = (ENGINES[i].tech == 1 && !g.tech.medium) || (ENGINES[i].tech == 2 && !g.tech.heavy);
            std::string l = std::string(ENGINES[i].name) + (lk ? " (locked)" : "");
            if (ImGui::Selectable(l.c_str(), d.engine == i, lk ? ImGuiSelectableFlags_Disabled : 0)) { pushUndo(d); d.engine = i; }
        }
        ImGui::EndCombo();
    }
    if (d.kind == DK_TANK) {
        auto combo = [&](const char* label, int& v, int n, const char* (*nameFn)(int), bool (*locked)(const Tech&, int)) {
            if (ImGui::BeginCombo(label, nameFn(v))) {
                for (int i = 0; i < n; i++) {
                    bool lk = locked && locked(g.tech, i);
                    std::string l = std::string(nameFn(i)) + (lk ? " (locked)" : "");
                    if (ImGui::Selectable(l.c_str(), v == i, lk ? ImGuiSelectableFlags_Disabled : 0)) { pushUndo(d); v = i; }
                }
                ImGui::EndCombo();
            }
        };
        combo("Tracks", d.tracks, 3, trackName, [](const Tech& t, int i) { return i == TR_WIDE && !t.wide; });
        combo("Suspension", d.susp, 3, suspName, [](const Tech& t, int i) { return i == SU_TORSION && !t.torsion; });
        static const char* wn[4] = {"Small, in pairs (bogies)", "Large (Christie)", "Medium road wheels", "Interleaved (overlapping)"};
        if (ImGui::BeginCombo("Road wheels", wn[std::clamp(d.wheelStyle, 0, 3)])) {
            for (int i = 0; i < 4; i++)
                if (ImGui::Selectable(wn[i], d.wheelStyle == i)) { pushUndo(d); d.wheelStyle = i; d.wheelX.clear(); }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Any wheels on any springs. Bigger wheels carry more and hide more of the lower hull;\n"
                              "interleaved wheels cover the side twice over but weigh more.");
        int n = d.roadWheels;
        if (ImGui::SliderInt("Wheels per side", &n, 2, 12)) { d.roadWheels = n; d.wheelX.clear(); }
        undoOnEdit();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("More road wheels share the weight: a smoother ride (faster, steadier aim on the move),\n"
                              "more of the lower hull hidden behind steel, and a shot-off wheel matters less.\nEach one costs weight and parts.");
        ImGui::SliderInt("Return rollers", &d.rollers, 0, 6); undoOnEdit();
        float th = b.trackH;
        if (ImGui::SliderFloat("Track height", &th, 0.6f, 1.8f, "%.2f m")) { b.trackH = th; }
        undoOnEdit();
        if (ImGui::Button("Space the wheels evenly")) { pushUndo(d); d.wheelX.clear(); }
        ImGui::SameLine();
        if (ImGui::Button("+ wheel")) {
            pushUndo(d);
            materializeWheels(d, S);
            std::vector<float> w = d.wheelX;
            std::sort(w.begin(), w.end());
            float x = (S.xT + S.xN) * 0.5f, gap = 0;
            for (size_t i = 0; i + 1 < w.size(); i++)
                if (w[i + 1] - w[i] > gap) { gap = w[i + 1] - w[i]; x = (w[i] + w[i + 1]) * 0.5f; }
            d.wheelX.push_back(x);
            d.roadWheels = (int)d.wheelX.size();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(d.roadWheels <= 2);
        if (ImGui::Button("- wheel")) {
            pushUndo(d);
            materializeWheels(d, S);
            if (!d.wheelX.empty()) d.wheelX.pop_back();
            d.roadWheels = (int)d.wheelX.size();
        }
        ImGui::EndDisabled();
    }
    ImGui::SeparatorText("Size (or drag the corners)");
    {
        float L = S.x1 - S.x0, W = 0, H = S.zR - S.zB;
        for (auto& q : b.hull.cross) W = std::max(W, 2 * q.u);
        float nl = L, nw = W, nh = H;
        if (ImGui::SliderFloat("Hull length", &nl, 2.5f, 9.5f, "%.2f m") && nl > 0.1f) scaleBody(b.hull, 0, nl / L, (S.x0 + S.x1) * 0.5f);
        undoOnEdit();
        if (ImGui::SliderFloat("Hull width", &nw, 1.0f, 3.6f, "%.2f m") && nw > 0.1f && W > 0.1f) scaleBody(b.hull, 1, nw / W, 0);
        undoOnEdit();
        if (ImGui::SliderFloat("Hull height", &nh, 0.6f, 2.8f, "%.2f m") && nh > 0.1f) scaleBody(b.hull, 2, nh / H, S.zB);
        undoOnEdit();
    }
    if (S.turret) {
        float L = S.tx1 - S.tx0, W = 2 * S.tw, H = S.tH;
        float nl = L, nw = W, nh = H;
        if (ImGui::SliderFloat("Turret length", &nl, 0.8f, 4.0f, "%.2f m") && L > 0.1f) scaleBody(b.tur, 0, nl / L, 0);
        undoOnEdit();
        if (ImGui::SliderFloat("Turret width", &nw, 0.8f, 3.4f, "%.2f m") && W > 0.1f) scaleBody(b.tur, 1, nw / W, 0);
        undoOnEdit();
        if (ImGui::SliderFloat("Turret height", &nh, 0.35f, 1.5f, "%.2f m") && H > 0.05f) scaleBody(b.tur, 2, nh / H, 0);
        undoOnEdit();
        ImGui::SliderFloat("Turret position", &b.tx, S.x0, S.x1, "%.2f m"); undoOnEdit();
    } else if (b.openTop) {
        ImGui::SliderFloat("Gun mount", &b.tx, S.x0, S.x1, "%.2f m"); undoOnEdit();
    }
    if (d.gun > 0) {
        bool autoG = b.gunZ < 0;
        if (ImGui::Checkbox("Automatic gun height", &autoG)) {
            pushUndo(d);
            float br[6];
            if (autoG) b.gunZ = -1;
            else if (breechBox(d, br)) b.gunZ = (br[4] + br[5]) * 0.5f - (S.turret ? S.tz0 : 0.0f);
        }
        if (!autoG) { ImGui::SliderFloat("Gun height", &b.gunZ, 0.1f, S.turret ? S.tH : S.zR, "%.2f m"); undoOnEdit(); }
    }
    ImGui::PopItemWidth();
    ImGui::Spacing();
    if (ImGui::Button("Auto-arrange interior")) { pushUndo(d); autoLayout(d); E.selPart = -1; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Re-place every seat and module in a sensible spot (keeps the same parts).");
    ImGui::SameLine();
    if (ImGui::BeginCombo("##preset", "Start from...", ImGuiComboFlags_NoArrowButton)) {
        const char* pn[] = {"Light tank", "Medium tank", "Casemate tank destroyer", "Heavy tank"};
        const int pi[] = {1, 3, 4, 5};
        for (int k = 0; k < 4; k++)
            if (d.kind == DK_TANK && ImGui::Selectable(pn[k])) {
                pushUndo(d);
                std::string keep = d.name;
                d = presetDesign(pi[k], g.faction);
                d.name = keep;
                clearSel();
            }
        if (d.kind == DK_HALFTRACK && ImGui::Selectable("Armoured half-track")) {
            pushUndo(d);
            std::string keep = d.name;
            d = presetDesign(2, g.faction);
            d.name = keep;
            clearSel();
        }
        ImGui::EndCombo();
    }
}

void statsPanel(App& a, const Design& d, const DesignStats& s) {
    Game& g = a.g;
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Performance");
    ImGui::Text("Weight %.1f t", s.weight);
    if (d.kind != DK_ATGUN) {
        ImGui::Text("  armour plate %.1f t (turret %.1f t)", s.plateMass + s.turretMass, s.turretMass);
        ImGui::Text("Engine %d hp  (%.1f hp/t)", (int)s.power, s.power / std::max(0.1f, s.weight));
    }
    ImGui::Text("Speed %.2f tiles/s", s.speed);
    if (d.kind == DK_ATGUN) ImGui::TextDisabled("  (1.10 when towed by a truck)");
    if (d.kind == DK_TANK) {
        ImGui::Text("Ground pressure %.2f kg/cm%s", s.pressure, "\xc2\xb2");
        ImGui::Text("Road wheels %d per side, %.1f t on each", s.wheels, s.weight / std::max(1, 2 * s.wheels));
        ImGui::Text("Suspension load %d%%  (ride: speed x%.2f)", (int)(s.suspLoad * 100), s.rideK);
        ImGui::Text("Firing on the move: %d%% of standing accuracy", (int)(s.moveAcc * 100 + 0.5f));
        ImGui::Text("Lower side behind road wheels: %d%% (+%d mm)", (int)(s.arm.wheelCover * 100), (int)s.arm.wheelArmor);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("A shell at the lower side may hit a road wheel first. Wheels can be shot off;\n"
                              "lose 40%% of one side's wheels and the track comes off.");
    }
    ImGui::Text("Hit points %d   Target size %.2f", (int)s.hp, s.size);
    ImGui::Text("Crew %d", s.crew);
    if (s.passengers) { ImGui::SameLine(); ImGui::Text("+ %d passengers", s.passengers); }
    if (d.gun > 0) {
        const Weapon& W = WEAPONS[gunWeapon(d.gun)];
        ImGui::Text("Gun: pen %d mm, dmg %d, HE %d", (int)W.pen, (int)W.dmgHard, (int)W.dmgSoft);
        ImGui::Text("Reload %.1f s, range %d tiles", W.reload * s.reloadK, (int)W.range);
    }
    if (d.kind == DK_ATGUN) ImGui::Text("Crew behind the shield: %d%%", (int)(s.cover * 100));
    else ImGui::Text("%s", s.casemate ? "Fixed gun: the hull turns to aim" : "Traversing mount");
    if (!s.casemate && d.kind != DK_ATGUN) ImGui::Text("Turret traverse %.0f deg/s", s.traverse * 180 / PI_F);
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Production");
    ImGui::Text("Assembly %ds + %d %s", (int)s.buildTime, s.moneyCost, currencyName(g.faction));
    if (d.kind != DK_ATGUN) ImGui::Text("Plates %d, sloped %d (extra work %.1f)", s.nPlates, s.nSloped, s.slopeWork);
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Bill of materials");
    for (int i = 1; i < I_COUNT; i++)
        if (s.bom[i] > 0) itemLine(g, i, s.bom[i]);
    ImGui::Spacing();
    for (auto& n : s.notes) { ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.8f, 0.4f, 1)); ImGui::TextWrapped("! %s", n.c_str()); ImGui::PopStyleColor(); }
}

void armourPanel(App& a, Design& d, const HullShape& S, const DesignStats& s) {
    Game& g = a.g;
    if (d.kind == DK_ATGUN) {
        ImGui::Text("Shield %d mm at %d%s", d.shield, (int)d.shieldA, DEG);
        gunTable(g, s.arm.hf, "shield");
        return;
    }
    ImGui::Text("Front: %d mm average line of sight", (int)s.armorF);
    ImGui::Text("Side: weakest sizeable plate %d mm", (int)s.armorS);
    if (ImGui::BeginTable("plates", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Plate");
        ImGui::TableSetupColumn("mm");
        ImGui::TableSetupColumn("slope");
        ImGui::TableSetupColumn("LOS");
        ImGui::TableSetupColumn("m\xc2\xb2");
        ImGui::TableHeadersRow();
        for (int body = 0; body < 2; body++) {
            if (body == 1 && !S.turret) break;
            std::vector<PlateGeo> P;
            bodyPlates(bodyOf(d, body), body == 0 && d.bp.openTop, S.zR, P);
            std::vector<std::string> names;
            bodyPlateNames(P, body == 1, S.zF, names);
            for (size_t k = 0; k < P.size(); k++) {
                const PlateGeo& pg = P[k];
                if (pg.open) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                bool sel = E.selB == body && E.selP == pg.prof && E.selI == pg.idx;
                std::string l = names[k] + "##" + std::to_string(body) + "_" + std::to_string(pg.prof) + "_" + std::to_string(pg.idx);
                if (ImGui::Selectable(l.c_str(), sel, ImGuiSelectableFlags_SpanAllColumns)) {
                    E.selB = body; E.selP = pg.prof; E.selI = pg.idx; E.selPart = -1;
                }
                ImGui::TableNextColumn();
                ImGui::Text("%d", (int)std::lround(pg.t));
                ImGui::TableNextColumn();
                bool flat = std::fabs(pg.nz) > 0.97f;
                if (flat) ImGui::TextDisabled("flat");
                else ImGui::Text("%d%s", (int)std::lround(pg.slope), DEG);
                ImGui::TableNextColumn();
                if (!flat) ImGui::Text("%d", (int)losThickness(Plate{pg.t, pg.slope}));
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", pg.area * (pg.prof == 1 ? 2 : 1));
            }
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Front plate shells meet most vs enemy guns");
    gunTable(g, s.arm.hf, "ufp");
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Side plate shells meet most vs enemy guns");
    gunTable(g, s.arm.hs, "side");
    if (s.arm.turret) {
        ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Turret front vs enemy guns");
        gunTable(g, s.arm.tf, "tf");
    }
}

// what one of these costs, right-aligned on the status line
struct CostPiece { std::string t; ImVec4 c; };
void costPieces(Game& g, const DesignStats& s, std::vector<CostPiece>& pcs) {
    static const char* shortName[I_COUNT] = {};
    if (!shortName[I_HULL]) {
        for (int i = 0; i < I_COUNT; i++) shortName[i] = ITEMS[i].name;
        shortName[I_HULL] = "hull sect.";
        shortName[I_PLATE] = "plate";
        shortName[I_CASTING] = "casting";
        shortName[I_TRACK] = "track";
        shortName[I_WHEEL] = "wheels";
        shortName[I_MECH] = "mech.";
        shortName[I_ENGINE] = "engine";
        shortName[I_MG] = "MG";
        shortName[I_RIFLE] = "carbine";
    }
    pcs.clear();
    for (int i = 1; i < I_COUNT; i++) {
        if (s.bom[i] <= 0) continue;
        Color c = ITEMS[i].col;
        ImVec4 col(0.45f + c.r * 0.55f, 0.45f + c.g * 0.55f, 0.45f + c.b * 0.55f, 1);
        char buf[48];
        snprintf(buf, sizeof buf, "%d %s", s.bom[i], shortName[i]);
        pcs.push_back({buf, col});
    }
    char buf[64];
    snprintf(buf, sizeof buf, "| %ds  %d %s", (int)s.buildTime, s.moneyCost, currencyName(g.faction));
    pcs.push_back({buf, ImVec4(0.85f, 0.85f, 0.75f, 1)});
}
float costWidth(Game& g, const DesignStats& s) {
    std::vector<CostPiece> pcs;
    costPieces(g, s, pcs);
    float sp = ImGui::GetStyle().ItemSpacing.x, w = 0;
    for (auto& p : pcs) w += ImGui::CalcTextSize(p.t.c_str()).x + sp;
    return w;
}
void costLine(Game& g, const DesignStats& s, float right) {
    std::vector<CostPiece> pcs;
    costPieces(g, s, pcs);
    float w = costWidth(g, s);
    float x0 = ImGui::GetCursorPosX();
    float lineEnd = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
    float start = right - w;
    if (start > lineEnd + ui(20)) { ImGui::SameLine(start); }
    else ImGui::SetCursorPosX(std::max(x0, right - w));
    ImGui::BeginGroup();
    for (size_t k = 0; k < pcs.size(); k++) {
        if (k) ImGui::SameLine();
        ImGui::TextColored(pcs[k].c, "%s", pcs[k].t.c_str());
    }
    ImGui::EndGroup();
    if (ImGui::IsItemHovered()) {
        std::string tip = "Resources for one vehicle (HQ stock in brackets):\n";
        for (int i = 1; i < I_COUNT; i++)
            if (s.bom[i] > 0) tip += "  " + std::to_string(s.bom[i]) + " x " + itemName(i, g.faction) + "  (" + std::to_string(g.stock[i]) + ")\n";
        ImGui::SetTooltip("%s", tip.c_str());
    }
}

} // namespace

std::vector<DesignerProbe> g_designerProbe;
std::string g_designerMsg;
int g_designerSel[3] = {-1, 0, 0};

// ---------------------------------------------------------------- the window
void designWindow(App& a) {
    Game& g = a.g;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(ui(120), ui(40)), uiCond("design"));
    ImGui::SetNextWindowSize(ImVec2(std::min(ui(1380), io.DisplaySize.x - ui(140)), std::min(ui(820), io.DisplaySize.y - ui(60))), uiCond("design"));
    if (!ImGui::Begin("Design Bureau", &a.showDesign, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }
    if (g.designs.empty()) g.designs.push_back(presetDesign(1, g.faction));
    a.designSel = std::clamp(a.designSel, 0, (int)g.designs.size() - 1);
    if (E.design != a.designSel) { E = EdState{}; E.design = a.designSel; }
    E.msgT -= io.DeltaTime;

    // ---------------- left: designs and the parts palette
    ImGui::BeginChild("left", ImVec2(ui(205), 0), ImGuiChildFlags_Borders);
    ImGui::TextDisabled("Designs");
    for (int i = 0; i < (int)g.designs.size(); i++) {
        DesignStats s = computeStats(g.designs[i], g.tech, g.faction);
        std::string l = g.designs[i].name + "##" + std::to_string(i);
        ImGui::PushStyleColor(ImGuiCol_Text, s.errors.empty() ? ImVec4(0.9f, 0.95f, 0.9f, 1) : ImVec4(0.75f, 0.55f, 0.5f, 1));
        if (ImGui::Selectable(l.c_str(), a.designSel == i)) a.designSel = i;
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
    auto add = [&](int preset, const char* name) {
        Design d = presetDesign(preset, g.faction);
        d.name = name;
        g.designs.push_back(d);
        a.designSel = (int)g.designs.size() - 1;
    };
    if (ImGui::Button("+ Tank", ImVec2(-1, 0))) add(1, "New tank");
    if (ImGui::Button("+ Half-track", ImVec2(-1, 0))) add(2, "New half-track");
    if (ImGui::Button("+ AT gun", ImVec2(-1, 0))) add(0, "New AT gun");
    if (ImGui::Button("Duplicate", ImVec2(-1, 0))) {
        Design d = g.designs[a.designSel];
        d.name += " mod.";
        g.designs.push_back(d);
        a.designSel = (int)g.designs.size() - 1;
    }
    bool inUse = false;
    for (auto& b : g.buildings) if (b.alive && b.type == B_ASSEMBLY && b.design == a.designSel) inUse = true;
    ImGui::BeginDisabled(inUse || g.designs.size() <= 1);
    if (ImGui::Button("Delete design", ImVec2(-1, 0))) {
        int del = a.designSel;
        g.designs.erase(g.designs.begin() + del);
        for (auto& b : g.buildings)
            if (b.alive && b.type == B_ASSEMBLY && b.design > del) b.design--;
        a.designSel = std::max(0, del - 1);
    }
    ImGui::EndDisabled();
    if (inUse) ImGui::TextDisabled("(in production)");
    a.designSel = std::clamp(a.designSel, 0, (int)g.designs.size() - 1);
    if (E.design != a.designSel) { E = EdState{}; E.design = a.designSel; }
    Design& d = g.designs[a.designSel];
    if (d.kind != DK_ATGUN && (d.bp.hull.side.size() < 3 || d.bp.hull.cross.size() < 2)) { // older data: build the outlines now
        HullShape S0 = hullShape(d);
        d.bp.hull = S0.hull;
        d.bp.tur = S0.tur;
    }

    ImGui::Separator();
    ImGui::TextDisabled("Parts - drag into a view");
    for (int t = 0; t < PA_COUNT; t++) {
        if (d.kind == DK_ATGUN && !(t == PA_GUNNER || t == PA_LOADER || t == PA_COMMANDER || t == PA_PASSENGER)) continue;
        int count = 0;
        for (auto& p : d.bp.parts) if (p.type == t) count++;
        const PartInfo& I = PARTS[t];
        ImGui::PushID(t);
        ImVec2 c = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(c, ImVec2(c.x + ui(10), c.y + ImGui::GetFrameHeight()), col32(I.col));
        ImGui::SetCursorScreenPos(ImVec2(c.x + ui(14), c.y));
        if (ImGui::Button(partName(t, d.kind), ImVec2(-ui(28), 0))) {
            pushUndo(d);
            autoPlace(d, t);
            E.selPart = (int)d.bp.parts.size() - 1;
            E.selPlate = E.selB = -1;
        }
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("IA_PART", &t, sizeof(int));
            ImGui::Text("Place: %s", partName(t, d.kind));
            ImGui::EndDragDropSource();
        }
        if (ImGui::IsItemHovered() && !ImGui::GetDragDropPayload())
            ImGui::SetTooltip("%s\n\nClick: put one in a free spot. Drag: place it yourself.", d.kind == DK_ATGUN ? "Crew member" : I.desc);
        ImGui::SameLine();
        ImGui::TextDisabled("%d", count);
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::SameLine();

    DesignStats s = computeStats(d, g.tech, g.faction);
    HullShape S = hullShape(d);

    // ---------------- middle: the views
    float rightW = ui(370);
    ImGui::BeginChild("mid", ImVec2(ImGui::GetContentRegionAvail().x - rightW - 8, 0), 0,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        char name[64];
        snprintf(name, sizeof name, "%s", d.name.c_str());
        ImGui::SetNextItemWidth(ui(220));
        if (ImGui::InputText("##name", name, sizeof name)) d.name = name;
        ImGui::SameLine();
        ImGui::TextDisabled("[%s]", kindName(d.kind));
        ImGui::SameLine();
        ImGui::Checkbox("Snap", &E.snap);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Snap corners to 5 cm and angles to whole degrees");
        ImGui::SameLine();
        if (d.kind != DK_ATGUN) { ImGui::Checkbox("X-ray 3D", &a.pvXray); ImGui::SameLine(); }
        ImGui::BeginDisabled(E.zoom == 1 && E.panU[0] == 0 && E.panV[0] == 0 && E.panU[1] == 0 && E.panV[1] == 0 && E.panU[2] == 0 && E.panV[2] == 0);
        if (ImGui::Button("Fit")) {
            E.zoom = 1;
            for (int k = 0; k < 3; k++) E.panU[k] = E.panV[k] = 0;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Mouse wheel zooms the drawings, middle mouse button pans them. Fit puts them back.");
        ImGui::SameLine();
        ImGui::BeginDisabled(E.undo.empty());
        bool doUndo = ImGui::Button("Undo");
        ImGui::EndDisabled();
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z) && !io.WantTextInput)
            doUndo = true;
        if (doUndo && !E.undo.empty()) {
            d = E.undo.back();
            E.undo.pop_back();
            E.selPart = -1;
            E.selB = -1;
            S = hullShape(d);
            s = computeStats(d, g.tech, g.faction);
        }
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float statusH = ui(48);
    // side and top views get more width: a vehicle is long and low. Front and 3D share the narrower column
    float vw = std::floor((avail.x - 6) * 0.61f), fw = avail.x - 6 - vw, vh = std::floor((avail.y - statusH - 6) * 0.5f);
    ImVec2 base = ImGui::GetCursorScreenPos();
    View views[3];
    views[VK_SIDE].kind = VK_SIDE; views[VK_SIDE].o = base;
    views[VK_FRONT].kind = VK_FRONT; views[VK_FRONT].o = ImVec2(base.x + vw + 6, base.y);
    views[VK_TOP].kind = VK_TOP; views[VK_TOP].o = ImVec2(base.x, base.y + vh + 6);
    // one scale for all three views (fits the larger of the vehicle or a standard frame, so it is stable while editing)
    // the frame only changes while nothing is being dragged, so the view does not slide under the mouse
    static float frameL = 0, frameH = 0, frameW = 0, frameC = 0;
    static int frameFor = -1;
    if (d.kind == DK_ATGUN) { frameL = 4.6f; frameH = 2.4f; frameW = 3.2f; frameC = -0.7f; }
    else if (E.drag == 0 || frameFor != a.designSel || frameL == 0) {
        float gunL = d.gun > 0 ? gunLength(d.gun) * M_PER_TILE * 0.3f : 0.0f;
        frameL = std::max(5.0f, S.x1 - S.x0 + 0.8f + gunL);
        frameC = (S.x0 + S.x1) * 0.5f + gunL * 0.5f;
        frameH = std::max(2.6f, (S.turret ? S.tz1 : S.zR) + 0.7f);
        frameW = std::max(3.0f, S.W + 0.7f);
    }
    frameFor = a.designSel;
    float sc = std::min({vw / frameL, vh / frameH, fw / frameW, vh / frameW});
    float baseU[3] = {frameC, 0, frameC}, baseV[3] = {frameH * 0.45f, frameH * 0.45f, 0};
    for (int k = 0; k < 3; k++) {
        views[k].sz = ImVec2(k == VK_FRONT ? fw : vw, vh);
        views[k].s = sc * E.zoom;
        views[k].cu = baseU[k] + E.panU[k];
        views[k].cv = baseV[k] + E.panV[k];
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::vector<Grab> grabs;
    buildGrabs(d, S, grabs);
    g_designerProbe.clear();
    for (auto& gb : grabs) {
        ImVec2 p = views[gb.view].S(gb.u, gb.v);
        g_designerProbe.push_back({gb.kind, gb.body, gb.prof, gb.idx, gb.mirror, gb.view, p.x, p.y});
    }
    std::vector<int> bad = s.badParts;
    const ImGuiPayload* payload = ImGui::GetDragDropPayload();
    bool dragPayload = payload && payload->IsDataType("IA_PART");
    bool changed = false;
    // plate shapes (for thickness and slope labels)
    std::vector<PlateGeo> plates[2];
    if (d.kind != DK_ATGUN) {
        bodyPlates(d.bp.hull, d.bp.openTop, S.zR, plates[0]);
        if (S.turret) bodyPlates(d.bp.tur, false, 0, plates[1]);
    }

    for (int k = 0; k < 3; k++) {
        View& V = views[k];
        dl->PushClipRect(V.o, ImVec2(V.o.x + V.sz.x, V.o.y + V.sz.y), true);
        drawGrid(dl, V);
        drawContext(dl, d, S, V);
        if (k == VK_TOP) drawTopOutline(dl, d, S, V);
        std::vector<Edge> edges, closing;
        bodyEdges(d, S, k, edges, closing);
        // silhouettes
        if (d.kind != DK_ATGUN && k == VK_SIDE) {
            for (int body = 0; body < 2; body++) {
                if (body == 1 && !S.turret) break;
                const auto& P = ptsOf(d, body, 0);
                std::vector<ImVec2> poly;
                for (auto& q : P) { float u, v; toView(S, body, 0, false, q, u, v); poly.push_back(V.S(u, v)); }
                if (poly.size() >= 3) dl->AddConcavePolyFilled(poly.data(), (int)poly.size(), body == 0 ? IM_COL32(64, 74, 60, 150) : IM_COL32(74, 84, 66, 160));
            }
        } else if (d.kind != DK_ATGUN && k == VK_FRONT) {
            for (int body = 0; body < 2; body++) {
                if (body == 1 && !S.turret) break;
                const auto& C = ptsOf(d, body, 1);
                std::vector<ImVec2> poly;
                for (size_t i = 0; i < C.size(); i++) { float u, v; toView(S, body, 1, false, C[i], u, v); poly.push_back(V.S(u, v)); }
                for (size_t i = C.size(); i-- > 0;) { float u, v; toView(S, body, 1, true, C[i], u, v); poly.push_back(V.S(u, v)); }
                if (poly.size() >= 3) dl->AddConcavePolyFilled(poly.data(), (int)poly.size(), body == 0 ? IM_COL32(64, 74, 60, 150) : IM_COL32(74, 84, 66, 160));
            }
        }
        // parts, far ones first
        std::vector<int> order;
        for (int i = 0; i < (int)d.bp.parts.size(); i++) order.push_back(i);
        auto depthOf = [&](int i) {
            float b[6];
            partBox(d, d.bp.parts[i], b);
            return k == VK_SIDE ? -b[2] : (k == VK_FRONT ? b[1] : b[5]);
        };
        std::sort(order.begin(), order.end(), [&](int x, int y) { return depthOf(x) < depthOf(y); });
        for (int i : order) {
            float b[6];
            partBox(d, d.bp.parts[i], b);
            float u0, v0, u1, v1;
            partUV(V, b, u0, v0, u1, v1);
            const PartInfo& I = PARTS[d.bp.parts[i].type];
            bool isBad = std::find(bad.begin(), bad.end(), i) != bad.end();
            bool sel = i == E.selPart;
            ImVec2 p0 = V.S(u0, v1), p1 = V.S(u1, v0);
            dl->AddRectFilled(p0, p1, col32(I.col, sel ? 0.95f : 0.72f), isPerson(d.bp.parts[i].type) ? 0.12f * V.s : 2.0f);
            dl->AddRect(p0, p1, isBad ? IM_COL32(255, 60, 40, 255) : (sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 20, 20, 200)),
                        isPerson(d.bp.parts[i].type) ? 0.12f * V.s : 2.0f, 0, isBad || sel ? 2.5f : 1.0f);
            if (p1.x - p0.x > 22 && p1.y - p0.y > 12) {
                const char* tag = d.kind == DK_ATGUN ? (d.bp.parts[i].type == PA_PASSENGER ? "AMM" : I.tag) : I.tag;
                ImVec2 ts = ImGui::CalcTextSize(tag);
                if (ts.x < p1.x - p0.x - 2)
                    dl->AddText(ImVec2((p0.x + p1.x - ts.x) * 0.5f, (p0.y + p1.y - ts.y) * 0.5f), IM_COL32(15, 15, 15, 255), tag);
            }
        }
        // plates
        for (auto& e : closing) dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), IM_COL32(150, 150, 140, 200), 1.5f);
        float cu = 0, cv = 0; // middle of the vehicle in this view (labels are pushed outwards)
        if (k == VK_SIDE) { cu = (S.x0 + S.x1) * 0.5f; cv = (S.zB + (S.turret ? S.tz1 : S.zR)) * 0.5f; }
        else cv = (S.zB + (S.turret ? S.tz1 : S.zR)) * 0.5f;
        for (auto& e : edges) {
            const PlateGeo* pg = findPlate(plates[e.body], e.prof, e.idx);
            const auto& P = ptsOf(d, e.body, e.prof);
            float t = P[e.idx].t;
            bool open = pg && pg->open;
            if (open) {
                dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), IM_COL32(120, 120, 120, 160), 1); // open roof
                continue;
            }
            float w = std::clamp(1.5f + t / 18.0f, 1.5f, 8.0f);
            bool sel = E.selB == e.body && E.selP == e.prof && E.selI == e.idx;
            if (sel) dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), IM_COL32(255, 255, 255, 255), w + 4);
            dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), plateCol(t), w);
            ImVec2 A = V.S(e.u0, e.v0), B = V.S(e.u1, e.v1);
            float slen = std::hypot(B.x - A.x, B.y - A.y);
            if (pg && t >= 0.5f && slen > ui(26) && !e.mirror && V.s > 30) {
                std::string l = edgeLabel(t, pg->slope);
                ImVec2 m((A.x + B.x) * 0.5f, (A.y + B.y) * 0.5f);
                ImVec2 c0 = V.S(cu, cv);
                float dx = m.x - c0.x, dy = m.y - c0.y, dd = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
                ImVec2 ts = ImGui::CalcTextSize(l.c_str());
                ImVec2 at(m.x + dx / dd * 16 - ts.x * 0.5f, m.y + dy / dd * 12 - ts.y * 0.5f);
                dl->AddRectFilled(ImVec2(at.x - 2, at.y - 1), ImVec2(at.x + ts.x + 2, at.y + ts.y + 1), IM_COL32(20, 24, 28, 200), 3);
                dl->AddText(at, IM_COL32(235, 235, 220, 255), l.c_str());
            }
        }
        if (d.kind == DK_ATGUN) {
            std::vector<AtEdge> ae;
            atEdges(d, k, ae);
            for (auto& e : ae) {
                float w = std::clamp(1.5f + d.shield / 18.0f, 1.5f, 8.0f);
                if (E.selPlate == PL_TF) dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), IM_COL32(255, 255, 255, 255), w + 4);
                dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), plateCol((float)d.shield), w);
                if (e.label && V.s > 30) {
                    std::string l = atPlateLabel(d);
                    ImVec2 m((V.S(e.u0, e.v0).x + V.S(e.u1, e.v1).x) * 0.5f + 14, (V.S(e.u0, e.v0).y + V.S(e.u1, e.v1).y) * 0.5f);
                    dl->AddText(m, IM_COL32(235, 235, 220, 255), l.c_str());
                }
            }
        }
        // hover
        ImGui::SetCursorScreenPos(V.o);
        ImGui::PushID(k);
        ImGui::InvisibleButton("view", V.sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        ImVec2 mp = io.MousePos;
        float mu, mv;
        V.W(mp, mu, mv);
        bool hovered = ImGui::IsItemHovered();
        if (hovered && io.MouseWheel != 0) {
            float nz = std::clamp(E.zoom * (io.MouseWheel > 0 ? 1.15f : 1 / 1.15f), 0.5f, 8.0f);
            float ns = sc * nz;
            // the point under the mouse stays put in this view; the others zoom about their middle
            float ox = mp.x - V.o.x - V.sz.x * 0.5f, oy = mp.y - V.o.y - V.sz.y * 0.5f;
            E.panU[k] = mu - ox / ns - baseU[k];
            E.panV[k] = mv + oy / ns - baseV[k];
            E.zoom = nz;
            if (nz == 1) for (int j = 0; j < 3; j++) E.panU[j] = E.panV[j] = 0;
        }
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) E.panView = k;
        if (E.panView == k) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) E.panView = -1;
            else {
                E.panU[k] -= io.MouseDelta.x / V.s;
                E.panV[k] += io.MouseDelta.y / V.s;
                // the side and top views share the length axis, the side and front views the height
                if (k == VK_SIDE) { E.panU[VK_TOP] = E.panU[k]; E.panV[VK_FRONT] = E.panV[k]; }
                if (k == VK_TOP) E.panU[VK_SIDE] = E.panU[k];
                if (k == VK_FRONT) E.panV[VK_SIDE] = E.panV[k];
            }
        }
        int hovGrab = -1, hovPart = -1;
        const Edge* hovEdge = nullptr;
        bool hovShield = false, hovTurret = false;
        if (hovered && E.drag == 0) {
            float best = ui(8);
            for (int i = 0; i < (int)grabs.size(); i++) {
                const Grab& gb = grabs[i];
                if (gb.view != k) continue;
                ImVec2 p = V.S(gb.u, gb.v);
                float dd = std::max(std::fabs(p.x - mp.x), std::fabs(p.y - mp.y)) + (gb.kind == G_MID ? ui(2.5f) : 0.0f);
                if (dd < best) { best = dd; hovGrab = i; }
            }
            if (hovGrab < 0) hovPart = pickPart(d, V, mu, mv);
            if (hovGrab < 0 && hovPart < 0) {
                float bd = ui(6);
                for (auto& e : edges) {
                    float dd = segDist(mp, V.S(e.u0, e.v0), V.S(e.u1, e.v1));
                    if (dd < bd) { bd = dd; hovEdge = &e; }
                }
                if (d.kind == DK_ATGUN) {
                    std::vector<AtEdge> ae;
                    atEdges(d, k, ae);
                    for (auto& e : ae) if (segDist(mp, V.S(e.u0, e.v0), V.S(e.u1, e.v1)) < ui(6)) hovShield = true;
                }
                if (!hovEdge && !hovShield && d.kind != DK_ATGUN) hovTurret = insideTurretUV(S, V, mu, mv) || (S.openTop && !S.turret && k == VK_TOP && std::fabs(mu - d.bp.tx) < 0.3f && std::fabs(mv) < 0.4f);
            }
            if (hovGrab >= 0) {
                const Grab& gb = grabs[hovGrab];
                if (gb.kind == G_CORNER) {
                    const BPt& q = ptsOf(d, gb.body, gb.prof)[gb.idx];
                    ImGui::SetTooltip("%s\n%s corner at %.2f, %.2f m", grabTip(gb), gb.body == 1 ? "Turret" : "Hull", q.u, q.v);
                } else ImGui::SetTooltip("%s", grabTip(gb));
            } else if (hovPart >= 0) {
                std::string why = partProblem(d, hovPart);
                ImGui::SetTooltip("%s%s%s", partName(d.bp.parts[hovPart].type, d.kind), why.empty() ? "" : "\n", why.c_str());
            } else if (hovEdge) {
                const PlateGeo* pg = findPlate(plates[hovEdge->body], hovEdge->prof, hovEdge->idx);
                std::string nm = bodyPlateName(d.bp, hovEdge->body, hovEdge->prof, hovEdge->idx, S.zF);
                float t = ptsOf(d, hovEdge->body, hovEdge->prof)[hovEdge->idx].t;
                ImGui::SetTooltip("%s: %s\nClick to edit, double-click to add a corner", nm.c_str(), edgeLabel(t, pg ? pg->slope : 0).c_str());
            } else if (hovShield) ImGui::SetTooltip("Gun shield: %s", atPlateLabel(d).c_str());
            else if (hovTurret) ImGui::SetTooltip("Drag to move the %s along the hull", S.turret ? "turret" : "gun mount");
        }
        // draw the grabs (over everything)
        for (int i = 0; i < (int)grabs.size(); i++) {
            const Grab& gb = grabs[i];
            if (gb.view != k) continue;
            ImVec2 p = V.S(gb.u, gb.v);
            bool act = (E.drag == 1 && E.grab.kind == gb.kind && E.grab.body == gb.body && E.grab.prof == gb.prof && E.grab.idx == gb.idx && E.grab.mirror == gb.mirror)
                       || i == hovGrab;
            ImU32 fill = act ? IM_COL32(255, 230, 80, 255) : IM_COL32(240, 240, 240, 255);
            float r = ui(4.5f);
            switch (gb.kind) {
                case G_MID:
                    dl->AddCircleFilled(p, ui(3), act ? IM_COL32(255, 230, 80, 255) : IM_COL32(200, 210, 220, 150), 8);
                    break;
                case G_WHEEL:
                    dl->AddCircleFilled(p, r, act ? fill : IM_COL32(180, 180, 170, 255), 12);
                    dl->AddCircle(p, r, IM_COL32(20, 20, 20, 255), 12);
                    break;
                case G_TRACK: {
                    ImVec2 q[4] = {ImVec2(p.x, p.y - r * 1.3f), ImVec2(p.x + r * 1.3f, p.y), ImVec2(p.x, p.y + r * 1.3f), ImVec2(p.x - r * 1.3f, p.y)};
                    dl->AddConvexPolyFilled(q, 4, act ? fill : IM_COL32(200, 200, 150, 255));
                    break;
                }
                case G_GUN:
                    dl->AddCircleFilled(p, r * 1.1f, act ? fill : IM_COL32(150, 200, 255, 255), 12);
                    dl->AddCircle(p, r * 1.1f, IM_COL32(20, 20, 20, 255), 12);
                    break;
                default:
                    dl->AddRectFilled(ImVec2(p.x - r, p.y - r), ImVec2(p.x + r, p.y + r), gb.mirror ? (act ? fill : IM_COL32(190, 190, 190, 255)) : fill);
                    dl->AddRect(ImVec2(p.x - r, p.y - r), ImVec2(p.x + r, p.y + r), IM_COL32(20, 20, 20, 255));
                    break;
            }
        }

        // ---- interaction
        if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (hovGrab >= 0) {
                Grab gb = grabs[hovGrab];
                if (gb.kind != G_MID) pushUndo(d); // a dot only adds a corner once it is dragged
                E.drag = 1; E.grab = gb; E.dragView = k;
            } else if (hovPart >= 0) {
                pushUndo(d);
                E.drag = 2; E.selPart = hovPart; E.selPlate = E.selB = -1; E.dragView = k;
                float b[6];
                partBox(d, d.bp.parts[hovPart], b);
                float u0, v0, u1, v1;
                partUV(V, b, u0, v0, u1, v1);
                E.grabU = mu - u0; E.grabV = mv - v0;
            } else if (hovEdge) {
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { // a corner right here
                    const Edge& e = *hovEdge;
                    ImVec2 A = V.S(e.u0, e.v0), B = V.S(e.u1, e.v1);
                    float dx = B.x - A.x, dy = B.y - A.y, l2 = std::max(1e-3f, dx * dx + dy * dy);
                    float t = std::clamp(((mp.x - A.x) * dx + (mp.y - A.y) * dy) / l2, 0.05f, 0.95f);
                    pushUndo(d);
                    insertCorner(d, e.body, e.prof, e.idx, t);
                    fixBody(bodyOf(d, e.body));
                    changed = true;
                } else {
                    E.selB = hovEdge->body; E.selP = hovEdge->prof; E.selI = hovEdge->idx;
                    E.selPart = -1; E.selPlate = -1;
                }
            } else if (hovShield) {
                E.selPlate = PL_TF; E.selPart = -1;
            } else if (hovTurret) {
                pushUndo(d);
                E.drag = 3; E.dragView = k; E.grabU = mu - d.bp.tx;
                clearSel();
            } else {
                clearSel();
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            int gi = -1;
            float best = ui(8);
            for (int i = 0; i < (int)grabs.size(); i++) {
                const Grab& gb = grabs[i];
                if (gb.view != k || (gb.kind != G_CORNER && gb.kind != G_WHEEL)) continue;
                ImVec2 p = V.S(gb.u, gb.v);
                float dd = std::max(std::fabs(p.x - mp.x), std::fabs(p.y - mp.y));
                if (dd < best) { best = dd; gi = i; }
            }
            if (gi >= 0 && grabs[gi].kind == G_CORNER) {
                Design before = d;
                if (deleteCorner(d, grabs[gi].body, grabs[gi].prof, grabs[gi].idx)) { pushUndo(before); changed = true; }
            } else if (gi >= 0) {
                if (d.roadWheels > 2) {
                    pushUndo(d);
                    materializeWheels(d, S);
                    d.wheelX.erase(d.wheelX.begin() + grabs[gi].idx);
                    d.roadWheels = (int)d.wheelX.size();
                    changed = true;
                } else refuse("At least 2 road wheels a side");
            } else {
                int pp = pickPart(d, V, mu, mv);
                if (pp >= 0) {
                    pushUndo(d);
                    d.bp.parts.erase(d.bp.parts.begin() + pp);
                    E.selPart = -1;
                    changed = true;
                }
            }
        }
        if (ImGui::IsItemActive() && E.dragView == k && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
            if (E.drag == 1) {
                if (E.grab.kind == G_MID && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) { // a new corner, then drag it
                    pushUndo(d);
                    E.grab.idx = insertCorner(d, E.grab.body, E.grab.prof, E.grab.idx, 0.5f);
                    E.grab.kind = G_CORNER;
                    changed = true;
                }
                if (E.grab.kind != G_MID && applyGrab(d, S, E.grab, mu, mv)) changed = true;
            } else if (E.drag == 2 && E.selPart >= 0 && E.selPart < (int)d.bp.parts.size()) {
                Part& p = d.bp.parts[E.selPart];
                float b[6];
                partBox(d, p, b);
                float u0 = snapTo(mu - E.grabU, 0.05f), v0 = snapTo(mv - E.grabV, 0.05f);
                if (k == VK_SIDE) { p.x = u0 + (b[1] - b[0]) * 0.5f; p.z = v0; }
                else if (k == VK_FRONT) { p.y = u0 + (b[3] - b[2]) * 0.5f; p.z = v0; }
                else { p.x = u0 + (b[1] - b[0]) * 0.5f; p.y = v0 + (b[3] - b[2]) * 0.5f; }
                if (d.kind == DK_ATGUN) p.z = 0;
                changed = true;
            } else if (E.drag == 3) {
                d.bp.tx = snapTo(std::clamp(mu - E.grabU, S.x0, S.x1), 0.05f);
                changed = true;
            }
        }
        if (ImGui::IsItemDeactivated() && E.dragView == k) {
            if (E.drag == 1 && E.grab.kind == G_MID) { // clicked, not dragged: pick that plate
                E.selB = E.grab.body; E.selP = E.grab.prof; E.selI = E.grab.idx;
                E.selPart = -1; E.selPlate = -1;
            }
            E.drag = 0; E.dragView = -1; E.grab = Grab{};
        }
        // drop a part from the palette
        if (dragPayload && hovered) {
            int t = *(const int*)payload->Data;
            Part tmp;
            tmp.type = t;
            float b[6];
            partBox(d, tmp, b);
            float su = (k == VK_FRONT ? b[3] - b[2] : b[1] - b[0]), sv = (k == VK_TOP ? b[3] - b[2] : b[5] - b[4]);
            ImVec2 g0 = V.S(mu - su * 0.5f, mv + sv * 0.5f), g1 = V.S(mu + su * 0.5f, mv - sv * 0.5f);
            dl->AddRectFilled(g0, g1, col32(PARTS[t].col, 0.45f), 3);
            dl->AddRect(g0, g1, IM_COL32(255, 255, 255, 200), 3);
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("IA_PART")) {
                int t = *(const int*)pl->Data;
                pushUndo(d);
                Part tmp;
                tmp.type = t;
                float b[6];
                partBox(d, tmp, b);
                float sz = b[5] - b[4];
                const float FREE = 1e9f;
                if (k == VK_SIDE) autoPlace(d, t, snapTo(mu, 0.05f), FREE, snapTo(mv - sz * 0.5f, 0.05f));
                else if (k == VK_FRONT) autoPlace(d, t, FREE, snapTo(mu, 0.05f), snapTo(mv - sz * 0.5f, 0.05f));
                else autoPlace(d, t, snapTo(mu, 0.05f), snapTo(mv, 0.05f), FREE);
                E.selPart = (int)d.bp.parts.size() - 1;
                E.selPlate = E.selB = -1;
                changed = true;
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopID();
        dl->PopClipRect();
        dl->AddRect(V.o, ImVec2(V.o.x + V.sz.x, V.o.y + V.sz.y), IM_COL32(80, 90, 100, 255));
    }
    // Delete key removes the selected part
    if (E.selPart >= 0 && E.selPart < (int)d.bp.parts.size() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        ImGui::IsKeyPressed(ImGuiKey_Delete) && !io.WantTextInput) {
        pushUndo(d);
        d.bp.parts.erase(d.bp.parts.begin() + E.selPart);
        E.selPart = -1;
        changed = true;
    }
    if (E.selPart >= (int)d.bp.parts.size()) E.selPart = -1;

    // 3D view (rendered with OpenGL after ImGui, see main.cpp)
    {
        ImVec2 o(base.x + vw + 6, base.y + vh + 6);
        dl->AddRectFilled(o, ImVec2(o.x + fw, o.y + vh), IM_COL32(52, 56, 48, 255));
        dl->AddRect(o, ImVec2(o.x + fw, o.y + vh), IM_COL32(80, 90, 100, 255));
        a.pvOn = true;
        a.pvX = o.x; a.pvY = o.y; a.pvW = fw; a.pvH = vh;
        a.pvDesign = d;
        a.pvSelPart = E.selPart;
        ImGui::SetCursorScreenPos(o);
        ImGui::InvisibleButton("3d", ImVec2(fw, vh));
        if (ImGui::IsItemActive()) a.pvSpin += io.MouseDelta.x * 0.01f;
        else if (!ImGui::IsItemHovered()) a.pvSpin += io.DeltaTime * 0.2f;
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) a.pvZoom = std::clamp(a.pvZoom * (io.MouseWheel > 0 ? 1.12f : 0.89f), 0.5f, 3.0f);
        dl->AddText(ImVec2(o.x + 6, o.y + 4), IM_COL32(170, 180, 160, 255), "3D  (drag to turn, wheel to zoom)");
    }
    // status line: ready / what is wrong on the left, what one costs on the right
    ImGui::SetCursorScreenPos(ImVec2(base.x, base.y + 2 * vh + 10));
    if (changed) s = computeStats(d, g.tech, g.faction);
    float right = ImGui::GetContentRegionMax().x;
    if (E.msgT > 0) ImGui::TextColored(ImVec4(1, 0.75f, 0.35f, 1), "%s", E.msg.c_str());
    else if (s.errors.empty()) {
        char full[128];
        snprintf(full, sizeof full, "Ready for production.  %.1f t, %.2f tiles/s, crew %d", s.weight, s.speed, s.crew);
        float roomL = right - costWidth(g, s) - ui(24) - ImGui::GetCursorPosX();
        ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "%s", ImGui::CalcTextSize(full).x <= roomL ? full : "Ready for production.");
    }
    else {
        ImGui::TextColored(ImVec4(1, 0.45f, 0.35f, 1), "X %s", s.errors[0].c_str());
        if (s.errors.size() > 1) {
            ImGui::SameLine();
            ImGui::TextDisabled("(+%d more)", (int)s.errors.size() - 1);
            if (ImGui::IsItemHovered()) {
                std::string all;
                for (auto& e : s.errors) all += e + "\n";
                ImGui::SetTooltip("%s", all.c_str());
            }
        }
    }
    costLine(g, s, right);
    ImGui::EndChild();
    ImGui::SameLine();

    // ---------------- right: properties
    ImGui::BeginChild("right", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (ImGui::BeginTabBar("dtabs")) {
        if (ImGui::BeginTabItem("Selected")) { selectionPanel(a, d, S, s); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem(d.kind == DK_ATGUN ? "Gun" : "Vehicle")) { vehiclePanel(a, d, S); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Stats")) { statsPanel(a, d, s); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Armour")) { armourPanel(a, d, S, s); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    if (!s.errors.empty()) {
        ImGui::Separator();
        for (auto& e : s.errors) { ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4f, 0.3f, 1)); ImGui::TextWrapped("X %s", e.c_str()); ImGui::PopStyleColor(); }
    }
    ImGui::EndChild();
    ImGui::End();
    g_designerMsg = E.msgT > 0 ? E.msg : std::string();
    g_designerSel[0] = E.selB; g_designerSel[1] = E.selP; g_designerSel[2] = E.selI;
}
