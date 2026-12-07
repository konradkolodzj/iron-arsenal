// Vehicle blueprints: hull / turret geometry built from plates, crew seats and modules placed inside,
// and everything derived from them (weight, mobility, armour, bill of materials, the 3D look).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "defs.h"

static float rad(float d) { return d * PI_F / 180.0f; }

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
        zc = s.tz0 + (d.bp.gunZ >= 0 ? d.bp.gunZ : s.tH * 0.45f);
        zc = std::max(s.tz0 + h * 0.5f + 0.02f, std::min(s.tz1 - h * 0.5f - 0.02f, zc));
        xf = s.tx + std::min(s.tFrontAt(zc - h * 0.5f - s.tz0), s.tFrontAt(zc + h * 0.5f - s.tz0)) - 0.03f;
    } else if (d.bp.openTop) { // pedestal mount above the open compartment, centred on the mount point
        zc = d.bp.gunZ >= 0 ? d.bp.gunZ : s.topAt(d.bp.tx) + 0.3f;
        xf = d.bp.tx + L * 0.5f;
    } else { // casemate: through the front plate
        zc = d.bp.gunZ >= 0 ? d.bp.gunZ : (s.zR > s.zF + 0.3f ? s.zF + (s.zR - s.zF) * 0.55f : s.zB + (s.zR - s.zB) * 0.6f);
        zc = std::max(s.zB + h * 0.5f + 0.02f, std::min(s.zR - h * 0.5f - 0.02f, zc));
        xf = std::min(s.frontAt(zc - h * 0.5f), s.frontAt(zc + h * 0.5f)) - 0.04f;
    }
    b[0] = xf - L; b[1] = xf; b[2] = -w * 0.5f; b[3] = w * 0.5f; b[4] = zc - h * 0.5f; b[5] = zc + h * 0.5f;
    return true;
}

// a part turns with the turret if it reaches above the turret base and stands on the turret floor
static bool partInTurretS(const Design& d, const HullShape& s, const Part& p) {
    if (!s.turret) return false;
    float b[6];
    partBox(d, p, b);
    return b[5] > s.tz0 + 0.05f && inOutline(s.tur.side, p.x - s.tx, 0.05f) && std::fabs(p.y) <= crossHalfW(s.tur.cross, 0.05f, 1);
}
bool partInTurret(const Design& d, const Part& p) {
    if (d.kind == DK_ATGUN || d.bp.turret == TB_NONE) return false;
    return partInTurretS(d, hullShape(d), p);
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
        if (open && person) {
            float top = s.topAt(x);
            if (z > top - 0.01f && z < top + 0.55f) return s.inHull(x, y, top - 0.01f);
        }
        return false;
    };
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            if (!ok(xs[i], ys[j], b[4])) return false;
            if (!ok(xt[i], yt[j], b[5])) return false;
        }
    // a box reaching from the hull into the turret must pass through the turret base
    if (s.turret && b[4] < s.tz0 - 0.02f && b[5] > s.tz0 + 0.02f && !(open && person)) {
        for (int i = 0; i < 2; i++)
            for (int j = 0; j < 2; j++)
                if (!s.inTurret(xt[i], yt[j], s.tz0)) return false;
    }
    return true;
}

static float dist3(float ax, float ay, float az, float bx, float by, float bz) {
    return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by) + (az - bz) * (az - bz));
}

static std::string partProblemS(const Design& d, const HullShape& s, const float* br, bool hasBreech, int idx) {
    const Part& p = d.bp.parts[idx];
    float b[6];
    partBox(d, p, b);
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
    bool inT = partInTurretS(d, s, p);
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
std::string partProblem(const Design& d, int idx) {
    float br[6] = {0, 0, 0, 0, 0, 0};
    bool hasBreech = breechBox(d, br);
    HullShape s;
    if (d.kind != DK_ATGUN) s = hullShape(d);
    return partProblemS(d, s, br, hasBreech, idx);
}

// ---------------------------------------------------------------- automatic placement
static float prefScore(const Design& d, const HullShape& s, int type, const Part& p, bool frontDrive) {
    float br[6] = {0, 0, 0, 0, 0, 0};
    bool hb = breechBox(d, br);
    float bx = hb ? (br[0] + br[1]) * 0.5f : s.tx, bw = hb ? (br[3] - br[2]) * 0.5f : 0.2f;
    bool inT = d.kind != DK_ATGUN && partInTurretS(d, s, p);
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
    float br[6] = {0, 0, 0, 0, 0, 0};
    bool hasBreech = breechBox(d, br);
    HullShape s;
    if (d.kind != DK_ATGUN) s = hullShape(d);
    if (d.kind == DK_ATGUN) {
        for (float x = -2.4f; x <= 0.2f; x += 0.1f)
            for (float y = -1.3f; y <= 1.31f; y += 0.1f) {
                Part& q = d.bp.parts[idx];
                q.x = x; q.y = y; q.z = 0;
                if (!partProblemS(d, s, br, hasBreech, idx).empty()) continue;
                float sc = nearGiven ? std::hypot(nearX < 1e8f ? x - nearX : 0.0f, nearY < 1e8f ? y - nearY : 0.0f)
                                     : prefScore(d, HullShape(), type, q, true);
                if (sc < best) { best = sc; bx = x; by = y; bz = 0; found = true; }
            }
    } else {
        std::vector<float> zs;
        zs.push_back(s.zB);
        if (isPerson(type)) {
            for (float k = 0.15f; k <= 0.56f; k += 0.1f) zs.push_back(s.zR + k - sz);
            if (s.turret && std::fabs(s.tz0 - s.zR) > 0.05f)
                for (float k = 0.15f; k <= 0.56f; k += 0.1f) zs.push_back(s.tz0 + k - sz);
        } else {
            zs.push_back(s.zB + 0.3f);
            zs.push_back(s.zF);
            if (s.turret) zs.push_back(s.tz0 + 0.03f);
        }
        float step = 0.1f;
        for (float z : zs) {
            if (z < s.zB - 0.001f) continue;
            for (float x = std::floor(s.x0 * 10) / 10; x <= s.x1 + 0.001f; x += step)
                for (float y = -s.W * 0.5f; y <= s.W * 0.5f + 0.001f; y += step) {
                    Part& q = d.bp.parts[idx];
                    q.x = x; q.y = std::fabs(y) < 0.01f ? 0.0f : y; q.z = z;
                    if (!partProblemS(d, s, br, hasBreech, idx).empty()) continue;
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

// ---------------------------------------------------------------- AT gun shield (vehicles use free-form plates)
bool plateExists(const Design& d, int pl) { return d.kind == DK_ATGUN && pl == PL_TF; }
float plateSlope(const Design& d, int pl) { return d.kind == DK_ATGUN && pl == PL_TF ? d.shieldA : 90.0f; }
void setPlateSlope(Design& d, int pl, float deg) {
    if (d.kind == DK_ATGUN && pl == PL_TF) d.shieldA = std::clamp(deg, 0.0f, 45.0f);
}
float plateArea(const Design& d, int pl) {
    if (!plateExists(d, pl)) return 0;
    return d.shieldW * d.shieldH / std::cos(rad(d.shieldA));
}

// ---------------------------------------------------------------- stats
static void fieldParts(const Design& d, const HullShape& s, std::vector<VPart>& out) {
    out.clear();
    for (auto& p : d.bp.parts) {
        float b[6];
        partBox(d, p, b);
        VPart v;
        v.type = p.type;
        v.turret = partInTurretS(d, s, p);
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
    // ---- the outlines
    if (!outlineSimple(sh.hull.side)) err("The hull outline crosses itself");
    if (sh.turret && !outlineSimple(sh.tur.side)) err("The turret outline crosses itself");
    if (sh.zB < 0.25f) err("The belly scrapes the ground (keep it 0.25 m up)");
    if (!ht && sh.zB > sh.zF - 0.15f) err("The hull sits above the tracks (lower the belly or raise the tracks)");
    if (sh.x1 - sh.x0 > 9.5f) err("Hull longer than 9.5 m");
    if (sh.W > 3.8f) err("Wider than 3.8 m: too wide for the railway");
    if (sh.zR > 3.2f || (sh.turret && sh.tz1 > 3.6f)) err("Too tall");

    // ---- running gear
    int style = std::clamp(d.wheelStyle, 0, 3), susp = std::clamp(d.susp, 0, 2);
    int nW = ht ? 5 : d.roadWheels;
    std::vector<float> wx;
    float wr = wheelRadius(style, sh.zF);
    if (!ht) {
        if (nW < 2 || nW > 12) err("Road wheels must be 2..12 per side");
        wheelPositions(d, sh, wx);
        std::sort(wx.begin(), wx.end());
        bool out = false, lap = false;
        for (size_t i = 0; i < wx.size(); i++) {
            if (wx[i] - wr < sh.xT - 0.25f || wx[i] + wr > sh.xN + 0.25f) out = true;
            if (i > 0 && wx[i] - wx[i - 1] < (style == WS_INTERLEAVED ? wr * 0.95f : 2 * wr * 0.97f)) lap = true;
        }
        if (out) err("A road wheel sticks out of the track run");
        if (lap) err(style == WS_INTERLEAVED ? "Road wheels too close even interleaved" : "Road wheels overlap (space them out, pick smaller wheels or interleave them)");
    }

    // ---- parts
    int nDriver = 0, nGunner = 0, nLoader = 0, nCmd = 0, nRadio = 0, nPax = 0, nEngine = 0, nTrans = 0, nFuel = 0, nAmmo = 0, nSet = 0;
    bool cmdInTurret = false, readyRack = false;
    float partMass = 0;
    float brk[6] = {0, 0, 0, 0, 0, 0};
    bool hasBreech = breechBox(d, brk);
    for (int i = 0; i < (int)bp.parts.size(); i++) {
        const Part& p = bp.parts[i];
        switch (p.type) {
            case PA_DRIVER: nDriver++; break;
            case PA_GUNNER: nGunner++; break;
            case PA_LOADER: nLoader++; break;
            case PA_COMMANDER: nCmd++; if (partInTurretS(d, sh, p)) cmdInTurret = true; break;
            case PA_RADIO: nRadio++; break;
            case PA_PASSENGER: nPax++; break;
            case PA_ENGINE: nEngine++; break;
            case PA_TRANSMISSION: nTrans++; break;
            case PA_FUEL: nFuel++; break;
            case PA_AMMO: nAmmo++; if (partInTurretS(d, sh, p)) readyRack = true; break;
            case PA_RADIOSET: nSet++; break;
            default: break;
        }
        partMass += p.type == PA_ENGINE ? ENGINES[e].mass : PARTS[p.type].mass;
        std::string why = partProblemS(d, sh, brk, hasBreech, i);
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
        // the ring sits on the roof: inside it, and level
        bool inside = true, level = true;
        for (int k = 0; k < 16; k++) {
            float a = k * 2 * PI_F / 16, x = sh.tx + std::cos(a) * sh.ring * 0.5f, y = std::sin(a) * sh.ring * 0.5f;
            if (!sh.inHull(x, y, sh.tz0 - 0.03f)) inside = false;
            if (std::fabs(sh.topAt(x) - sh.tz0) > 0.04f) level = false;
        }
        if (!inside) err("Turret ring overhangs the hull roof");
        else if (!level) err("The turret ring must sit on a level part of the roof");
    }

    // ---- plates: mass, and the work of cutting and welding them
    std::vector<PlateGeo> HP, TP;
    bodyPlates(sh.hull, bp.openTop, sh.zR, HP);
    if (sh.turret) bodyPlates(sh.tur, false, 0, TP);
    float hullPl = 0, turPl = 0, hullWork = 0, turWork = 0, slopeSum = 0, slopeCost = 0;
    int nPlates = 0, nSloped = 0;
    for (int body = 0; body < 2; body++)
        for (auto& g : body == 0 ? HP : TP) {
            if (g.open || g.t <= 0) continue;
            int cnt = g.prof == 1 ? 2 : 1;
            float m = g.area * cnt * g.t * 0.00785f;
            float w = plateWork(g.slope);
            float work = m * (1 + 2.0f * w) + cnt * (0.15f + 0.5f * w);
            if (body == 0) { hullPl += m; hullWork += work; }
            else { turPl += m; turWork += sh.cast ? m : work; }
            if (body == 0 || !sh.cast) {
                nPlates += cnt;
                if (w > 0.25f) nSloped += cnt;
                slopeSum += w * cnt;
                slopeCost += w * cnt * (1 + 0.5f * g.area); // big sloped plates: long bevels, long angled welds
            }
        }
    s.plateMass = hullPl;
    s.turretMass = turPl;
    s.nPlates = nPlates;
    s.nSloped = nSloped;
    s.slopeWork = slopeCost;
    // inside volume (for the fittings' weight)
    float vol = 0;
    {
        std::vector<float> us;
        const int N = 16;
        float dz = (sh.zR - sh.zB) / N;
        for (int k = 0; k < N; k++) {
            float z = sh.zB + (k + 0.5f) * dz;
            outlineSpans(sh.hull.side, z, us);
            float l = 0;
            for (size_t q = 0; q + 1 < us.size(); q += 2) l += us[q + 1] - us[q];
            vol += l * 2 * sh.halfWAt(z) * dz;
        }
    }
    float run = std::max(1.0f, sh.xN - sh.xT);
    float gear;
    if (ht) gear = 1.7f;
    else {
        static const float wheelM[4] = {0.12f, 0.26f, 0.17f, 0.2f}; // bogie pair wheel, big Christie, plain, interleaved
        static const float springM[3] = {0.01f, 0.04f, 0.03f};
        gear = 0.55f * sh.trackW * run * 2 + nW * 2 * (wheelM[style] + springM[susp]) + d.rollers * 2 * 0.03f;
    }
    s.weight = hullPl + turPl + gear + partMass + GUN_WEIGHT[gun] + 0.5f + 0.03f * vol + (sh.turret ? 0.3f : 0.0f);
    if (s.weight > 14 && !t.medium) err("Over 14 t: needs the medium chassis tech (survive more attacks)");
    if (s.weight > 32 && !t.heavy) err("Over 32 t: needs the heavy chassis tech");
    if (s.weight > 75) err("Too heavy (max 75 t)");
    if (ht && s.weight > 12) err("Too heavy for half-track running gear (max 12 t)");

    // ---- mobility
    s.power = ENGINES[e].hp;
    float pw = s.power / std::max(0.5f, s.weight);
    s.wheels = nW;
    if (ht) {
        s.speed = 0.07f * pw;
        if (s.weight > 9.5f) { s.speed *= 9.5f / s.weight; note("Heavy for a half-track: slow"); }
    } else {
        static const float suspK[3] = {1.0f, 1.15f, 1.08f};
        s.speed = 0.06f * pw * suspK[susp];
        float contact = run * 0.82f;
        s.pressure = s.weight * 1000.0f / (2 * sh.trackW * 100 * contact * 100);
        if (s.pressure > 1.05f) {
            s.speed *= std::max(0.5f, 1.05f / s.pressure);
            note("High ground pressure: the tracks sink (wider tracks or a longer hull)");
        }
        // every road wheel carries its share: more (or bigger) wheels ride smoother and faster over rough ground
        static const float cap[3] = {1.5f, 2.8f, 3.6f};
        static const float capW[4] = {0.8f, 1.2f, 1.0f, 1.1f};
        float capacity = 2 * nW * cap[susp] * capW[style];
        s.suspLoad = s.weight / std::max(0.1f, capacity);
        s.rideK = std::clamp(1.12f - 0.22f * s.suspLoad, 0.8f, 1.1f);
        if (s.suspLoad > 1) {
            s.rideK *= std::max(0.5f, 1 / s.suspLoad);
            note("Overloaded suspension: slow (more road wheels, bigger wheels or stronger springs)");
        }
        s.speed *= s.rideK;
        if (d.rollers == 0 && (style == WS_BOGIE || style == WS_TORSION)) {
            s.speed *= 0.92f;
            note("Small road wheels without return rollers: the track sags and slaps (-8% speed)");
        }
        static const float suspAcc[3] = {0.0f, 0.02f, 0.04f};
        s.moveAcc = std::clamp(0.64f - 0.14f * s.suspLoad + suspAcc[susp] + std::min(0.06f, 0.01f * (nW - 4)), 0.35f, 0.72f);
    }
    s.speed = std::clamp(s.speed, 0.12f, 1.6f);
    s.turnRate = std::clamp(1.75f - 0.022f * s.weight, 0.5f, 1.6f);
    s.casemate = !sh.turret;
    if (sh.turret) s.traverse = std::clamp(1.9f - 0.12f * turPl - 0.08f * gun, 0.3f, 1.8f);
    else if (bp.openTop) s.traverse = gun >= 2 ? 0.0f : 2.0f;
    else s.traverse = 0;
    if (!sh.turret && bp.openTop && gun < 2) s.casemate = false; // MG on a ring mount
    s.hp = 80 + s.weight * 6;
    float side = std::fabs(outlineArea(sh.hull.side)) + (sh.turret ? std::fabs(outlineArea(sh.tur.side)) : 0.0f);
    s.size = std::clamp(0.35f + 0.09f * side, 0.5f, 1.45f);
    s.crew = crew;
    s.passengers = nPax;
    s.bowMG = nRadio > 0;
    s.reloadK = (nLoader == 0 && gun >= 2) ? 1.7f : 1.0f;
    if (readyRack) s.reloadK *= 0.85f;
    s.accK = (nSet > 0 ? 1.08f : 1.0f) * (nCmd > 0 ? 1.0f : 0.9f);
    s.scanK = nCmd == 0 ? 1.6f : ((sh.turret && !cmdInTurret) ? 1.25f : 1.0f);

    // ---- armour: every plate on its own
    ArmorSet& A = s.arm;
    auto faces = std::make_shared<std::vector<ArmorFace>>();
    buildArmorFaces(d, sh, *faces);
    A.faces = faces;
    A.openTop = bp.openTop;
    A.turret = sh.turret;
    static const float wheelArm[4] = {14, 24, 18, 30};
    A.wheelArmor = ht ? 10.0f : wheelArm[style];
    A.wheelCover = ht ? 0.3f : std::clamp(nW * 2 * wr * (style == WS_INTERLEAVED ? 1.25f : 1.0f) / run, 0.0f, 0.95f);
    // the plate a shell from each direction is most likely to meet, and the protection overall
    auto faceZ = [](const ArmorFace& f) {
        float z = 0;
        for (size_t i = 2; i < f.tri.size(); i += 3) z += f.tri[i];
        return f.tri.empty() ? 0.0f : z / (f.tri.size() / 3);
    };
    auto pick = [&](float dx, float dy, int part, Plate& out) { // part 0 upper hull, 1 lower hull, 2 turret
        float best = 0;
        for (auto& f : *faces) {
            if (f.turret != (part == 2)) continue;
            if (part < 2 && (faceZ(f) >= sh.zF - 0.02f) != (part == 0)) continue;
            float c = -(f.nx * dx + f.ny * dy);
            if (c <= 0.02f || f.area * c <= best) continue;
            best = f.area * c;
            out = Plate{f.t, std::acos(std::min(1.0f, c)) * 180 / PI_F};
        }
        return best;
    };
    const float dirs[3][2] = {{-1, 0}, {0, -1}, {1, 0}}; // shells travelling from the front, the left side, the rear
    Plate* up[3] = {&A.hf, &A.hs, &A.hr};
    Plate* lo[3] = {&A.hfl, &A.hsl, &A.hrl};
    Plate* tu[3] = {&A.tf, &A.ts, &A.tr};
    float* ar[3] = {A.aF, A.aS, A.aR};
    for (int k = 0; k < 3; k++) {
        ar[k][0] = pick(dirs[k][0], dirs[k][1], 0, *up[k]);
        ar[k][1] = pick(dirs[k][0], dirs[k][1], 1, *lo[k]);
        if (ar[k][0] <= 0) *up[k] = *lo[k];
        if (ar[k][1] <= 0) *lo[k] = *up[k];
        ar[k][2] = sh.turret ? pick(dirs[k][0], dirs[k][1], 2, *tu[k]) : 0.0f;
        if (!sh.turret) *tu[k] = *up[k];
    }
    {
        float wsum = 0, los = 0, minSide = 1e9f, sideTot = 0;
        for (auto& f : *faces) {
            float c = f.nx; // seen from ahead
            if (c > 0.02f) { wsum += f.area * c; los += f.area * c * f.t / std::max(0.1f, c); }
            float cs = f.ny;
            if (cs > 0.02f) sideTot += f.area * cs;
        }
        for (auto& f : *faces) {
            float cs = f.ny;
            if (cs > 0.02f && f.area * cs >= 0.08f * sideTot) minSide = std::min(minSide, (f.t + (f.low ? 8.0f : 0.0f)) / std::max(0.1f, cs));
        }
        s.armorF = wsum > 0 ? los / wsum : 0;
        s.armorS = minSide < 1e8f ? minSide : 0;
    }
    if (A.hf.a >= 45) note("Steep front plate: many hits will ricochet");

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

    // ---- bill of materials: sloped plates need bevelled edges, angled joints and bending (more hull sections)
    b[I_HULL] = std::max(2, (int)std::lround(1 + 0.8f * hullWork));
    if (sh.turret) {
        if (sh.cast) b[I_CASTING] = std::max(1, (int)std::lround(turPl / 1.6f));
        else b[I_PLATE] = std::max(2, (int)std::lround(turWork * 1.9f));
    }
    if (ht) { b[I_TRACK] = 4; b[I_WHEEL] = 2 + 6; }
    else {
        b[I_TRACK] = (int)std::ceil(run * sh.trackW * 2 * 2.2f);
        b[I_WHEEL] = (int)std::lround(nW * 2 * (style == WS_CHRISTIE ? 1.5f : 1.0f)) + d.rollers;
    }
    b[I_ENGINE] = ENGINES[e].engines;
    int springs = ht ? 0 : (susp == SU_LEAF ? nW / 4 : (nW + 2) / 3);
    b[I_MECH] = 2 + (sh.turret ? 1 : 0) + springs + (gun > 0 ? 1 : 0) + nSet;
    if (gun > 0) b[gunItem(gun)] += 1;
    int mgs = (gun == 0 ? 1 : 0) + (d.coaxMG && gun > 0 ? 1 : 0) + (nRadio > 0 ? 1 : 0);
    b[I_MG] = mgs;
    b[I_RIFLE] = nPax;
    int extra = std::max(0, nPlates - 18); // every plate past a plain box hull and turret: more cutting and welding
    s.buildTime = 15 + s.weight * 1.3f + 2.0f * slopeCost + 0.5f * extra;
    s.moneyCost = (int)(60 + s.weight * 7 + 6 * slopeCost + 2 * extra);
    if (slopeSum > 0.5f) {
        char buf[128];
        snprintf(buf, sizeof buf, "%d of %d plates sloped: bevelled and bent (+%d s to build, +%d %s)", nSloped, nPlates,
                 (int)(2.0f * slopeCost), (int)(6 * slopeCost), currencyName(f));
        note(buf);
    }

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
    float len = std::max(0.5f, s.x1 - s.x0);
    L.len = len * T;
    L.wid = s.W * T;
    L.trackW = s.trackW * T;
    L.trackH = s.zF * T;
    L.hullH = std::max(0.05f, s.zR - s.zF) * T;
    L.superstructure = true;
    L.mesh = buildBodyMesh(d, s);
    L.turretX = bp.tx / len;
    if (d.kind == DK_HALFTRACK) {
        L.kind = LK_HALFTRACK;
        L.paint = de ? (gun >= 3 ? PT_DUNKELGELB : PT_GREY) : PT_GREEN;
        L.muzzleBrake = de && gun >= 4;
        seats(true);
        return L;
    }
    L.wheels = std::clamp(d.roadWheels, 1, 16);
    L.wheelStyle = std::clamp(d.wheelStyle, 0, 3);
    L.rollers = std::clamp(d.rollers, 0, 6);
    L.returnRollers = L.rollers > 0;
    {
        std::vector<float> wx;
        wheelPositions(d, s, wx);
        L.nwx = std::min(16, (int)wx.size());
        for (int i = 0; i < L.nwx; i++) L.wx[i] = wx[i] * T;
    }
    if (!s.turret) { L.turret = TS_NONE; L.casemate = true; }
    else {
        L.turret = bp.turret == TB_CAST ? TS_BP_CAST : TS_BP_WELDED;
        L.tLen = (s.tx1 - s.tx0) * T; L.tWid = 2 * s.tw * T; L.tH = s.tH * T;
        L.turretS = 2 * s.tw / 1.75f;
    }
    L.cupola = false;
    for (auto& p : bp.parts) if (p.type == PA_COMMANDER && partInTurretS(d, s, p)) L.cupola = true;
    L.muzzleBrake = de ? gun >= 4 : gun >= 5;
    float wgt = len * s.W;
    L.paint = de ? ((wgt < 11 && gun < 4) ? PT_GREY : PT_DUNKELGELB) : PT_GREEN;
    seats(false);
    return L;
}


// ---------------------------------------------------------------- presets
// outlines, wheels and rollers from the simple numbers of a preset
static void finishShape(Design& d) {
    shapeFromParams(d.bp, d.kind == DK_HALFTRACK ? 0.28f : trackWidthM(d.tracks));
    if (d.susp == SU_LEAF) d.wheelStyle = WS_BOGIE;
    else if (d.susp == SU_CHRISTIE) d.wheelStyle = WS_CHRISTIE;
    else d.wheelStyle = (d.bp.len > 5.8f && d.roadWheels >= 7) ? WS_INTERLEAVED : WS_TORSION;
    d.rollers = d.wheelStyle == WS_BOGIE ? 4 : (d.wheelStyle == WS_TORSION ? 3 : 0);
    d.wheelX.clear();
}
static void addParts(Design& d, std::initializer_list<int> types, bool frontDrive) {
    finishShape(d);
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
        shapeFromParams(b, trackWidthM(d.tracks));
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
