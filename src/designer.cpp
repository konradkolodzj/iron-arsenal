// Design Bureau: a small CAD editor for tanks, half-tracks and AT guns.
// Three orthographic views (side, front, top) plus a 3D view. Drag the square handles to reshape the hull and
// turret (plate slopes, lengths, heights), click a plate to set its thickness, drag seats and modules from the
// palette into the hull and move them around.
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
    ImVec2 P(float x, float y, float z) const {
        float u, v;
        uv(x, y, z, u, v);
        return S(u, v);
    }
};

enum HandleId {
    H_NONE = -1,
    H_NOSE, H_ROOF_F, H_BELLY_F, H_ROOF_R, H_BELLY_R, H_SIDE_TOP, H_SIDE_FENDER,
    H_T_FT, H_T_FB, H_T_RB, H_T_RT, H_T_ST, H_T_SB, H_MOUNT,
    H_SH_TOP, H_SH_W
};
struct Handle { int id; int view; float u, v; const char* tip; };

struct EdState {
    int design = -1;
    int selPlate = -1, selPart = -1;
    int drag = 0;        // 1 handle, 2 part, 3 turret / mount, 4 orbit
    int handle = H_NONE;
    int dragView = -1;
    float grabU = 0, grabV = 0;
    bool snap = true;
    std::vector<Design> undo;
};
EdState E;

const char* DEG = "\xc2\xb0";

float deg(float r) { return r * 180.0f / PI_F; }
float snapTo(float v, float step) { return E.snap ? std::round(v / step) * step : v; }

void pushUndo(const Design& d) {
    E.undo.push_back(d);
    if (E.undo.size() > 60) E.undo.erase(E.undo.begin());
}

ImU32 col32(Color c, float a = 1) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, c.a * a)); }
// thin plates red, thick green
ImU32 plateCol(float t, float a = 1) {
    float k = std::clamp(t / 100.0f, 0.0f, 1.0f);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(k < 0.5f ? 1.0f : 1.0f - (k - 0.5f) * 1.3f, k < 0.5f ? 0.35f + k * 1.2f : 0.95f, 0.3f, a));
}

float segDist(ImVec2 p, ImVec2 a, ImVec2 b) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0f, 1.0f) : 0.0f;
    float qx = a.x + dx * t - p.x, qy = a.y + dy * t - p.y;
    return std::sqrt(qx * qx + qy * qy);
}

// plate edges as seen in a view (for drawing and picking)
struct Edge { int plate; float u0, v0, u1, v1; bool label; };

void hullEdges(const Design& d, const HullShape& S, int view, std::vector<Edge>& out) {
    out.clear();
    if (d.kind == DK_ATGUN) {
        float x0 = 0.4f, z0 = 0.16f, lean = d.shieldH * std::tan(d.shieldA * PI_F / 180);
        if (view == VK_SIDE) out.push_back({PL_TF, x0, z0, x0 - lean, z0 + d.shieldH, true});
        if (view == VK_TOP) out.push_back({PL_TF, x0, -d.shieldW * 0.5f, x0, d.shieldW * 0.5f, true});
        if (view == VK_FRONT) {
            float w = d.shieldW * 0.5f;
            out.push_back({PL_TF, -w, z0, w, z0, false});
            out.push_back({PL_TF, w, z0, w * 0.95f, z0 + d.shieldH, false});
            out.push_back({PL_TF, w * 0.95f, z0 + d.shieldH, -w * 0.95f, z0 + d.shieldH, false});
            out.push_back({PL_TF, -w * 0.95f, z0 + d.shieldH, -w, z0, false});
        }
        return;
    }
    if (view == VK_SIDE) {
        out.push_back({PL_LFP, S.xBF, S.zB, S.xN, S.zF, true});
        out.push_back({PL_UFP, S.xN, S.zF, S.xRF, S.zR, true});
        out.push_back({PL_ROOF, S.xRF, S.zR, S.xRR, S.zR, false});
        out.push_back({PL_REAR, S.xRR, S.zR, S.xT, S.zF, true});
        out.push_back({PL_REAR_L, S.xT, S.zF, S.xBR, S.zB, true});
        out.push_back({PL_FLOOR, S.xBR, S.zB, S.xBF, S.zB, false});
        if (S.turret) {
            float fT = S.tx1 - S.tH * S.tanTF, rT = S.tx0 + S.tH * S.tanTR;
            out.push_back({PL_TF, S.tx1, S.zR, fT, S.tz1, true});
            out.push_back({PL_TROOF, fT, S.tz1, rT, S.tz1, false});
            out.push_back({PL_TR, rT, S.tz1, S.tx0, S.zR, true});
        }
    } else if (view == VK_FRONT) {
        float hw = S.W * 0.5f, hr = S.wRoof * 0.5f, hl = S.W * 0.5f - S.trackW;
        for (int s = -1; s <= 1; s += 2) {
            out.push_back({PL_SIDE, s * hw, S.zF, s * hr, S.zR, s > 0});
            out.push_back({PL_SIDE_L, s * hl, S.zB, s * hl, S.zF, s > 0});
            out.push_back({PL_FLOOR, s * hl, S.zF, s * hw, S.zF, false});
        }
        out.push_back({PL_ROOF, -hr, S.zR, hr, S.zR, false});
        out.push_back({PL_FLOOR, -hl, S.zB, hl, S.zB, false});
        if (S.turret) {
            float tt = std::max(0.05f, S.tw - S.tH * S.tanTS);
            for (int s = -1; s <= 1; s += 2) out.push_back({PL_TS, s * S.tw, S.zR, s * tt, S.tz1, s > 0});
            out.push_back({PL_TROOF, -tt, S.tz1, tt, S.tz1, false});
        }
    }
}

void handles(const Design& d, const HullShape& S, std::vector<Handle>& out) {
    out.clear();
    if (d.kind == DK_ATGUN) {
        float x0 = 0.4f, z0 = 0.16f, lean = d.shieldH * std::tan(d.shieldA * PI_F / 180);
        out.push_back({H_SH_TOP, VK_SIDE, x0 - lean, z0 + d.shieldH, "Shield top: drag sideways to lean it back, up/down for height"});
        out.push_back({H_SH_W, VK_TOP, x0, d.shieldW * 0.5f, "Shield edge: drag for width"});
        return;
    }
    out.push_back({H_NOSE, VK_SIDE, S.xN, S.zF, "Nose: drag sideways for hull length, up/down for the lower hull height"});
    out.push_back({H_ROOF_F, VK_SIDE, S.xRF, S.zR, "Top of the glacis: drag sideways to slope the upper front plate, up/down for hull height"});
    out.push_back({H_BELLY_F, VK_SIDE, S.xBF, S.zB, "Bottom of the lower front plate: drag to slope it"});
    out.push_back({H_ROOF_R, VK_SIDE, S.xRR, S.zR, "Top of the rear plate: drag to slope it"});
    out.push_back({H_BELLY_R, VK_SIDE, S.xBR, S.zB, "Bottom of the lower rear plate: drag to slope it"});
    out.push_back({H_SIDE_TOP, VK_FRONT, S.wRoof * 0.5f, S.zR, "Top of the side plate: drag inwards to slope the sides"});
    out.push_back({H_SIDE_FENDER, VK_FRONT, S.W * 0.5f, S.zF, "Hull side: drag for width"});
    if (S.turret) {
        float fT = S.tx1 - S.tH * S.tanTF, rT = S.tx0 + S.tH * S.tanTR, tt = std::max(0.05f, S.tw - S.tH * S.tanTS);
        out.push_back({H_T_FT, VK_SIDE, fT, S.tz1, "Turret front top: drag sideways to slope the front, up/down for turret height"});
        out.push_back({H_T_FB, VK_SIDE, S.tx1, S.zR, "Turret front: drag for turret length"});
        out.push_back({H_T_RB, VK_SIDE, S.tx0, S.zR, "Turret rear: drag for turret length"});
        out.push_back({H_T_RT, VK_SIDE, rT, S.tz1, "Turret rear top: drag to slope the rear"});
        out.push_back({H_T_ST, VK_FRONT, tt, S.tz1, "Turret side top: drag to slope the sides"});
        out.push_back({H_T_SB, VK_FRONT, S.tw, S.zR, "Turret side: drag for turret width"});
    } else if (d.bp.openTop) {
        out.push_back({H_MOUNT, VK_TOP, d.bp.tx, 0, "Gun mount: drag along the hull"});
    }
}

void applyHandle(Design& d, const HullShape& S, int h, float u, float v) {
    Blueprint& b = d.bp;
    float lin = 0.05f;
    switch (h) {
        case H_NOSE:
            b.len = snapTo(std::clamp(2 * u, 3.0f, 8.5f), 0.1f);
            b.lowH = snapTo(std::clamp(v - BP_CLEAR, 0.35f, 1.4f), lin);
            break;
        case H_ROOF_F:
            b.upH = snapTo(std::clamp(v - S.zF, 0.25f, 1.5f), lin);
            b.aUFP = snapTo(std::clamp(deg(std::atan2(S.xN - u, b.upH)), 0.0f, 75.0f), 1);
            break;
        case H_BELLY_F: b.aLFP = snapTo(std::clamp(deg(std::atan2(S.xN - u, b.lowH)), 0.0f, 75.0f), 1); break;
        case H_ROOF_R:
            b.upH = snapTo(std::clamp(v - S.zF, 0.25f, 1.5f), lin);
            b.aRear = snapTo(std::clamp(deg(std::atan2(u - S.xT, b.upH)), 0.0f, 75.0f), 1);
            break;
        case H_BELLY_R: b.aRearL = snapTo(std::clamp(deg(std::atan2(u - S.xT, b.lowH)), 0.0f, 75.0f), 1); break;
        case H_SIDE_TOP: b.aSide = snapTo(std::clamp(deg(std::atan2(S.W * 0.5f - std::fabs(u), b.upH)), 0.0f, 55.0f), 1); break;
        case H_SIDE_FENDER:
            b.wid = snapTo(std::clamp(2 * std::fabs(u) - 2 * S.trackW, 1.0f, 3.2f), lin);
            break;
        case H_T_FT:
            b.tH = snapTo(std::clamp(v - S.zR, 0.35f, 1.3f), lin);
            b.aTF = snapTo(std::clamp(deg(std::atan2(S.tx1 - u, b.tH)), 0.0f, 60.0f), 1);
            break;
        case H_T_RT:
            b.tH = snapTo(std::clamp(v - S.zR, 0.35f, 1.3f), lin);
            b.aTR = snapTo(std::clamp(deg(std::atan2(u - S.tx0, b.tH)), 0.0f, 50.0f), 1);
            break;
        case H_T_FB: {
            float l = snapTo(std::clamp(u - S.tx0, 0.8f, 3.6f), lin);
            b.tLen = l; b.tx = S.tx0 + l * 0.5f;
            break;
        }
        case H_T_RB: {
            float l = snapTo(std::clamp(S.tx1 - u, 0.8f, 3.6f), lin);
            b.tLen = l; b.tx = S.tx1 - l * 0.5f;
            break;
        }
        case H_T_ST: b.aTS = snapTo(std::clamp(deg(std::atan2(S.tw - std::fabs(u), b.tH)), 0.0f, 50.0f), 1); break;
        case H_T_SB: b.tWid = snapTo(std::clamp(2 * std::fabs(u), 0.8f, 3.4f), lin); break;
        case H_MOUNT: b.tx = snapTo(std::clamp(u, S.xRR, S.xRF), lin); break;
        case H_SH_TOP:
            d.shieldH = snapTo(std::clamp(v - 0.16f, 0.4f, 1.8f), lin);
            d.shieldA = snapTo(std::clamp(deg(std::atan2(0.4f - u, d.shieldH)), 0.0f, 45.0f), 1);
            break;
        case H_SH_W: d.shieldW = snapTo(std::clamp(2 * std::fabs(v), 0.6f, 3.0f), lin); break;
        default: break;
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
    if (V.kind == VK_SIDE) return u >= S.tx0 && u <= S.tx1 && v >= S.zR && v <= S.tz1;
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
    static const char* names[3] = {"SIDE", "FRONT", "TOP"};
    dl->AddText(ImVec2(V.o.x + 6, V.o.y + 4), IM_COL32(150, 170, 190, 255), names[V.kind]);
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
                dl->AddRectFilled(V.S(-wr, s * 0.95f), V.S(wr, s * 0.8f), gear);
                if (d.splitTrail) dl->AddLine(V.S(-0.1f, s * 0.15f), V.S(-2.6f, s * 1.1f), gearL, std::max(2.0f, 0.1f * V.s));
            }
            if (!d.splitTrail) dl->AddLine(V.S(-0.1f, 0), V.S(-2.6f, 0), gearL, std::max(2.0f, 0.14f * V.s));
            dl->AddLine(V.S(0, -0.85f), V.S(0, 0.85f), gearL, 3);
        } else {
            for (int s = -1; s <= 1; s += 2) dl->AddRectFilled(V.S(s * 0.8f, 0), V.S(s * 0.95f, 2 * wr), gear);
        }
    } else if (d.kind == DK_HALFTRACK) {
        if (V.kind == VK_SIDE) {
            dl->AddRectFilled(V.S(-d.bp.len * 0.5f, 0), V.S(d.bp.len * 0.1f, S.zF * 0.9f), gear, 0.2f * V.s);
            dl->AddCircleFilled(V.S(S.xN - 0.75f, 0.42f), 0.42f * V.s, gear, 18);
        } else if (V.kind == VK_TOP) {
            for (int s = -1; s <= 1; s += 2) {
                dl->AddRectFilled(V.S(-d.bp.len * 0.5f, s * S.W * 0.5f), V.S(d.bp.len * 0.1f, s * (S.W * 0.5f - S.trackW)), gear);
                dl->AddRectFilled(V.S(S.xN - 1.15f, s * S.W * 0.5f), V.S(S.xN - 0.35f, s * (S.W * 0.5f - 0.2f)), gear);
            }
        } else {
            for (int s = -1; s <= 1; s += 2) dl->AddRectFilled(V.S(s * S.W * 0.5f, 0), V.S(s * (S.W * 0.5f - S.trackW), S.zF * 0.9f), gear);
        }
    } else {
        if (V.kind == VK_SIDE) {
            dl->AddRectFilled(V.S(S.xT, 0), V.S(S.xN, S.zF), gear, 0.35f * V.s);
            int n = std::max(3, d.roadWheels);
            float r = d.susp == SU_CHRISTIE ? S.zF * 0.36f : (d.susp == SU_TORSION ? S.zF * 0.3f : S.zF * 0.2f);
            for (int i = 0; i < n; i++) {
                float x = S.xT + 0.55f + (S.xN - S.xT - 1.1f) * i / (n - 1);
                dl->AddCircle(V.S(x, r + 0.05f), r * V.s, gearL, 14, 1.5f);
            }
        } else if (V.kind == VK_TOP) {
            for (int s = -1; s <= 1; s += 2)
                dl->AddRectFilled(V.S(S.xT, s * S.W * 0.5f), V.S(S.xN, s * (S.W * 0.5f - S.trackW)), gear);
        } else {
            for (int s = -1; s <= 1; s += 2) dl->AddRectFilled(V.S(s * S.W * 0.5f, 0), V.S(s * (S.W * 0.5f - S.trackW), S.zF), gear);
        }
    }
    // the gun: breech (inside) and barrel
    float br[6];
    if (breechBox(d, br)) {
        float u0, v0, u1, v1;
        partUV(V, br, u0, v0, u1, v1);
        dl->AddRectFilled(V.S(u0, v1), V.S(u1, v0), IM_COL32(90, 92, 98, 200));
        dl->AddRect(V.S(u0, v1), V.S(u1, v0), IM_COL32(170, 172, 180, 255), 0, 0, 1.5f);
        float L = gunLength(d.gun) * M_PER_TILE, r = 0.04f + 0.012f * d.gun;
        float gz = (br[4] + br[5]) * 0.5f;
        if (V.kind == VK_SIDE) dl->AddRectFilled(V.S(br[1], gz + r), V.S(br[1] + L, gz - r), IM_COL32(120, 122, 128, 255));
        else if (V.kind == VK_TOP) dl->AddRectFilled(V.S(br[1], r), V.S(br[1] + L, -r), IM_COL32(120, 122, 128, 255));
        else dl->AddCircleFilled(V.S(0, gz), r * 1.6f * V.s, IM_COL32(20, 20, 20, 255), 12);
    }
    if (d.kind != DK_ATGUN && S.turret && V.kind == VK_TOP) {
        dl->AddCircle(V.S(S.tx, 0), S.ring * 0.5f * V.s, IM_COL32(200, 200, 120, 160), 40, 1.0f);
    }
}

// the hull / turret outline in the top view (no plates are picked there)
void drawTopOutline(ImDrawList* dl, const Design& d, const HullShape& S, const View& V) {
    if (d.kind == DK_ATGUN) return;
    ImU32 c = IM_COL32(150, 160, 170, 255);
    dl->AddRect(V.S(S.xT, S.W * 0.5f), V.S(S.xN, -S.W * 0.5f), c, 0, 0, 1.5f);
    dl->AddRectFilled(V.S(S.xRR, S.wRoof * 0.5f), V.S(S.xRF, -S.wRoof * 0.5f), IM_COL32(70, 80, 70, 120));
    dl->AddRect(V.S(S.xRR, S.wRoof * 0.5f), V.S(S.xRF, -S.wRoof * 0.5f), IM_COL32(130, 140, 130, 255));
    for (int s = -1; s <= 1; s += 2) {
        dl->AddLine(V.S(S.xN, s * S.W * 0.5f), V.S(S.xRF, s * S.wRoof * 0.5f), IM_COL32(110, 120, 110, 255));
        dl->AddLine(V.S(S.xT, s * S.W * 0.5f), V.S(S.xRR, s * S.wRoof * 0.5f), IM_COL32(110, 120, 110, 255));
    }
    if (S.turret) {
        float fT = S.tx1 - S.tH * S.tanTF, rT = S.tx0 + S.tH * S.tanTR, tt = std::max(0.05f, S.tw - S.tH * S.tanTS);
        ImU32 tc = plateCol(d.bp.thick[PL_TS], 0.9f);
        if (S.cast) {
            ImVec2 pts[32], top[32];
            for (int i = 0; i < 32; i++) {
                float t = i * 2 * PI_F / 32, cc = std::cos(t), ss = std::sin(t);
                float pc = std::pow(std::fabs(cc), 0.55f) * (cc < 0 ? -1 : 1), ps = std::pow(std::fabs(ss), 0.55f) * (ss < 0 ? -1 : 1);
                pts[i] = V.S(S.tx + pc * (S.tx1 - S.tx), ps * S.tw);
                top[i] = V.S((fT + rT) * 0.5f + pc * (cc > 0 ? fT - (fT + rT) * 0.5f : (fT + rT) * 0.5f - rT), ps * tt);
            }
            dl->AddPolyline(pts, 32, tc, ImDrawFlags_Closed, 2);
            dl->AddPolyline(top, 32, IM_COL32(150, 150, 140, 200), ImDrawFlags_Closed, 1);
        } else {
            dl->AddRect(V.S(S.tx0, S.tw), V.S(S.tx1, -S.tw), tc, 0, 0, 2);
            dl->AddRect(V.S(rT, tt), V.S(fT, -tt), IM_COL32(150, 150, 140, 200));
        }
    }
}

std::string plateLabel(const Design& d, int pl) {
    char buf[48];
    float t = d.kind == DK_ATGUN ? (float)d.shield : d.bp.thick[pl];
    float a = plateSlope(d, pl);
    if (a >= 89) snprintf(buf, sizeof buf, "%d", (int)t);
    else snprintf(buf, sizeof buf, "%d/%d%s", (int)t, (int)std::lround(a), DEG);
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

// ---------------------------------------------------------------- panels
void selectionPanel(App& a, Design& d, const DesignStats& s) {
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
    if (E.selPlate >= 0 && plateExists(d, E.selPlate)) {
        int pl = E.selPlate;
        ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "%s", plateName(pl, d.kind));
        int t = d.kind == DK_ATGUN ? d.shield : (int)std::lround(d.bp.thick[pl]);
        int maxT = d.kind == DK_ATGUN ? 20 : ((pl == PL_ROOF || pl == PL_FLOOR || pl == PL_TROOF) ? 50 : (pl >= PL_TF ? 200 : 160));
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##thick", &t, d.kind == DK_ATGUN ? 0 : 3, maxT, "%d mm thick")) {
            if (d.kind == DK_ATGUN) d.shield = t; else d.bp.thick[pl] = (float)t;
        }
        if (ImGui::IsItemActivated()) pushUndo(d);
        float a0 = plateSlope(d, pl);
        bool adjustable = a0 < 89 && pl != PL_SIDE_L;
        if (adjustable) {
            int ang = (int)std::lround(a0);
            int maxA = d.kind == DK_ATGUN ? 45 : (pl == PL_SIDE ? 55 : (pl >= PL_TF ? 60 : 75));
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderInt("##slope", &ang, 0, maxA, "slope %d\xc2\xb0 from vertical")) setPlateSlope(d, pl, (float)ang);
            if (ImGui::IsItemActivated()) pushUndo(d);
        } else ImGui::TextDisabled(pl == PL_SIDE_L ? "Vertical (behind the running gear)" : "Lies flat: only hit from above");
        Plate P{(float)t, a0 >= 89 ? 0.0f : a0};
        if (pl >= PL_TF && d.bp.turret == TB_CAST && d.kind != DK_ATGUN) P.t *= 0.92f;
        float area = plateArea(d, pl);
        if (a0 < 89) ImGui::Text("Line of sight: %d mm", (int)losThickness(P));
        ImGui::Text("Area %.2f m%s, %.2f t of steel", area, "\xc2\xb2", area * t * 0.00785f);
        if (pl >= PL_TF && d.bp.turret == TB_CAST && d.kind != DK_ATGUN) ImGui::TextDisabled("Cast steel counts as 92%% of rolled plate");
        if (a0 < 89) {
            ImGui::Spacing();
            gunTable(g, P, "plateguns");
            ImGui::TextWrapped("Sloping a plate makes shells travel through more steel and can make them bounce: "
                               "30 mm at 60%s stops what 50 mm upright would not.", DEG);
        }
        return;
    }
    ImGui::TextWrapped("Click a plate (coloured edge) to set its thickness and slope, or a part to move it.");
    ImGui::Spacing();
    ImGui::Bullet(); ImGui::TextWrapped("Drag the square handles to reshape the hull and turret.");
    ImGui::Bullet(); ImGui::TextWrapped("Drag seats and modules from the palette into a view.");
    ImGui::Bullet(); ImGui::TextWrapped("Right-click a part to remove it. Ctrl+Z undoes.");
    ImGui::Bullet(); ImGui::TextWrapped("Red outline = the part does not fit there.");
    ImGui::Spacing();
    ImGui::TextWrapped("Where things sit matters in battle: a shell that gets through flies on through the vehicle and kills "
                       "the crew, wrecks the engine or sets off the ammunition it meets.");
    (void)s;
}

void vehiclePanel(App& a, Design& d) {
    Game& g = a.g;
    ImGui::PushItemWidth(-120);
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
                if (ImGui::Selectable(l.c_str(), b.turret == i, lk ? ImGuiSelectableFlags_Disabled : 0)) { pushUndo(d); b.turret = i; }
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
        ImGui::SliderInt("Road wheels", &d.roadWheels, 3, 9, "%d per side"); undoOnEdit();
    }
    ImGui::SeparatorText("Dimensions (or drag the handles)");
    ImGui::SliderFloat("Hull length", &b.len, 3.0f, 8.5f, "%.2f m"); undoOnEdit();
    ImGui::SliderFloat("Hull width", &b.wid, 1.0f, 3.2f, "%.2f m"); undoOnEdit();
    ImGui::SliderFloat("Lower hull", &b.lowH, 0.35f, 1.4f, "%.2f m"); undoOnEdit();
    ImGui::SliderFloat("Upper hull", &b.upH, 0.25f, 1.5f, "%.2f m"); undoOnEdit();
    if (b.turret != TB_NONE && d.kind == DK_TANK) {
        ImGui::SliderFloat("Turret position", &b.tx, -b.len * 0.5f, b.len * 0.5f, "%.2f m"); undoOnEdit();
        ImGui::SliderFloat("Turret length", &b.tLen, 0.8f, 3.6f, "%.2f m"); undoOnEdit();
        ImGui::SliderFloat("Turret width", &b.tWid, 0.8f, 3.4f, "%.2f m"); undoOnEdit();
        ImGui::SliderFloat("Turret height", &b.tH, 0.35f, 1.3f, "%.2f m"); undoOnEdit();
    } else if (b.openTop) {
        ImGui::SliderFloat("Gun mount", &b.tx, -b.len * 0.5f, b.len * 0.5f, "%.2f m"); undoOnEdit();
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
                E.selPart = E.selPlate = -1;
            }
        if (d.kind == DK_HALFTRACK && ImGui::Selectable("Armoured half-track")) {
            pushUndo(d);
            std::string keep = d.name;
            d = presetDesign(2, g.faction);
            d.name = keep;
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
        ImGui::Text("Suspension load %d%%", (int)(s.suspLoad * 100));
    }
    ImGui::Text("Hit points %d   Target size %.2f", (int)s.hp, s.size);
    ImGui::Text("Crew %d%s", s.crew, s.passengers ? "" : "");
    if (s.passengers) { ImGui::SameLine(); ImGui::Text("+ %d passengers", s.passengers); }
    if (d.gun > 0) {
        const Weapon& W = WEAPONS[gunWeapon(d.gun)];
        ImGui::Text("Gun: pen %d mm, dmg %d, HE %d", (int)W.pen, (int)W.dmgHard, (int)W.dmgSoft);
        ImGui::Text("Reload %.1f s, range %d tiles", W.reload * s.reloadK, (int)W.range);
    }
    if (d.kind == DK_ATGUN) ImGui::Text("Crew behind the shield: %d%%", (int)(s.cover * 100));
    else ImGui::Text("%s", s.casemate ? "Fixed gun: the hull turns to aim" : "Traversing mount");
    if (!s.casemate && d.kind != DK_ATGUN) ImGui::Text("Turret traverse %.0f deg/s", s.traverse * 180 / PI_F);
    ImGui::Text("Assembly %ds + %d %s", (int)s.buildTime, s.moneyCost, currencyName(g.faction));
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Bill of materials");
    for (int i = 1; i < I_COUNT; i++)
        if (s.bom[i] > 0) itemLine(g, i, s.bom[i]);
    ImGui::Spacing();
    for (auto& n : s.notes) ImGui::TextColored(ImVec4(1, 0.8f, 0.4f, 1), "! %s", n.c_str());
}

void armourPanel(App& a, Design& d, const DesignStats& s) {
    Game& g = a.g;
    if (d.kind == DK_ATGUN) {
        ImGui::Text("Shield %d mm at %d%s", d.shield, (int)d.shieldA, DEG);
        gunTable(g, s.arm.hf, "shield");
        return;
    }
    if (ImGui::BeginTable("plates", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Plate");
        ImGui::TableSetupColumn("mm");
        ImGui::TableSetupColumn("slope");
        ImGui::TableSetupColumn("LOS");
        ImGui::TableHeadersRow();
        for (int pl = 0; pl < PL_COUNT; pl++) {
            if (!plateExists(d, pl)) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(plateName(pl), E.selPlate == pl, ImGuiSelectableFlags_SpanAllColumns)) { E.selPlate = pl; E.selPart = -1; }
            ImGui::TableNextColumn();
            ImGui::Text("%d", (int)d.bp.thick[pl]);
            ImGui::TableNextColumn();
            float sl = plateSlope(d, pl);
            if (sl >= 89) ImGui::TextDisabled("flat");
            else ImGui::Text("%d%s", (int)std::lround(sl), DEG);
            ImGui::TableNextColumn();
            if (sl < 89) ImGui::Text("%d", (int)losThickness(Plate{d.bp.thick[pl], sl}));
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Upper front plate vs enemy guns");
    gunTable(g, s.arm.hf, "ufp");
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Upper side plates vs enemy guns");
    gunTable(g, s.arm.hs, "side");
    if (s.arm.turret) {
        ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Turret front vs enemy guns");
        gunTable(g, s.arm.tf, "tf");
    }
}

} // namespace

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
        char lbl[64];
        snprintf(lbl, sizeof lbl, "%s%s", partName(t, d.kind), count ? "" : "");
        if (ImGui::Button(lbl, ImVec2(-ui(28), 0))) {
            pushUndo(d);
            autoPlace(d, t);
            E.selPart = (int)d.bp.parts.size() - 1;
            E.selPlate = -1;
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
    float rightW = ui(350);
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
        ImGui::SameLine();
        if (d.kind != DK_ATGUN) { ImGui::Checkbox("X-ray 3D", &a.pvXray); ImGui::SameLine(); }
        ImGui::BeginDisabled(E.undo.empty());
        bool doUndo = ImGui::Button("Undo");
        ImGui::EndDisabled();
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z) && !io.WantTextInput)
            doUndo = true;
        if (doUndo && !E.undo.empty()) {
            d = E.undo.back();
            E.undo.pop_back();
            E.selPart = -1;
            S = hullShape(d);
            s = computeStats(d, g.tech, g.faction);
        }
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float statusH = ui(44);
    float vw = std::floor((avail.x - 6) * 0.5f), vh = std::floor((avail.y - statusH - 6) * 0.5f);
    ImVec2 base = ImGui::GetCursorScreenPos();
    View views[3];
    views[VK_SIDE].kind = VK_SIDE; views[VK_SIDE].o = base;
    views[VK_FRONT].kind = VK_FRONT; views[VK_FRONT].o = ImVec2(base.x + vw + 6, base.y);
    views[VK_TOP].kind = VK_TOP; views[VK_TOP].o = ImVec2(base.x, base.y + vh + 6);
    // one scale for all three views (fits the larger of the vehicle or a standard frame, so it is stable while editing)
    // the frame only changes while nothing is being dragged, so the view does not slide under the mouse
    static float frameL = 0, frameH = 0, frameW = 0;
    static int frameFor = -1;
    float cu = 0;
    if (d.kind == DK_ATGUN) { frameL = 4.6f; frameH = 2.4f; frameW = 3.2f; cu = -0.7f; }
    else if (E.drag == 0 || frameFor != a.designSel || frameL == 0) {
        frameL = std::max(5.4f, d.bp.len + 1.3f + (d.gun > 0 ? 0.6f : 0.0f));
        frameH = std::max(2.6f, (S.turret ? S.tz1 : S.zR) + 0.7f);
        frameW = std::max(3.0f, S.W + 0.7f);
    }
    frameFor = a.designSel;
    float sc = std::min({vw / frameL, vh / frameH, vw / frameW, vh / frameW});
    for (int k = 0; k < 3; k++) {
        views[k].sz = ImVec2(vw, vh);
        views[k].s = sc;
    }
    views[VK_SIDE].cu = cu; views[VK_SIDE].cv = frameH * 0.42f;
    views[VK_FRONT].cu = 0; views[VK_FRONT].cv = frameH * 0.42f;
    views[VK_TOP].cu = cu; views[VK_TOP].cv = 0;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::vector<Handle> hs;
    handles(d, S, hs);
    std::vector<int> bad = s.badParts;
    const ImGuiPayload* payload = ImGui::GetDragDropPayload();
    bool dragPayload = payload && payload->IsDataType("IA_PART");
    bool changed = false;

    for (int k = 0; k < 3; k++) {
        View& V = views[k];
        dl->PushClipRect(V.o, ImVec2(V.o.x + V.sz.x, V.o.y + V.sz.y), true);
        drawGrid(dl, V);
        drawContext(dl, d, S, V);
        if (k == VK_TOP) drawTopOutline(dl, d, S, V);
        // hull silhouette fill
        std::vector<Edge> edges;
        hullEdges(d, S, k, edges);
        if (d.kind != DK_ATGUN && k == VK_SIDE) {
            ImVec2 poly[6] = {V.S(S.xBR, S.zB), V.S(S.xBF, S.zB), V.S(S.xN, S.zF), V.S(S.xRF, S.zR), V.S(S.xRR, S.zR), V.S(S.xT, S.zF)};
            dl->AddConvexPolyFilled(poly, 6, IM_COL32(64, 74, 60, 150));
            if (S.turret) {
                ImVec2 tp[4] = {V.S(S.tx0, S.zR), V.S(S.tx1, S.zR), V.S(S.tx1 - S.tH * S.tanTF, S.tz1), V.S(S.tx0 + S.tH * S.tanTR, S.tz1)};
                dl->AddConvexPolyFilled(tp, 4, IM_COL32(70, 80, 64, 150));
            }
        } else if (d.kind != DK_ATGUN && k == VK_FRONT) {
            float hw = S.W * 0.5f, hr = S.wRoof * 0.5f, hl = S.W * 0.5f - S.trackW;
            dl->AddRectFilled(V.S(-hl, S.zF), V.S(hl, S.zB), IM_COL32(64, 74, 60, 150));
            ImVec2 up[4] = {V.S(-hw, S.zF), V.S(hw, S.zF), V.S(hr, S.zR), V.S(-hr, S.zR)};
            dl->AddConvexPolyFilled(up, 4, IM_COL32(64, 74, 60, 150));
            if (S.turret) {
                float tt = std::max(0.05f, S.tw - S.tH * S.tanTS);
                ImVec2 tp[4] = {V.S(-S.tw, S.zR), V.S(S.tw, S.zR), V.S(tt, S.tz1), V.S(-tt, S.tz1)};
                dl->AddConvexPolyFilled(tp, 4, IM_COL32(70, 80, 64, 150));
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
        for (auto& e : edges) {
            if (!plateExists(d, e.plate) && !(d.kind == DK_ATGUN)) {
                dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), IM_COL32(120, 120, 120, 160), 1); // open roof
                continue;
            }
            float t = d.kind == DK_ATGUN ? (float)d.shield : d.bp.thick[e.plate];
            float w = std::clamp(1.5f + t / 18.0f, 1.5f, 8.0f);
            bool sel = E.selPlate == e.plate;
            if (sel) dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), IM_COL32(255, 255, 255, 255), w + 4);
            dl->AddLine(V.S(e.u0, e.v0), V.S(e.u1, e.v1), plateCol(t), w);
            if (e.label && V.s > 30) {
                std::string l = plateLabel(d, e.plate);
                ImVec2 m((V.S(e.u0, e.v0).x + V.S(e.u1, e.v1).x) * 0.5f, (V.S(e.u0, e.v0).y + V.S(e.u1, e.v1).y) * 0.5f);
                // push the label outwards, away from the hull centre
                ImVec2 c0 = V.S(k == VK_FRONT ? 0 : 0, k == VK_TOP ? 0 : (S.zB + S.zR) * 0.5f);
                float dx = m.x - c0.x, dy = m.y - c0.y, dd = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
                ImVec2 ts = ImGui::CalcTextSize(l.c_str());
                ImVec2 at(m.x + dx / dd * 16 - ts.x * 0.5f, m.y + dy / dd * 12 - ts.y * 0.5f);
                dl->AddRectFilled(ImVec2(at.x - 2, at.y - 1), ImVec2(at.x + ts.x + 2, at.y + ts.y + 1), IM_COL32(20, 24, 28, 200), 3);
                dl->AddText(at, IM_COL32(235, 235, 220, 255), l.c_str());
            }
        }
        // handles
        for (auto& h : hs) {
            if (h.view != k) continue;
            ImVec2 p = V.S(h.u, h.v);
            bool act = E.drag == 1 && E.handle == h.id;
            dl->AddRectFilled(ImVec2(p.x - ui(4.5f), p.y - ui(4.5f)), ImVec2(p.x + ui(4.5f), p.y + ui(4.5f)), act ? IM_COL32(255, 230, 80, 255) : IM_COL32(240, 240, 240, 255));
            dl->AddRect(ImVec2(p.x - ui(4.5f), p.y - ui(4.5f)), ImVec2(p.x + ui(4.5f), p.y + ui(4.5f)), IM_COL32(20, 20, 20, 255));
        }

        // ---- interaction
        ImGui::SetCursorScreenPos(V.o);
        ImGui::PushID(k);
        ImGui::InvisibleButton("view", V.sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        ImVec2 mp = io.MousePos;
        float mu, mv;
        V.W(mp, mu, mv);
        bool hovered = ImGui::IsItemHovered();
        int hovHandle = H_NONE, hovPart = -1, hovPlate = -1;
        bool hovTurret = false;
        if (hovered && E.drag == 0) {
            float best = ui(8);
            for (auto& h : hs) {
                if (h.view != k) continue;
                ImVec2 p = V.S(h.u, h.v);
                float dd = std::max(std::fabs(p.x - mp.x), std::fabs(p.y - mp.y));
                if (dd < best) { best = dd; hovHandle = h.id; }
            }
            if (hovHandle == H_NONE) hovPart = pickPart(d, V, mu, mv);
            if (hovHandle == H_NONE && hovPart < 0) {
                float bd = 6;
                for (auto& e : edges) {
                    float dd = segDist(mp, V.S(e.u0, e.v0), V.S(e.u1, e.v1));
                    if (dd < bd && (plateExists(d, e.plate) || d.kind == DK_ATGUN)) { bd = dd; hovPlate = e.plate; }
                }
                if (hovPlate < 0 && d.kind != DK_ATGUN) hovTurret = insideTurretUV(S, V, mu, mv);
            }
            if (hovHandle != H_NONE) {
                for (auto& h : hs) if (h.id == hovHandle) ImGui::SetTooltip("%s", h.tip);
            } else if (hovPart >= 0) {
                std::string why = partProblem(d, hovPart);
                ImGui::SetTooltip("%s%s%s", partName(d.bp.parts[hovPart].type, d.kind), why.empty() ? "" : "\n", why.c_str());
            } else if (hovPlate >= 0) {
                ImGui::SetTooltip("%s: %s", plateName(hovPlate, d.kind), plateLabel(d, hovPlate).c_str());
            }
        }
        if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (hovHandle != H_NONE) {
                pushUndo(d);
                E.drag = 1; E.handle = hovHandle; E.dragView = k;
            } else if (hovPart >= 0) {
                pushUndo(d);
                E.drag = 2; E.selPart = hovPart; E.selPlate = -1; E.dragView = k;
                float b[6];
                partBox(d, d.bp.parts[hovPart], b);
                float u0, v0, u1, v1;
                partUV(V, b, u0, v0, u1, v1);
                E.grabU = mu - u0; E.grabV = mv - v0;
            } else if (hovPlate >= 0) {
                E.selPlate = hovPlate; E.selPart = -1;
            } else if (hovTurret) {
                pushUndo(d);
                E.drag = 3; E.dragView = k; E.grabU = mu - d.bp.tx;
                E.selPlate = -1; E.selPart = -1;
            } else {
                E.selPart = -1; E.selPlate = -1;
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            int pp = pickPart(d, V, mu, mv);
            if (pp >= 0) {
                pushUndo(d);
                d.bp.parts.erase(d.bp.parts.begin() + pp);
                E.selPart = -1;
                changed = true;
            }
        }
        if (ImGui::IsItemActive() && E.dragView == k && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
            if (E.drag == 1) { applyHandle(d, S, E.handle, mu, mv); changed = true; }
            else if (E.drag == 2 && E.selPart >= 0 && E.selPart < (int)d.bp.parts.size()) {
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
                d.bp.tx = snapTo(std::clamp(mu - E.grabU, -d.bp.len * 0.5f, d.bp.len * 0.5f), 0.05f);
                changed = true;
            }
        }
        if (ImGui::IsItemDeactivated() && E.dragView == k) { E.drag = 0; E.dragView = -1; E.handle = H_NONE; }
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
                E.selPlate = -1;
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
        dl->AddRectFilled(o, ImVec2(o.x + vw, o.y + vh), IM_COL32(52, 56, 48, 255));
        dl->AddRect(o, ImVec2(o.x + vw, o.y + vh), IM_COL32(80, 90, 100, 255));
        a.pvOn = true;
        a.pvX = o.x; a.pvY = o.y; a.pvW = vw; a.pvH = vh;
        a.pvDesign = d;
        a.pvSelPart = E.selPart;
        ImGui::SetCursorScreenPos(o);
        ImGui::InvisibleButton("3d", ImVec2(vw, vh));
        if (ImGui::IsItemActive()) a.pvSpin += io.MouseDelta.x * 0.01f;
        else if (!ImGui::IsItemHovered()) a.pvSpin += io.DeltaTime * 0.2f;
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) a.pvZoom = std::clamp(a.pvZoom * (io.MouseWheel > 0 ? 1.12f : 0.89f), 0.5f, 3.0f);
        dl->AddText(ImVec2(o.x + 6, o.y + 4), IM_COL32(170, 180, 160, 255), "3D  (drag to turn, wheel to zoom)");
    }
    // status line
    ImGui::SetCursorScreenPos(ImVec2(base.x, base.y + 2 * vh + 10));
    if (changed) s = computeStats(d, g.tech, g.faction);
    if (s.errors.empty()) ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "Ready for production.  %.1f t, %.2f tiles/s, crew %d", s.weight, s.speed, s.crew);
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
    ImGui::EndChild();
    ImGui::SameLine();

    // ---------------- right: properties
    ImGui::BeginChild("right", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (ImGui::BeginTabBar("dtabs")) {
        if (ImGui::BeginTabItem("Selected")) { selectionPanel(a, d, s); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem(d.kind == DK_ATGUN ? "Gun" : "Vehicle")) { vehiclePanel(a, d); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Stats")) { statsPanel(a, d, s); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Armour")) { armourPanel(a, d, s); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    if (!s.errors.empty()) {
        ImGui::Separator();
        for (auto& e : s.errors) { ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4f, 0.3f, 1)); ImGui::TextWrapped("X %s", e.c_str()); ImGui::PopStyleColor(); }
    }
    ImGui::EndChild();
    ImGui::End();
}
