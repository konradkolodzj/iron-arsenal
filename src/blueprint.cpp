// Vehicle blueprints: hull / turret geometry built from plates, crew seats and modules placed inside,
// and everything derived from them (weight, mobility, armour, bill of materials, the 3D look).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "defs.h"

static float rad(float d) { return d * PI_F / 180.0f; }
static float tanD(float d) { return std::tan(rad(std::clamp(d, 0.0f, 80.0f))); }

// ---------------------------------------------------------------- tables
const PartInfo PARTS[PA_COUNT] = {
    {"Driver", "DRV", 0.55f, 0.5f, 0.95f, 0.09f, true, Color(0.95f, 0.78f, 0.5f),
     "Drives the vehicle. Must sit in the hull. If he is knocked out the radio operator or loader takes over."},
    {"Gunner", "GNR", 0.55f, 0.5f, 0.95f, 0.09f, true, Color(0.95f, 0.55f, 0.45f),
     "Aims and fires the main gun. Must sit in the turret (in a casemate or open mount: beside the gun breech)."},
    {"Loader", "LDR", 0.55f, 0.5f, 1.0f, 0.09f, true, Color(0.9f, 0.68f, 0.4f),
     "Loads the gun. Without one the gunner loads himself: guns from tier II reload 70% slower."},
    {"Commander", "CMD", 0.55f, 0.5f, 1.0f, 0.09f, true, Color(1.0f, 0.86f, 0.45f),
     "Spots targets and directs the crew. In the turret he finds targets fastest; without one the tank is half blind."},
    {"Radio op / bow MG", "RAD", 0.55f, 0.5f, 0.95f, 0.09f, true, Color(0.75f, 0.8f, 0.5f),
     "Radio operator and bow machine gunner: adds a hull MG and can replace the driver."},
    {"Passenger", "PAX", 0.5f, 0.45f, 0.95f, 0.09f, false, Color(0.62f, 0.75f, 0.55f),
     "An infantryman carried to the front. The squad dismounts at the rally point. Costs one carbine each."},
    {"Engine", "ENGINE", 1.2f, 1.0f, 0.8f, 0.9f, false, Color(0.72f, 0.32f, 0.26f),
     "Bigger engines are faster but heavier and bulkier. A hit immobilises the vehicle and may start a fire."},
    {"Transmission", "TRANS", 0.6f, 1.4f, 0.55f, 0.8f, false, Color(0.58f, 0.5f, 0.42f),
     "Gearbox and final drives. Must sit at the front or the rear: it decides where the drive sprockets are. A hit immobilises."},
    {"Fuel tank", "FUEL", 0.7f, 0.45f, 0.55f, 0.35f, false, Color(0.85f, 0.6f, 0.2f),
     "Fuel. A penetrating hit may set the vehicle on fire."},
    {"Ammo rack", "AMMO", 0.5f, 0.45f, 0.45f, 0.3f, false, Color(0.9f, 0.85f, 0.3f),
     "Shells for the main gun. A rack in the turret is a ready rack: faster reload. A penetrating hit can detonate it."},
    {"Radio set", "RADIO", 0.4f, 0.35f, 0.3f, 0.05f, false, Color(0.5f, 0.75f, 0.85f),
     "Radio: coordinated fire with other units (+8% hit chance)."},
};

const char* partName(int type, DKind k) {
    if (k == DK_ATGUN) {
        if (type == PA_PASSENGER) return "Ammo bearer";
        if (type == PA_GUNNER) return "Gun layer";
    }
    return PARTS[std::clamp(type, 0, PA_COUNT - 1)].name;
}

const char* plateName(int pl, DKind k) {
    if (k == DK_ATGUN) return "Gun shield";
    static const char* n[PL_COUNT] = {"Upper front plate (glacis)", "Lower front plate", "Upper side plates", "Lower side plates",
                                      "Upper rear plate", "Lower rear plate", "Hull roof", "Hull floor",
                                      "Turret front / mantlet", "Turret sides", "Turret rear", "Turret roof"};
    return n[std::clamp(pl, 0, PL_COUNT - 1)];
}
const char* turretBPName(int t) {
    static const char* n[] = {"None (casemate / open mount)", "Welded turret", "Cast turret"};
    return n[std::clamp(t, 0, 2)];
}

const EngineOpt ENGINES[ENGINE_COUNT] = {
    {"Light petrol, 140 hp", 140, 0.55f, 0.9f, 0.85f, 0.7f, 1, 0},
    {"Medium petrol, 300 hp", 300, 0.95f, 1.2f, 1.05f, 0.8f, 1, 0},
    {"V12 diesel, 500 hp", 500, 1.05f, 1.35f, 1.2f, 0.85f, 1, 1},
    {"Heavy V12, 700 hp", 700, 1.4f, 1.5f, 1.3f, 0.95f, 2, 2},
};
float trackWidthM(int tracks) {
    static const float w[3] = {0.3f, 0.4f, 0.52f};
    return w[std::clamp(tracks, 0, 2)];
}
const char* trackName(int t) {
    static const char* n[] = {"Narrow tracks (0.30 m)", "Standard tracks (0.40 m)", "Wide tracks (0.52 m)"};
    return n[std::clamp(t, 0, 2)];
}
const char* suspName(int s) {
    static const char* n[] = {"Leaf spring bogies", "Christie (big wheels)", "Torsion bar"};
    return n[std::clamp(s, 0, 2)];
}
const char* kindName(int k) {
    static const char* n[] = {"Tank", "Half-track", "AT gun"};
    return n[std::clamp(k, 0, 2)];
}

static const float GUN_WEIGHT[6] = {0.2f, 0.4f, 0.8f, 1.0f, 1.6f, 2.6f};
float breechLength(int tier) {
    static const float L[6] = {0.3f, 0.55f, 0.75f, 0.6f, 1.0f, 1.3f};
    return L[std::clamp(tier, 0, 5)];
}
float ringNeeded(int tier) {
    static const float r[6] = {0.9f, 1.0f, 1.2f, 1.3f, 1.45f, 1.65f};
    return r[std::clamp(tier, 0, 5)];
}

// ---------------------------------------------------------------- hull shape
HullShape shapeFromBlueprint(const Blueprint& bp, float trackW) {
    HullShape s;
    s.trackW = trackW;
    s.W = bp.wid + 2 * trackW;
    s.zB = BP_CLEAR;
    s.zF = s.zB + bp.lowH;
    s.zR = s.zF + bp.upH;
    s.xN = bp.len * 0.5f;
    s.xT = -bp.len * 0.5f;
    s.xRF = s.xN - bp.upH * tanD(bp.aUFP);
    s.xRR = s.xT + bp.upH * tanD(bp.aRear);
    s.xBF = s.xN - bp.lowH * tanD(bp.aLFP);
    s.xBR = s.xT + bp.lowH * tanD(bp.aRearL);
    if (s.xRF - s.xRR < 0.3f) { float m = (s.xRF + s.xRR) * 0.5f; s.xRF = m + 0.15f; s.xRR = m - 0.15f; }
    if (s.xBF - s.xBR < 0.3f) { float m = (s.xBF + s.xBR) * 0.5f; s.xBF = m + 0.15f; s.xBR = m - 0.15f; }
    s.tanS = tanD(bp.aSide);
    s.wRoof = std::max(0.3f, s.W - 2 * bp.upH * s.tanS);
    s.turret = bp.turret != TB_NONE;
    s.cast = bp.turret == TB_CAST;
    s.tx = bp.tx;
    s.tx0 = bp.tx - bp.tLen * 0.5f;
    s.tx1 = bp.tx + bp.tLen * 0.5f;
    s.tw = bp.tWid * 0.5f;
    s.tH = bp.tH;
    s.tz1 = s.zR + bp.tH;
    s.tanTF = tanD(bp.aTF);
    s.tanTS = tanD(bp.aTS);
    s.tanTR = tanD(bp.aTR);
    s.ring = s.turret ? std::min(bp.tLen, bp.tWid) - 0.1f : 0.0f;
    return s;
}
HullShape hullShape(const Design& d) {
    float tw = d.kind == DK_HALFTRACK ? 0.28f : trackWidthM(d.tracks);
    return shapeFromBlueprint(d.bp, tw);
}

float HullShape::frontAt(float z) const {
    if (z <= zF) return xBF + (xN - xBF) * std::clamp((z - zB) / std::max(0.01f, zF - zB), 0.0f, 1.0f);
    return xN + (xRF - xN) * std::clamp((z - zF) / std::max(0.01f, zR - zF), 0.0f, 1.0f);
}
float HullShape::rearAt(float z) const {
    if (z <= zF) return xBR + (xT - xBR) * std::clamp((z - zB) / std::max(0.01f, zF - zB), 0.0f, 1.0f);
    return xT + (xRR - xT) * std::clamp((z - zF) / std::max(0.01f, zR - zF), 0.0f, 1.0f);
}
float HullShape::halfWAt(float z) const {
    if (z < zF) return W * 0.5f - trackW;
    return W * 0.5f - (std::min(z, zR) - zF) * tanS;
}
bool HullShape::inHull(float x, float y, float z) const {
    const float e = 0.005f;
    if (z < zB - e || z > zR + e) return false;
    return x <= frontAt(z) + e && x >= rearAt(z) - e && std::fabs(y) <= halfWAt(z) + e;
}
bool HullShape::inTurret(float x, float y, float z) const {
    const float e = 0.005f;
    if (!turret || z < zR - 0.02f || z > tz1 + e) return false;
    float h = std::max(0.0f, z - zR);
    float f = tx1 - h * tanTF, r = tx0 + h * tanTR, w = tw - h * tanTS;
    if (x > f + e || x < r - e || std::fabs(y) > w + e) return false;
    if (cast) { // rounded corners
        float hl = std::max(0.05f, (f - r) * 0.5f), hw = std::max(0.05f, w);
        float u = (x - (f + r) * 0.5f) / hl, v = y / hw;
        if (u * u * u * u + v * v * v * v > 1.08f) return false;
    }
    return true;
}

// ---------------------------------------------------------------- parts
void partBox(const Design& d, const Part& p, float b[6]) {
    float sx = PARTS[p.type].sx, sy = PARTS[p.type].sy, sz = PARTS[p.type].sz;
    if (p.type == PA_ENGINE) {
        const EngineOpt& e = ENGINES[std::clamp(d.engine, 0, ENGINE_COUNT - 1)];
        sx = e.sx; sy = e.sy; sz = e.sz;
    }
    if (d.kind == DK_ATGUN) { sx = 0.5f; sy = 0.45f; sz = 1.0f; }
    b[0] = p.x - sx * 0.5f; b[1] = p.x + sx * 0.5f;
    b[2] = p.y - sy * 0.5f; b[3] = p.y + sy * 0.5f;
    b[4] = p.z; b[5] = p.z + sz;
}

bool breechBox(const Design& d, float b[6]) {
    int g = std::clamp(d.gun, 0, 5);
    float L = breechLength(g), w = 0.3f + 0.04f * g, h = 0.3f + 0.03f * g;
    if (d.kind == DK_ATGUN) {
        b[0] = -L + 0.1f; b[1] = 0.1f; b[2] = -w * 0.5f; b[3] = w * 0.5f; b[4] = 0.62f; b[5] = 0.62f + h;
        return true;
    }
    if (g <= 0) return false;
    HullShape s = hullShape(d);
    float xf, zc;
    if (s.turret) { // breech face flush with the mantlet (the turret front at the top of the breech)
        zc = s.zR + d.bp.tH * 0.45f;
        xf = s.tx1 - (zc + h * 0.5f - s.zR) * s.tanTF - 0.03f;
    } else if (d.bp.openTop) { // pedestal mount above the open compartment, centred on the mount point
        zc = s.zR + 0.3f;
        xf = d.bp.tx + L * 0.5f;
    } else { // casemate: through the glacis
        zc = s.zF + d.bp.upH * 0.55f;
        xf = std::min(s.frontAt(zc - h * 0.5f), s.frontAt(zc + h * 0.5f)) - 0.04f;
    }
    b[0] = xf - L; b[1] = xf; b[2] = -w * 0.5f; b[3] = w * 0.5f; b[4] = zc - h * 0.5f; b[5] = zc + h * 0.5f;
    return true;
}

bool partInTurret(const Design& d, const Part& p) {
    if (d.kind == DK_ATGUN || d.bp.turret == TB_NONE) return false;
    float b[6];
    partBox(d, p, b);
    HullShape s = hullShape(d);
    float u = (p.x - s.tx) / std::max(0.1f, d.bp.tLen * 0.5f), v = p.y / std::max(0.1f, d.bp.tWid * 0.5f);
    return u * u + v * v <= 1.0f && b[5] > s.zR + 0.05f;
}

static bool overlap(const float a[6], const float b[6]) {
    const float e = 0.01f;
    return a[0] < b[1] - e && b[0] < a[1] - e && a[2] < b[3] - e && b[2] < a[3] - e && a[4] < b[5] - e && b[4] < a[5] - e;
}

// is the box inside the hull / turret? people may lean their heads into the turret or out of an open top
static bool boxInside(const Design& d, const HullShape& s, const float b[6], bool person) {
    float in = person ? 0.12f : 0.0f;
    float xs[2] = {b[0], b[1]}, ys[2] = {b[2], b[3]};
    float xt[2] = {b[0] + in, b[1] - in}, yt[2] = {b[2] + in, b[3] - in};
    bool open = d.bp.openTop;
    auto ok = [&](float x, float y, float z) {
        if (s.inHull(x, y, z) || s.inTurret(x, y, z)) return true;
        // open compartment: a seated man's head and shoulders stick out above the roof line
        if (open && person && z > s.zR && z < s.zR + 0.55f) return s.inHull(x, y, s.zR);
        return false;
    };
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            if (!ok(xs[i], ys[j], b[4])) return false;
            if (!ok(xt[i], yt[j], b[5])) return false;
        }
    // a box reaching from the hull into the turret must pass through the turret base
    if (s.turret && b[4] < s.zR - 0.02f && b[5] > s.zR + 0.02f && !(open && person)) {
        for (int i = 0; i < 2; i++)
            for (int j = 0; j < 2; j++)
                if (!s.inTurret(xt[i], yt[j], s.zR)) return false;
    }
    return true;
}

static float dist3(float ax, float ay, float az, float bx, float by, float bz) {
    return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz));
}

std::string partProblem(const Design& d, int idx) {
    const Part& p = d.bp.parts[idx];
    float b[6];
    partBox(d, p, b);
    float br[6];
    bool hasBreech = breechBox(d, br);
    if (d.kind == DK_ATGUN) {
        if (b[1] > 0.35f || b[0] < -2.8f || std::fabs(p.y) > 1.6f) return "Too far from the gun";
        if (!d.splitTrail && b[0] < -0.2f && b[2] < 0.12f && b[3] > -0.12f) return "Standing on the trail";
        if (hasBreech && overlap(b, br)) return "In the way of the gun breech";
        for (int j = 0; j < (int)d.bp.parts.size(); j++) {
            if (j == idx) continue;
            float o[6];
            partBox(d, d.bp.parts[j], o);
            if (overlap(b, o)) return std::string("Overlaps the ") + partName(d.bp.parts[j].type, d.kind);
        }
        if (p.type == PA_GUNNER && (p.x < -1.1f || std::fabs(p.y) > 1.0f)) return "The gun layer must kneel beside the breech";
        return "";
    }
    HullShape s = hullShape(d);
    bool person = isPerson(p.type);
    if (!boxInside(d, s, b, person)) {
        bool high = b[5] > s.zR + 0.02f;
        if (high && s.turret) return "Sticks out of the hull or turret";
        return high ? "Sticks out through the roof" : "Sticks out of the hull";
    }
    if (hasBreech && overlap(b, br)) return "In the way of the gun breech";
    for (int j = 0; j < (int)d.bp.parts.size(); j++) {
        if (j == idx) continue;
        float o[6];
        partBox(d, d.bp.parts[j], o);
        if (overlap(b, o)) return std::string("Overlaps the ") + PARTS[d.bp.parts[j].type].name;
    }
    bool inT = partInTurret(d, p);
    float bx = (br[0] + br[1]) * 0.5f, by = (br[2] + br[3]) * 0.5f, bz = (br[4] + br[5]) * 0.5f;
    float cz = (b[4] + b[5]) * 0.5f;
    switch (p.type) {
        case PA_DRIVER:
            if (inT) return "The driver must sit in the hull, not the turret";
            break;
        case PA_GUNNER:
        case PA_LOADER:
            if (s.turret && !inT) return p.type == PA_GUNNER ? "The gunner must sit in the turret" : "The loader must stand in the turret";
            if (!s.turret && hasBreech && dist3(p.x, p.y, cz, bx, by, bz) > (p.type == PA_GUNNER ? 1.3f : 1.7f))
                return "Too far from the gun breech";
            break;
        case PA_ENGINE:
        case PA_TRANSMISSION:
        case PA_FUEL:
            if (inT) return "Belongs in the hull";
            if (p.type == PA_TRANSMISSION && b[1] < s.xN - 1.5f && b[0] > s.xT + 1.5f)
                return "Must sit at the front or the rear (next to the drive sprockets)";
            break;
        default: break;
    }
    return "";
}

// ---------------------------------------------------------------- automatic placement
static float prefScore(const Design& d, const HullShape& s, int type, const Part& p, bool frontDrive) {
    float br[6] = {0, 0, 0, 0, 0, 0};
    bool hb = breechBox(d, br);
    float bx = hb ? (br[0] + br[1]) * 0.5f : s.tx, bw = hb ? (br[3] - br[2]) * 0.5f : 0.2f;
    bool inT = partInTurret(d, p);
    float zrel = p.z - s.zB;
    if (d.kind != DK_ATGUN && d.bp.openTop && isPerson(type)) // open compartment: sit with the head above the sides
        zrel = std::fabs(p.z + PARTS[type].sz - (s.zR + 0.35f)) * 3;
    switch (type) {
        case PA_DRIVER: return -p.x * 2 + std::fabs(p.y - 0.45f) * 0.6f + zrel * 0.4f;
        case PA_RADIO: return -p.x * 2 + std::fabs(p.y + 0.45f) * 0.6f + zrel * 0.4f;
        case PA_GUNNER:
            if (d.kind == DK_ATGUN) return std::fabs(p.x + 0.45f) + std::fabs(p.y - 0.5f);
            return std::fabs(p.x - (s.turret ? bx : br[0] + 0.25f)) + std::fabs(p.y - (bw + 0.3f)) * 0.8f - (inT ? 2.0f : 0.0f) + std::fabs(zrel) * 0.05f;
        case PA_LOADER:
            if (d.kind == DK_ATGUN) return std::fabs(p.x + 0.7f) + std::fabs(p.y + 0.5f);
            return std::fabs(p.x - (s.turret ? bx - 0.1f : br[0])) + std::fabs(p.y + (bw + 0.3f)) * 0.8f - (inT ? 2.0f : 0.0f) + std::fabs(zrel) * 0.05f;
        case PA_COMMANDER:
            if (d.kind == DK_ATGUN) return std::fabs(p.x + 1.3f) + std::fabs(p.y - 0.35f);
            return (s.turret ? (p.x - s.tx) * 0.8f : -p.x * 0.4f) + std::fabs(p.y - 0.3f) * 0.4f - (inT ? 3.0f : 0.0f) - zrel * 0.2f;
        case PA_PASSENGER:
            if (d.kind == DK_ATGUN) return std::fabs(p.x + 1.5f) + std::fabs(p.y + 0.35f);
            return p.x + std::fabs(p.y) * 0.2f + zrel;
        case PA_ENGINE: return (frontDrive || d.kind == DK_HALFTRACK ? (d.kind == DK_HALFTRACK ? -p.x : p.x) : p.x) * 2 + std::fabs(p.y) + zrel;
        case PA_TRANSMISSION: return (frontDrive ? -p.x : p.x) * 2 + std::fabs(p.y) + zrel;
        case PA_FUEL: return (d.kind == DK_HALFTRACK ? -p.x : p.x) - std::fabs(p.y) * 0.8f + zrel;
        case PA_AMMO: return std::fabs(p.x) * 0.4f - std::fabs(p.y) + zrel * 0.5f;
        case PA_RADIOSET: return -p.x * 0.5f - p.y * 0.3f - zrel * 0.3f;
        default: return 0;
    }
}

bool autoPlace(Design& d, int type, float nearX, float nearY, float nearZ) {
    Part p;
    p.type = type;
    d.bp.parts.push_back(p);
    int idx = (int)d.bp.parts.size() - 1;
    float sz;
    {
        float b[6];
        partBox(d, d.bp.parts[idx], b);
        sz = b[5] - b[4];
    }
    bool frontDrive = true;
    for (auto& q : d.bp.parts)
        if (q.type == PA_TRANSMISSION && &q != &d.bp.parts[idx]) frontDrive = q.x >= 0;
    float best = 1e9f, bx = 0, by = 0, bz = 0;
    bool found = false;
    bool nearGiven = nearX < 1e8f || nearY < 1e8f || nearZ < 1e8f;
    if (d.kind == DK_ATGUN) {
        for (float x = -2.4f; x <= 0.2f; x += 0.1f)
            for (float y = -1.3f; y <= 1.31f; y += 0.1f) {
                Part& q = d.bp.parts[idx];
                q.x = x; q.y = y; q.z = 0;
                if (!partProblem(d, idx).empty()) continue;
                float sc = nearGiven ? std::hypot(nearX < 1e8f ? x - nearX : 0.0f, nearY < 1e8f ? y - nearY : 0.0f)
                                     : prefScore(d, HullShape(), type, q, true);
                if (sc < best) { best = sc; bx = x; by = y; bz = 0; found = true; }
            }
    } else {
        HullShape s = hullShape(d);
        std::vector<float> zs;
        zs.push_back(s.zB);
        if (isPerson(type)) {
            for (float k = 0.15f; k <= 0.56f; k += 0.1f) zs.push_back(s.zR + k - sz);
        } else {
            zs.push_back(s.zB + 0.3f);
            zs.push_back(s.zF);
            if (s.turret) zs.push_back(s.zR + 0.03f);
        }
        float step = 0.1f;
        for (float z : zs) {
            if (z < s.zB - 0.001f) continue;
            for (float x = s.xT; x <= s.xN + 0.001f; x += step)
                for (float y = -s.W * 0.5f; y <= s.W * 0.5f + 0.001f; y += step) {
                    Part& q = d.bp.parts[idx];
                    q.x = x; q.y = std::fabs(y) < 0.01f ? 0.0f : y; q.z = z;
                    if (!partProblem(d, idx).empty()) continue;
                    float sc;
                    if (nearGiven)
                        sc = dist3(nearX < 1e8f ? x : 0, nearY < 1e8f ? y : 0, nearZ < 1e8f ? z : 0,
                                   nearX < 1e8f ? nearX : 0, nearY < 1e8f ? nearY : 0, nearZ < 1e8f ? nearZ : 0) + (z - s.zB) * 0.02f;
                    else sc = prefScore(d, s, type, q, frontDrive);
                    if (sc < best - 1e-4f) { best = sc; bx = x; by = q.y; bz = z; found = true; }
                }
        }
    }
    Part& q = d.bp.parts[idx];
    if (found) { q.x = bx; q.y = by; q.z = bz; }
    else if (nearGiven) { q.x = nearX < 1e8f ? nearX : 0; q.y = nearY < 1e8f ? nearY : 0; q.z = nearZ < 1e8f ? nearZ : BP_CLEAR; }
    else { q.x = 0; q.y = 0; q.z = d.kind == DK_ATGUN ? 0 : BP_CLEAR; }
    return found;
}

void autoLayout(Design& d) {
    static const int order[] = {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_RADIO, PA_GUNNER, PA_LOADER, PA_COMMANDER,
                                PA_AMMO, PA_FUEL, PA_RADIOSET, PA_PASSENGER};
    bool frontDrive = true;
    for (auto& q : d.bp.parts) if (q.type == PA_TRANSMISSION) frontDrive = q.x >= 0;
    std::vector<int> types;
    for (int t : order)
        for (auto& q : d.bp.parts)
            if (q.type == t) types.push_back(t);
    d.bp.parts.clear();
    for (int t : types) {
        if (t == PA_TRANSMISSION && !frontDrive) {
            HullShape s = hullShape(d);
            autoPlace(d, t, s.xT + 0.5f, 0, s.zB);
            continue;
        }
        autoPlace(d, t);
    }
}

// ---------------------------------------------------------------- plates
bool plateExists(const Design& d, int pl) {
    if (d.kind == DK_ATGUN) return pl == PL_TF;
    if (pl == PL_ROOF && d.bp.openTop) return false;
    if (pl >= PL_TF && d.bp.turret == TB_NONE) return false;
    return true;
}
float plateSlope(const Design& d, int pl) {
    const Blueprint& b = d.bp;
    if (d.kind == DK_ATGUN) return d.shieldA;
    switch (pl) {
        case PL_UFP: return b.aUFP;
        case PL_LFP: return b.aLFP;
        case PL_SIDE: return b.aSide;
        case PL_SIDE_L: return 0;
        case PL_REAR: return b.aRear;
        case PL_REAR_L: return b.aRearL;
        case PL_TF: return b.aTF;
        case PL_TS: return b.aTS;
        case PL_TR: return b.aTR;
        default: return 90; // roofs and floor lie flat
    }
}
void setPlateSlope(Design& d, int pl, float deg) {
    Blueprint& b = d.bp;
    float a = std::clamp(deg, 0.0f, 70.0f);
    if (d.kind == DK_ATGUN) { d.shieldA = std::clamp(deg, 0.0f, 45.0f); return; }
    switch (pl) {
        case PL_UFP: b.aUFP = a; break;
        case PL_LFP: b.aLFP = a; break;
        case PL_SIDE: b.aSide = std::min(a, 55.0f); break;
        case PL_REAR: b.aRear = a; break;
        case PL_REAR_L: b.aRearL = a; break;
        case PL_TF: b.aTF = std::min(a, 60.0f); break;
        case PL_TS: b.aTS = std::min(a, 50.0f); break;
        case PL_TR: b.aTR = std::min(a, 50.0f); break;
        default: break;
    }
}
float plateArea(const Design& d, int pl) {
    if (!plateExists(d, pl)) return 0;
    if (d.kind == DK_ATGUN) return d.shieldW * d.shieldH / std::cos(rad(d.shieldA));
    const Blueprint& b = d.bp;
    HullShape s = hullShape(d);
    float roofLen = s.xRF - s.xRR, bellyLen = s.xBF - s.xBR;
    float tTopW = std::max(0.1f, b.tWid - 2 * b.tH * s.tanTS);
    float tTopL = std::max(0.1f, b.tLen - b.tH * (s.tanTF + s.tanTR));
    switch (pl) {
        case PL_UFP: return b.upH / std::cos(rad(b.aUFP)) * (s.W + s.wRoof) * 0.5f;
        case PL_LFP: return b.lowH / std::cos(rad(b.aLFP)) * b.wid;
        case PL_SIDE: return 2 * b.upH / std::cos(rad(b.aSide)) * (b.len + roofLen) * 0.5f;
        case PL_SIDE_L: return 2 * b.lowH * (b.len + bellyLen) * 0.5f;
        case PL_REAR: return b.upH / std::cos(rad(b.aRear)) * (s.W + s.wRoof) * 0.5f;
        case PL_REAR_L: return b.lowH / std::cos(rad(b.aRearL)) * b.wid;
        case PL_ROOF: return roofLen * s.wRoof;
        case PL_FLOOR: return bellyLen * b.wid + 2 * b.len * s.trackW; // belly + sponson floors over the tracks
        case PL_TF: return b.tH / std::cos(rad(b.aTF)) * (b.tWid + tTopW) * 0.5f;
        case PL_TS: return 2 * b.tH / std::cos(rad(b.aTS)) * (b.tLen + tTopL) * 0.5f;
        case PL_TR: return b.tH / std::cos(rad(b.aTR)) * (b.tWid + tTopW) * 0.5f;
        case PL_TROOF: return tTopW * tTopL;
        default: return 0;
    }
}

// ---------------------------------------------------------------- stats
static void fieldParts(const Design& d, const HullShape& s, std::vector<VPart>& out) {
    out.clear();
    for (auto& p : d.bp.parts) {
        float b[6];
        partBox(d, p, b);
        VPart v;
        v.type = p.type;
        v.turret = partInTurret(d, p);
        float ox = v.turret ? s.tx : 0.0f;
        v.x0 = b[0] - ox; v.x1 = b[1] - ox; v.y0 = b[2]; v.y1 = b[3]; v.z0 = b[4]; v.z1 = b[5];
        out.push_back(v);
    }
}

static void atGunStats(const Design& d, const Tech& t, DesignStats& s) {
    auto err = [&](const std::string& e) { s.errors.push_back(e); };
    int gun = std::clamp(d.gun, 0, 5);
    if (gun < 1) err("An AT gun needs a gun barrel");
    if (d.atWheels != 2 && d.atWheels != 4) err("Carriage needs 2 or 4 wheels");
    if (d.shield < 0 || d.shield > 20) err("Shield 0..20 mm");
    int crew = 0, gunners = 0, loaders = 0, covered = 0;
    for (int i = 0; i < (int)d.bp.parts.size(); i++) {
        const Part& p = d.bp.parts[i];
        crew++;
        if (p.type == PA_GUNNER) gunners++;
        if (p.type == PA_LOADER) loaders++;
        if (std::fabs(p.y) <= d.shieldW * 0.5f - 0.05f && p.x <= 0.15f && d.shield > 0) covered++;
        std::string why = partProblem(d, i);
        if (!why.empty()) {
            s.badParts.push_back(i);
            err(std::string(partName(p.type, d.kind)) + ": " + why);
        }
    }
    if (gunners < 1) err("No gun layer");
    if (crew < 2) err("Needs at least 2 crew");
    if (crew > 6) err("At most 6 crew");
    float shieldMass = plateArea(d, PL_TF) * d.shield * 0.00785f;
    s.weight = 0.4f + GUN_WEIGHT[gun] * 1.2f + shieldMass + (d.splitTrail ? 0.15f : 0) + d.atWheels * 0.05f;
    s.plateMass = shieldMass;
    s.power = 0;
    s.speed = std::clamp(0.36f - 0.06f * s.weight, 0.12f, 0.3f); // manhandled; trucks tow it faster
    s.crew = std::max(1, crew);
    s.hp = 10.0f * s.crew + 2.0f * d.shield + 8;
    s.arm.hf = {(float)d.shield, d.shieldA};
    s.arm.tf = s.arm.hf;
    s.armorF = losThickness(s.arm.hf);
    s.armorS = 0;
    s.casemate = true;
    float wk = std::pow(1.6f / std::max(0.8f, d.shieldW), 0.3f);
    s.traverse = (d.splitTrail ? 1.2f : 0.5f) * wk;
    s.turnRate = (d.splitTrail ? 0.9f : 0.45f) * wk;
    s.cover = crew > 0 ? (float)covered / crew : 0;
    s.reloadK = loaders > 0 ? 1.0f : 1.5f;
    if (crew >= 5) s.reloadK *= 0.9f;
    s.size = (0.45f + 0.04f * gun) * (0.75f + 0.25f * d.shieldH);
    ItemCounts& b = s.bom;
    b[I_WHEEL] = d.atWheels;
    b[I_PLATE] = d.shield > 0 ? std::max(1, (int)std::lround(shieldMass * 20)) : 0;
    b[I_MECH] = 1 + (d.splitTrail ? 1 : 0);
    if (gun > 0) b[gunItem(gun)] += 1;
    s.buildTime = 10;
    s.moneyCost = 40;
    if (loaders == 0) s.notes.push_back("No loader: the gun layer loads too (reload +50%)");
    if (crew > covered && d.shield > 0) s.notes.push_back("Some crew stand outside the shield's cover");
    if (d.atWheels == 4) s.notes.push_back("4-wheel carriage: tows faster");
    (void)t;
}

DesignStats computeStats(const Design& d, const Tech& t, Faction f) {
    DesignStats s;
    ItemCounts& b = s.bom;
    b.fill(0);
    auto err = [&](const std::string& e) {
        for (auto& x : s.errors) if (x == e) return;
        s.errors.push_back(e);
    };
    auto note = [&](const std::string& e) { s.notes.push_back(e); };
    int gun = std::clamp(d.gun, 0, 5);
    if (gun > t.gunTier) err("Gun not yet available (survive more attacks)");
    if (d.kind == DK_ATGUN) {
        atGunStats(d, t, s);
        s.look = designLook(d, f);
        return s;
    }
    const Blueprint& bp = d.bp;
    bool ht = d.kind == DK_HALFTRACK;
    HullShape sh = hullShape(d);
    s.shape = sh;
    if (ht && !t.halftrack) err("Half-tracks not yet unlocked");
    if (ht && bp.turret != TB_NONE) err("Half-tracks carry their gun on an open mount (no turret)");
    if (ht && gun > 4) err("Gun too heavy for a half-track (max tier IV)");
    int e = std::clamp(d.engine, 0, ENGINE_COUNT - 1);
    if (ENGINES[e].tech == 1 && !t.medium) err("Engine not yet unlocked (medium chassis tech)");
    if (ENGINES[e].tech == 2 && !t.heavy) err("Engine not yet unlocked (heavy chassis tech)");
    if (!ht && d.tracks == TR_WIDE && !t.wide) err("Wide tracks not yet unlocked");
    if (!ht && d.susp == SU_TORSION && !t.torsion) err("Torsion bars not yet unlocked");
    if (bp.turret == TB_CAST && !t.cast) err("Cast turrets not yet unlocked");
    if (!ht && (d.roadWheels < 3 || d.roadWheels > 9)) err("Road wheels must be 3..9 per side");

    // ---- parts
    int nDriver = 0, nGunner = 0, nLoader = 0, nCmd = 0, nRadio = 0, nPax = 0, nEngine = 0, nTrans = 0, nFuel = 0, nAmmo = 0, nSet = 0;
    bool cmdInTurret = false, readyRack = false;
    float partMass = 0;
    for (int i = 0; i < (int)bp.parts.size(); i++) {
        const Part& p = bp.parts[i];
        switch (p.type) {
            case PA_DRIVER: nDriver++; break;
            case PA_GUNNER: nGunner++; break;
            case PA_LOADER: nLoader++; break;
            case PA_COMMANDER: nCmd++; if (partInTurret(d, p)) cmdInTurret = true; break;
            case PA_RADIO: nRadio++; break;
            case PA_PASSENGER: nPax++; break;
            case PA_ENGINE: nEngine++; break;
            case PA_TRANSMISSION: nTrans++; break;
            case PA_FUEL: nFuel++; break;
            case PA_AMMO: nAmmo++; if (partInTurret(d, p)) readyRack = true; break;
            case PA_RADIOSET: nSet++; break;
            default: break;
        }
        partMass += p.type == PA_ENGINE ? ENGINES[e].mass : PARTS[p.type].mass;
        std::string why = partProblem(d, i);
        if (!why.empty()) {
            s.badParts.push_back(i);
            err(std::string(PARTS[p.type].name) + ": " + why);
        }
    }
    if (nDriver < 1) err("No driver");
    if (nGunner < 1) err("No gunner");
    if (nEngine != 1) err(nEngine ? "Only one engine fits the drivetrain" : "No engine");
    if (nTrans != 1) err(nTrans ? "Only one transmission" : "No transmission");
    if (nFuel < 1) err("No fuel tank");
    if (gun > 0 && nAmmo < 1) err("No ammunition rack for the main gun");
    int crew = nDriver + nGunner + nLoader + nCmd + nRadio;
    if (crew < 2) err("Needs at least 2 crew");
    // ---- gun mount
    float br[6];
    if (breechBox(d, br) && !bp.openTop) {
        // the rear corners of the breech must clear the walls; at the front it passes through the mantlet,
        // so only its centre line has to be inside
        bool ok = true;
        auto inside = [&](float x, float y, float z) { return sh.inHull(x, y, z) || sh.inTurret(x, y, z); };
        for (int j = 0; j < 2 && ok; j++)
            for (int k = 4; k < 6 && ok; k++)
                if (!inside(br[0], br[2 + j], br[k])) ok = false;
        for (int k = 4; k < 6 && ok; k++)
            if (!inside(br[1], 0.0f, br[k])) ok = false;
        if (!ok) err(sh.turret ? "The gun breech does not fit in the turret - lengthen or widen it" : "The gun breech does not fit in the casemate");
    }
    if (sh.turret) {
        if (sh.ring < ringNeeded(gun) - 0.001f) {
            char buf[96];
            snprintf(buf, sizeof buf, "Turret ring %.2f m too small for this gun (needs %.2f m)", sh.ring, ringNeeded(gun));
            err(buf);
        }
        if (sh.ring > 1.5f && !t.large) err("Turret ring over 1.50 m needs the large turret tech");
        if (sh.ring > sh.wRoof + 0.02f) err("Turret ring wider than the hull roof");
        if (sh.tx - sh.ring * 0.5f < sh.xRR - 0.05f || sh.tx + sh.ring * 0.5f > sh.xRF + 0.05f) err("Turret ring overhangs the hull roof");
    }

    // ---- mass
    float hullPl = 0, turPl = 0;
    for (int pl = 0; pl < PL_COUNT; pl++) {
        float m = plateArea(d, pl) * bp.thick[pl] * 0.00785f;
        if (pl >= PL_TF) turPl += m; else hullPl += m;
    }
    s.plateMass = hullPl;
    s.turretMass = turPl;
    float vol = bp.len * sh.W * (bp.lowH + bp.upH);
    float gear;
    if (ht) gear = 1.7f;
    else {
        static const float wheelM[3] = {0.13f, 0.27f, 0.2f};
        gear = 0.55f * sh.trackW * bp.len * 2 + d.roadWheels * 2 * wheelM[std::clamp(d.susp, 0, 2)];
    }
    s.weight = hullPl + turPl + gear + partMass + GUN_WEIGHT[gun] + 0.5f + 0.03f * vol + (sh.turret ? 0.3f : 0.0f);
    if (s.weight > 14 && !t.medium) err("Over 14 t: needs the medium chassis tech (survive more attacks)");
    if (s.weight > 32 && !t.heavy) err("Over 32 t: needs the heavy chassis tech");
    if (s.weight > 75) err("Too heavy (max 75 t)");
    if (ht && s.weight > 12) err("Too heavy for half-track running gear (max 12 t)");

    // ---- mobility
    s.power = ENGINES[e].hp;
    float pw = s.power / std::max(0.5f, s.weight);
    if (ht) {
        s.speed = 0.07f * pw;
        if (s.weight > 9.5f) { s.speed *= 9.5f / s.weight; note("Heavy for a half-track: slow"); }
    } else {
        static const float suspK[3] = {1.0f, 1.15f, 1.08f};
        s.speed = 0.06f * pw * suspK[std::clamp(d.susp, 0, 2)];
        float contact = bp.len * 0.82f;
        s.pressure = s.weight * 1000.0f / (2 * sh.trackW * 100 * contact * 100);
        if (s.pressure > 1.05f) {
            s.speed *= std::max(0.5f, 1.05f / s.pressure);
            note("High ground pressure: the tracks sink (wider tracks or a longer hull)");
        }
        static const float cap[3] = {1.5f, 2.8f, 3.6f};
        float capacity = 2 * d.roadWheels * cap[std::clamp(d.susp, 0, 2)];
        s.suspLoad = s.weight / capacity;
        if (s.suspLoad > 1) {
            s.speed *= std::max(0.45f, 1 / s.suspLoad);
            note("Overloaded suspension: slow (more road wheels or stronger suspension)");
        }
    }
    s.speed = std::clamp(s.speed, 0.12f, 1.6f);
    s.turnRate = std::clamp(1.75f - 0.022f * s.weight, 0.5f, 1.6f);
    s.casemate = !sh.turret;
    if (sh.turret) s.traverse = std::clamp(1.9f - 0.12f * turPl - 0.08f * gun, 0.3f, 1.8f);
    else if (bp.openTop) s.traverse = gun >= 2 ? 0.0f : 2.0f;
    else s.traverse = 0;
    if (!sh.turret && bp.openTop && gun < 2) s.casemate = false; // MG on a ring mount
    s.hp = 80 + s.weight * 6;
    float side = bp.len * (bp.lowH + bp.upH) + (sh.turret ? bp.tLen * bp.tH : 0.0f);
    s.size = std::clamp(0.35f + 0.09f * side, 0.5f, 1.45f);
    s.crew = crew;
    s.passengers = nPax;
    s.bowMG = nRadio > 0;
    s.reloadK = (nLoader == 0 && gun >= 2) ? 1.7f : 1.0f;
    if (readyRack) s.reloadK *= 0.85f;
    s.accK = (nSet > 0 ? 1.08f : 1.0f) * (nCmd > 0 ? 1.0f : 0.9f);
    s.scanK = nCmd == 0 ? 1.6f : ((sh.turret && !cmdInTurret) ? 1.25f : 1.0f);

    // ---- armour
    ArmorSet& A = s.arm;
    A.hf = {bp.thick[PL_UFP], bp.aUFP};
    A.hfl = {bp.thick[PL_LFP], bp.aLFP};
    A.hs = {bp.thick[PL_SIDE], bp.aSide};
    A.hsl = {bp.thick[PL_SIDE_L], 0};
    A.hr = {bp.thick[PL_REAR], bp.aRear};
    A.hrl = {bp.thick[PL_REAR_L], bp.aRearL};
    A.openTop = bp.openTop;
    if (sh.turret) {
        float k = sh.cast ? 0.92f : 1.0f; // cast steel is a little weaker than rolled plate
        A.tf = {bp.thick[PL_TF] * k, bp.aTF};
        A.ts = {bp.thick[PL_TS] * k, bp.aTS};
        A.tr = {bp.thick[PL_TR] * k, bp.aTR};
        A.turret = true;
    } else {
        A.tf = A.hf; A.ts = A.hs; A.tr = A.hr;
    }
    float tTopW = std::max(0.1f, bp.tWid - 2 * bp.tH * sh.tanTS), tTopL = std::max(0.1f, bp.tLen - bp.tH * (sh.tanTF + sh.tanTR));
    A.aF[0] = bp.upH * (sh.W + sh.wRoof) * 0.5f;
    A.aF[1] = bp.lowH * bp.wid;
    A.aF[2] = sh.turret ? bp.tH * (bp.tWid + tTopW) * 0.5f : 0.0f;
    A.aS[0] = bp.upH * (bp.len + (sh.xRF - sh.xRR)) * 0.5f;
    A.aS[1] = bp.lowH * (bp.len + (sh.xBF - sh.xBR)) * 0.5f;
    A.aS[2] = sh.turret ? bp.tH * (bp.tLen + tTopL) * 0.5f : 0.0f;
    A.aR[0] = A.aF[0]; A.aR[1] = A.aF[1]; A.aR[2] = A.aF[2];
    s.armorF = losThickness(A.hf);
    s.armorS = losThickness(A.hs);
    if (bp.aUFP >= 45) note("Steep glacis: many hits will ricochet");

    // ---- crew notes
    if (nLoader == 0 && gun >= 2) note("No loader: the gunner loads too (reload +70%)");
    if (nCmd == 0) note("No commander: slow to spot targets, -10% accuracy");
    else if (sh.turret && !cmdInTurret) note("Commander in the hull: poor view (slower to spot)");
    if (readyRack) note("Ready rack in the turret: faster reload, but turret hits can detonate it");
    if (nPax > 0) {
        char buf[96];
        snprintf(buf, sizeof buf, "Carries %d infantry: they dismount at the rally point", nPax);
        note(buf);
    }
    if (bp.openTop) note("Open top: the crew can be hit by rifles and machine guns");
    if (nRadio > 0) note("Radio operator mans a bow MG");

    // ---- bill of materials
    b[I_HULL] = std::max(2, (int)std::lround(2 + hullPl * 1.1f));
    if (sh.turret) {
        if (sh.cast) b[I_CASTING] = std::max(1, (int)std::lround(turPl / 1.6f));
        else b[I_PLATE] = std::max(2, (int)std::lround(turPl * 2.2f));
    }
    if (ht) { b[I_TRACK] = 4; b[I_WHEEL] = 2 + 6; }
    else {
        b[I_TRACK] = (int)std::ceil(bp.len * sh.trackW * 2 * 2.2f);
        b[I_WHEEL] = d.roadWheels * 2;
    }
    b[I_ENGINE] = ENGINES[e].engines;
    b[I_MECH] = 2 + (sh.turret ? 1 : 0) + (!ht && d.susp == SU_TORSION ? 2 : 0) + (gun > 0 ? 1 : 0) + nSet;
    if (gun > 0) b[gunItem(gun)] += 1;
    int mgs = (gun == 0 ? 1 : 0) + (d.coaxMG && gun > 0 ? 1 : 0) + (nRadio > 0 ? 1 : 0);
    b[I_MG] = mgs;
    b[I_RIFLE] = nPax;
    s.buildTime = 15 + s.weight * 1.3f;
    s.moneyCost = (int)(60 + s.weight * 7);

    fieldParts(d, sh, s.parts);
    s.look = designLook(d, f);
    return s;
}

// ---------------------------------------------------------------- look
Look designLook(const Design& d, Faction f) {
    Look L;
    L.faction = f;
    bool de = f == F_GERMANY;
    int gun = std::clamp(d.gun, 0, 5);
    L.gun = gun;
    L.frontDrive = de;
    const float T = 1.0f / M_PER_TILE;
    auto seats = [&](bool all) {
        L.nSeats = 0;
        for (auto& p : d.bp.parts) {
            if (!isPerson(p.type) || L.nSeats >= 12) continue;
            if (!all && !d.bp.openTop) continue;
            L.seat[L.nSeats][0] = p.x * T;
            L.seat[L.nSeats][1] = p.y * T;
            L.seat[L.nSeats][2] = p.z * T;
            L.seatType[L.nSeats] = p.type;
            L.nSeats++;
        }
    };
    if (d.kind == DK_ATGUN) {
        L.kind = LK_ATGUN;
        L.shield = d.shield; L.atWheels = d.atWheels; L.splitTrail = d.splitTrail;
        L.shieldA = d.shieldA; L.shieldW = d.shieldW * T; L.shieldH = d.shieldH * T;
        L.paint = de ? (gun >= 4 ? PT_DUNKELGELB : PT_GREY) : PT_GREEN;
        L.muzzleBrake = gun >= 4 || (!de && gun == 5);
        L.bp = true;
        seats(true);
        return L;
    }
    const Blueprint& bp = d.bp;
    HullShape s = hullShape(d);
    L.bp = true;
    L.openTop = bp.openTop;
    L.hullMG = false;
    for (auto& p : bp.parts) {
        if (p.type == PA_TRANSMISSION) L.frontDrive = p.x >= 0;
        if (p.type == PA_RADIO) L.hullMG = true;
    }
    L.len = bp.len * T;
    L.wid = s.W * T;
    L.trackW = s.trackW * T;
    L.trackH = s.zF * T;
    L.hullH = bp.upH * T;
    L.glacis = bp.aUFP;
    L.sideSlope = bp.aSide;
    L.rearSlope = bp.aRear;
    L.lfp = bp.aLFP;
    L.rearL = bp.aRearL;
    L.superstructure = bp.aSide < 15;
    if (d.kind == DK_HALFTRACK) {
        L.kind = LK_HALFTRACK;
        L.paint = de ? (gun >= 3 ? PT_DUNKELGELB : PT_GREY) : PT_GREEN;
        L.muzzleBrake = de && gun >= 4;
        L.turretX = bp.tx / std::max(0.1f, bp.len);
        seats(true);
        return L;
    }
    L.wheels = std::clamp(d.roadWheels, 3, 9);
    if (d.susp == SU_LEAF) L.wheelStyle = WS_BOGIE;
    else if (d.susp == SU_CHRISTIE) L.wheelStyle = WS_CHRISTIE;
    else L.wheelStyle = (bp.len > 5.8f && L.wheels >= 7) ? WS_INTERLEAVED : WS_TORSION;
    L.returnRollers = L.wheelStyle == WS_BOGIE || L.wheelStyle == WS_TORSION;
    if (bp.turret == TB_NONE) { L.turret = TS_NONE; L.casemate = true; }
    else {
        L.turret = bp.turret == TB_CAST ? TS_BP_CAST : TS_BP_WELDED;
        L.turretX = bp.tx / std::max(0.1f, bp.len);
        L.tLen = bp.tLen * T; L.tWid = bp.tWid * T; L.tH = bp.tH * T;
        L.aTF = bp.aTF; L.aTS = bp.aTS; L.aTR = bp.aTR;
        L.turretS = bp.tWid / 1.75f;
    }
    if (bp.openTop) L.turretX = bp.tx / std::max(0.1f, bp.len);
    L.cupola = false;
    for (auto& p : bp.parts) if (p.type == PA_COMMANDER && partInTurret(d, p)) L.cupola = true;
    L.muzzleBrake = de ? gun >= 4 : gun >= 5;
    float wgt = bp.len * s.W;
    L.paint = de ? ((wgt < 11 && gun < 4) ? PT_GREY : PT_DUNKELGELB) : PT_GREEN;
    seats(false);
    return L;
}

// ---------------------------------------------------------------- presets
static void addParts(Design& d, std::initializer_list<int> types, bool frontDrive) {
    d.bp.parts.clear();
    for (int t : types) {
        Part p;
        p.type = t;
        if (t == PA_TRANSMISSION) p.x = frontDrive ? 1.0f : -1.0f;
        d.bp.parts.push_back(p);
    }
    autoLayout(d);
}
static void setThick(Blueprint& b, std::initializer_list<float> t) {
    int i = 0;
    for (float v : t) if (i < PL_COUNT) b.thick[i++] = v;
}

static Design buildPreset(int which, Faction f) {
    bool de = f == F_GERMANY;
    Design d;
    Blueprint& b = d.bp;
    switch (which) {
        case 0: { // AT gun
            d.kind = DK_ATGUN;
            d.name = gunDesignName(1, f);
            d.gun = 1; d.atWheels = 2; d.shield = 5; d.splitTrail = true;
            d.shieldA = 25; d.shieldW = 1.5f; d.shieldH = 0.95f;
            b.parts.clear();
            const int types[4] = {PA_GUNNER, PA_LOADER, PA_COMMANDER, PA_PASSENGER};
            const float px[4] = {-0.5f, -0.6f, -1.3f, -1.5f}, py[4] = {0.45f, -0.45f, 0.35f, -0.35f};
            for (int i = 0; i < 4; i++) { Part p; p.type = types[i]; p.x = px[i]; p.y = py[i]; p.z = 0; b.parts.push_back(p); }
            return d;
        }
        case 1: // light tank
            d.kind = DK_TANK;
            d.name = de ? "Panzer II-ish" : "T-26-ish";
            d.gun = 1; d.coaxMG = true; d.engine = 0;
            d.tracks = TR_NARROW; d.susp = SU_LEAF; d.roadWheels = de ? 5 : 8;
            b.len = 4.6f; b.wid = de ? 1.5f : 1.75f; b.lowH = 0.62f; b.upH = 0.52f;
            b.aUFP = de ? 15 : 25; b.aLFP = 40; b.aSide = 0; b.aRear = 10; b.aRearL = 30;
            b.turret = TB_WELDED; b.tx = de ? 0.25f : 0.2f; b.tLen = 1.6f; b.tWid = 1.35f; b.tH = 0.62f;
            b.aTF = 10; b.aTS = de ? 18 : 12; b.aTR = 10;
            if (de) setThick(b, {30, 30, 15, 15, 15, 10, 10, 5, 30, 15, 15, 10});
            else setThick(b, {15, 15, 15, 15, 15, 15, 10, 6, 15, 15, 15, 10});
            addParts(d, {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_GUNNER, PA_COMMANDER, PA_AMMO, PA_FUEL}, de);
            return d;
        case 2: // half-track
            d.kind = DK_HALFTRACK;
            d.name = de ? "Sd.Kfz. 251 (MG)" : "ZiS-22 half-track (MG)";
            d.gun = 0; d.coaxMG = true; d.engine = 0;
            b.len = 5.2f; b.wid = 1.5f; b.lowH = 0.55f; b.upH = 0.7f;
            b.aUFP = 50; b.aLFP = 30; b.aSide = 20; b.aRear = 15; b.aRearL = 10;
            b.turret = TB_NONE; b.openTop = true; b.tx = 0.3f;
            setThick(b, {14.5f, 14.5f, 8, 8, 8, 8, 0, 5, 0, 0, 0, 0});
            addParts(d, {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_COMMANDER, PA_GUNNER, PA_FUEL, PA_PASSENGER, PA_PASSENGER, PA_PASSENGER,
                         PA_PASSENGER, PA_PASSENGER}, true);
            return d;
        case 3: // medium
            d.kind = DK_TANK;
            d.coaxMG = true;
            if (de) {
                d.name = "Panzer III-ish";
                d.gun = 2; d.engine = 1; d.tracks = TR_STANDARD; d.susp = SU_TORSION; d.roadWheels = 6;
                b.len = 5.4f; b.wid = 2.0f; b.lowH = 0.7f; b.upH = 0.62f;
                b.aUFP = 9; b.aLFP = 21; b.aSide = 0; b.aRear = 10; b.aRearL = 30;
                b.turret = TB_WELDED; b.tx = 0.25f; b.tLen = 2.0f; b.tWid = 1.6f; b.tH = 0.72f; b.aTF = 12; b.aTS = 25; b.aTR = 15;
                setThick(b, {50, 50, 30, 30, 30, 30, 16, 16, 50, 30, 30, 10});
                addParts(d, {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_RADIO, PA_GUNNER, PA_LOADER, PA_COMMANDER, PA_AMMO, PA_AMMO, PA_FUEL,
                             PA_FUEL, PA_RADIOSET}, true);
            } else {
                d.name = "T-34-ish";
                d.gun = 4; d.engine = 2; d.tracks = TR_WIDE; d.susp = SU_CHRISTIE; d.roadWheels = 5;
                b.len = 5.9f; b.wid = 1.95f; b.lowH = 0.75f; b.upH = 0.58f;
                b.aUFP = 60; b.aLFP = 53; b.aSide = 40; b.aRear = 47; b.aRearL = 45;
                b.turret = TB_CAST; b.tx = 0.55f; b.tLen = 2.1f; b.tWid = 1.6f; b.tH = 0.72f; b.aTF = 25; b.aTS = 30; b.aTR = 20;
                setThick(b, {45, 45, 45, 45, 40, 40, 20, 15, 52, 52, 52, 20});
                addParts(d, {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_RADIO, PA_GUNNER, PA_LOADER, PA_AMMO, PA_AMMO, PA_FUEL, PA_FUEL}, false);
            }
            return d;
        case 4: // casemate tank destroyer
            d.kind = DK_TANK;
            d.coaxMG = false;
            d.name = de ? "StuG-ish" : "SU-85-ish";
            d.gun = de ? 4 : 5; d.engine = de ? 1 : 2;
            d.tracks = de ? TR_STANDARD : TR_WIDE; d.susp = de ? SU_TORSION : SU_CHRISTIE; d.roadWheels = de ? 6 : 5;
            b.len = de ? 5.4f : 5.9f; b.wid = de ? 2.0f : 1.95f; b.lowH = 0.7f; b.upH = de ? 0.85f : 0.95f;
            b.aUFP = de ? 10 : 50; b.aLFP = de ? 21 : 53; b.aSide = de ? 10 : 20; b.aRear = 20; b.aRearL = 30;
            b.turret = TB_NONE;
            if (de) setThick(b, {80, 50, 30, 30, 30, 30, 15, 16, 0, 0, 0, 0});
            else setThick(b, {45, 45, 45, 45, 40, 40, 20, 15, 0, 0, 0, 0});
            addParts(d, {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_GUNNER, PA_LOADER, PA_COMMANDER, PA_AMMO, PA_AMMO, PA_FUEL, PA_RADIOSET}, de);
            return d;
        default: // heavy
            d.kind = DK_TANK;
            d.coaxMG = true;
            d.name = de ? "Tiger-ish" : "KV-ish";
            d.gun = 5; d.engine = 3; d.tracks = TR_WIDE; d.susp = SU_TORSION; d.roadWheels = de ? 8 : 7;
            b.len = de ? 6.3f : 6.75f; b.wid = de ? 2.6f : 2.25f; b.lowH = 0.85f; b.upH = 0.75f;
            b.aUFP = de ? 10 : 30; b.aLFP = de ? 24 : 25; b.aSide = 0; b.aRear = 8; b.aRearL = 20;
            b.turret = de ? TB_WELDED : TB_CAST; b.tx = 0.1f; b.tLen = 2.7f; b.tWid = 2.1f; b.tH = 0.85f;
            b.aTF = de ? 5 : 15; b.aTS = de ? 5 : 15; b.aTR = 5;
            if (de) setThick(b, {100, 100, 80, 60, 80, 80, 25, 25, 120, 80, 80, 25});
            else setThick(b, {75, 75, 75, 75, 60, 60, 30, 30, 100, 100, 100, 30});
            addParts(d, {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_RADIO, PA_GUNNER, PA_LOADER, PA_COMMANDER, PA_AMMO, PA_AMMO, PA_AMMO,
                         PA_FUEL, PA_FUEL, PA_RADIOSET}, de);
            return d;
    }
}

Design presetDesign(int which, Faction f) {
    // auto-arranging the interior searches a lot of positions: do it once per preset
    static Design cache[2][6];
    static bool have[2][6] = {};
    int fi = f == F_GERMANY ? 0 : 1;
    which = std::clamp(which, 0, 5);
    if (!have[fi][which]) { cache[fi][which] = buildPreset(which, f); have[fi][which] = true; }
    return cache[fi][which];
}

std::vector<Design> defaultDesigns(Faction f) {
    std::vector<Design> v;
    for (int i = 0; i <= 4; i++) v.push_back(presetDesign(i, f));
    return v;
}

// ---------------------------------------------------------------- enemy vehicles
std::vector<VPart> enemyParts(int e, Faction ef, HullShape& shape) {
    static std::vector<VPart> cache[2][E_COUNT];
    static HullShape shapes[2][E_COUNT];
    static bool done[2][E_COUNT] = {};
    int fi = ef == F_GERMANY ? 0 : 1;
    e = std::clamp(e, 0, E_COUNT - 1);
    if (!done[fi][e]) {
        done[fi][e] = true;
        Look L = enemyLook(e, ef);
        Design d;
        d.kind = DK_TANK;
        d.gun = L.gun;
        float tw = L.trackW * M_PER_TILE;
        d.tracks = tw < 0.35f ? TR_NARROW : (tw < 0.46f ? TR_STANDARD : TR_WIDE);
        if (L.kind == LK_ARMCAR) d.tracks = TR_NARROW;
        Blueprint& b = d.bp;
        b.len = L.len * M_PER_TILE;
        b.wid = std::max(1.0f, L.wid * M_PER_TILE - 2 * trackWidthM(d.tracks));
        b.lowH = std::max(0.45f, L.trackH * M_PER_TILE - BP_CLEAR);
        b.upH = std::max(0.45f, L.hullH * M_PER_TILE);
        if (L.kind == LK_ARMCAR) { b.lowH = 0.45f; b.upH = 0.6f; }
        b.aUFP = std::min(L.glacis, 60.0f); b.aLFP = 35; b.aSide = std::min(L.sideSlope, 40.0f); b.aRear = std::min(L.rearSlope, 45.0f); b.aRearL = 25;
        b.turret = TB_WELDED;
        float s = L.turretS;
        b.tLen = 1.95f * s + 0.15f; b.tWid = 1.75f * s + 0.1f; b.tH = 0.7f * s + 0.1f; b.aTF = 5; b.aTS = 5; b.aTR = 5;
        b.tx = L.turretX * b.len;
        bool de = ef == F_GERMANY;
        std::vector<int> types = {PA_TRANSMISSION, PA_ENGINE, PA_DRIVER, PA_GUNNER, PA_FUEL};
        if (e != E_ARMCAR || de) types.push_back(PA_COMMANDER);
        if (e >= E_MED1) { types.push_back(PA_RADIO); types.push_back(PA_LOADER); types.push_back(PA_AMMO); types.push_back(PA_FUEL); }
        if (e >= E_LIGHT) types.push_back(PA_AMMO);
        if (e == E_HEAVY) types.push_back(PA_AMMO);
        if (de) types.push_back(PA_RADIOSET);
        b.parts.clear();
        for (int t : types) {
            Part p; p.type = t;
            if (t == PA_TRANSMISSION) p.x = de ? 1.0f : -1.0f;
            b.parts.push_back(p);
        }
        autoLayout(d);
        HullShape sh = hullShape(d);
        fieldParts(d, sh, cache[fi][e]);
        shapes[fi][e] = sh;
    }
    shape = shapes[fi][e];
    return cache[fi][e];
}
