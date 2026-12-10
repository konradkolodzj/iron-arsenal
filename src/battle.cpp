// Real-time combat on the front line.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

#include "game.h"
#include "lang.h"

static float angDiff(float a, float b) {
    float d = std::fmod(b - a + PI_F, 2 * PI_F);
    if (d < 0) d += 2 * PI_F;
    return d - PI_F;
}
static float rotateToward(float a, float target, float maxStep) {
    float d = angDiff(a, target);
    if (std::fabs(d) <= maxStep) return target;
    return a + (d > 0 ? maxStep : -maxStep);
}
static float hash01(int a, int b) {
    unsigned h = (unsigned)(a * 374761393 + b * 668265263 + 977);
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
static bool inTrench(const Game& g, float x, float y) {
    int i = g.at((int)x, (int)y);
    return i >= 0 && g.buildings[i].type == B_TRENCH;
}
// how fast a squad moves for the way it goes: crawling, crouched, upright or sprinting
static float stanceSpeed(const Unit& u) {
    if (u.kind != UK_INF) return 1.0f;
    if (u.stance == ST_PRONE) return 0.3f;
    if (u.stance == ST_CROUCH) return 0.65f;
    if (u.running || (u.dc && u.dcSprint)) return 1.6f;
    return 1.0f;
}

Unit& Game::spawnPlayerInfantry(int what, int s) {
    Unit u;
    u.id = nextUnitId++;
    u.team = s;
    u.kind = UK_INF;
    bool de = sd[s].faction == F_GERMANY;
    if (what == 0) {
        u.name = de ? tr("Grenadier squad") : tr("Rifle squad");
        u.men = u.maxMen = 5; u.w1 = W_RIFLE; u.size = 0.8f;
    } else if (what == 1) {
        u.name = de ? tr("MG 34 team") : tr("DP-27 MG team");
        u.men = u.maxMen = 3; u.w1 = W_MG; u.size = 0.7f;
    } else {
        u.name = de ? tr("PzB 39 AT team") : tr("PTRD AT team");
        u.men = u.maxMen = 2; u.w1 = W_ATRIFLE; u.w2 = W_RIFLE; u.size = 0.6f;
    }
    u.hp = u.maxHp = u.men * 10.0f;
    u.speed = 0.6f;
    // (worked out as the side sees the map: the HQ door to the east, the rows behind the rally point to the west)
    u.x = sideX(s, HQ_X + 3.6f);
    u.y = sideY(s, HQ_Y + 1.5f + frand(rng, -1, 1));
    u.facing = u.turret = sideFacing(s);
    u.hasMove = true;
    // each squad gets its own place around the rally point (5 abreast, rows behind), so they don't bunch up
    int k = 0;
    for (auto& o : units) if (o.alive && o.team == s && o.kind == UK_INF) k++;
    float rx = sideX(s, sd[s].rallyX), ry = sideY(s, sd[s].rallyY);
    u.mx = sideX(s, std::clamp(rx - (k / 5 % 4) * 2.0f + frand(rng, -0.4f, 0.4f), 0.5f, MAP_W - 0.5f));
    u.my = sideY(s, std::clamp(ry + (k % 5 - 2) * 3.4f + frand(rng, -0.5f, 0.5f), 0.5f, MAP_H - 0.5f));
    units.push_back(u);
    return units.back();
}

Unit& Game::spawnSquad(const SquadDesign& sd, int s) {
    Unit& u = spawnPlayerInfantry(0, s); // its place at the rally point, its pace
    u.name = sd.name;
    u.designed = true;
    u.men = u.maxMen = std::max(1, (int)sd.men.size());
    u.hp = u.maxHp = u.men * 10.0f;
    u.size = std::clamp(0.45f + 0.07f * u.men, 0.5f, 1.0f);
    u.troops.clear();
    float ca = std::cos(u.facing), sa = std::sin(u.facing);
    for (int i = 0; i < (int)sd.men.size(); i++) {
        const SquadMan& m = sd.men[i];
        Soldier s;
        s.weapon = m.weapon;
        s.slot = true; s.sx = m.x; s.sy = m.y;
        s.x = u.x + m.x * ca - m.y * sa; s.y = u.y + m.x * sa + m.y * ca;
        s.facing = u.facing;
        s.phase = hash01(u.id, i) * 6;
        u.troops.push_back(s);
    }
    refreshSquadWeapons(u);
    return u;
}

void Game::refreshSquadWeapons(Unit& u) {
    if (!u.designed || u.troops.empty()) return;
    int n[4] = {};
    for (auto& m : u.troops) n[std::clamp(m.weapon, 0, 3)]++;
    WeaponId list[3] = {W_NONE, W_NONE, W_NONE};
    int k = 0;
    for (WeaponId w : {W_ATRIFLE, W_MG, W_RIFLE}) if (n[w] > 0) list[k++] = w;
    u.w1 = list[0]; u.w2 = list[1]; u.w3 = list[2];
}

float Game::infScale(const Unit& u, WeaponId w) const {
    if (u.kind != UK_INF || u.maxMen <= 0) return 1.0f;
    if (!u.designed) return (float)u.men / u.maxMen;
    int n = 0;
    for (auto& m : u.troops) n += m.weapon == w;
    if (w == W_RIFLE) return n / 5.0f; // a rifle volley is reckoned for five men
    if (w == W_MG) return (float)n;    // every machine gun fires its own stream
    return 1.0f;                       // AT rifles fire a shot each
}

void Game::spawnVehicle(const Design& d, float x, float y, int side) {
    Side& S = sd[side];
    DesignStats s = computeStats(d, S.tech, S.faction);
    Unit u;
    u.id = nextUnitId++;
    u.team = side;
    u.name = d.name;
    u.kind = d.kind == DK_ATGUN ? UK_ATGUN : UK_VEHICLE;
    u.dk = d.kind;
    u.x = x; u.y = y;
    u.hp = u.maxHp = s.hp;
    u.armorF = s.armorF; u.armorS = s.armorS;
    u.arm = s.arm;
    u.look = s.look;
    u.speed = s.speed;
    u.turnRate = s.turnRate;
    u.traverse = s.traverse;
    u.casemate = s.casemate;
    u.hasTurret = !s.casemate;
    u.size = s.size;
    u.chassis = s.weight < 14 ? CH_LIGHT : (s.weight < 32 ? CH_MEDIUM : CH_HEAVY);
    u.gunTier = d.gun;
    u.turretType = s.shape.turret ? (s.shape.cast ? TU_MED_CAST : TU_MED_WELDED) : TU_NONE;
    if (d.kind == DK_ATGUN) { u.w1 = gunWeapon(std::max(1, d.gun)); u.w2 = W_NONE; }
    else {
        u.w1 = d.gun > 0 ? gunWeapon(d.gun) : (s.mgs > 0 ? W_MG : W_NONE);
        u.w2 = d.gun > 0 && s.mgs > 0 ? W_MG : W_NONE;
        u.twinMG = d.gun > 0 && s.mgs >= 2;
    }
    u.mgParts = d.kind == DK_ATGUN ? 0 : s.mgParts;
    u.wheeled = s.wheeled;
    u.men = u.maxMen = s.crew;
    u.reloadK = s.reloadK; u.accK = s.accK; u.scanK = s.scanK;
    u.cover = s.cover;
    u.wheels = d.kind == DK_TANK ? s.wheels : 0;
    u.moveAcc = s.moveAcc;
    if (u.kind == UK_VEHICLE) {
        u.parts = s.parts;
        u.shape = s.shape;
        u.hasShape = true;
        u.crewTotal = s.crew;
        u.cargo = s.passengers;
        refreshCrew(u);
    }
    if (u.kind == UK_ATGUN) {
        if (S.trucksUsed < S.trucks) { S.trucksUsed++; u.towed = true; u.speed = 1.1f; }
        else u.speed = 0.25f;
    }
    u.facing = sideFacing(side);
    u.turret = u.facing;
    u.hasMove = true;
    u.mx = sideX(side, sideX(side, S.rallyX) + frand(rng, -1.5f, 2.5f));
    u.my = sideY(side, sideY(side, S.rallyY) + frand(rng, -3.0f, 3.0f));
    units.push_back(u);
}

void Game::spawnEnemy(int type, int waveNum) {
    const EnemyDef& e = ENEMIES[type];
    Unit u;
    u.id = nextUnitId++;
    u.team = 1;
    u.enemyType = type;
    u.wave = waveNum;
    const Faction enemyFaction = sd[1].faction;
    u.name = enemyName(type, enemyFaction);
    u.kind = e.vehicle ? UK_VEHICLE : UK_INF;
    u.men = u.maxMen = e.men;
    u.hp = u.maxHp = e.hp;
    if (e.vehicle) {
        u.arm = enemyArmor(type, enemyFaction);
        u.look = enemyLook(type, enemyFaction);
        u.armorF = losThickness(u.arm.hf);
        u.armorS = losThickness(u.arm.hs);
        u.parts = enemyParts(type, enemyFaction, u.shape);
        u.hasShape = true;
        for (auto& p : u.parts) if (isCrew(p.type)) u.crewTotal++;
        u.gunTier = e.w1 >= W_GUN1 ? e.w1 - W_GUN1 + 1 : 0;
        refreshCrew(u);
    }
    u.speed = e.speed;
    u.w1 = e.w1; u.w2 = e.w2;
    u.chassis = e.chassis;
    u.hasTurret = e.turret;
    u.size = e.size;
    u.turnRate = 1.2f;
    u.traverse = 1.4f;
    u.dk = type == E_ARMCAR ? DK_HALFTRACK : DK_TANK;
    u.gunTier = e.w1 >= W_GUN1 ? e.w1 - W_GUN1 + 1 : 0;
    u.turretType = e.chassis == 0 ? TU_SMALL : (e.chassis == 1 ? TU_MED_CAST : TU_LARGE_CAST);
    u.x = MAP_W - 0.3f - frand(rng, 0, 1.5f);
    u.y = frand(rng, 3, MAP_H - 3);
    u.facing = PI_F;
    u.turret = PI_F;
    units.push_back(u);
}

int g_armourHits[2][3] = {}; // [shooter team][pen, ricochet, no pen] - balance statistics
int g_moduleHits[2][4] = {}; // [shooter team][crew killed, ammo detonations, fires, immobilised]

// crew efficiency and mobility from who is still alive
void Game::refreshCrew(Unit& u) {
    if (!u.hasShape) return;
    bool drv = false, gnr = false, ldr = false, cmd = false, cmdTurret = false, set = false, ready = false, eng = false, trans = false;
    int alive = 0;
    for (auto& p : u.parts) {
        if (p.dead) continue;
        switch (p.type) {
            case PA_DRIVER: drv = true; break;
            case PA_GUNNER: gnr = true; break;
            case PA_LOADER: ldr = true; break;
            case PA_COMMANDER: cmd = true; cmdTurret = cmdTurret || p.turret; break;
            case PA_RADIOSET: set = true; break;
            case PA_AMMO: if (p.turret) ready = true; break;
            case PA_ENGINE: eng = true; break;
            case PA_TRANSMISSION: trans = true; break;
            default: break;
        }
        if (isCrew(p.type)) alive++;
    }
    u.crewAlive = alive;
    u.immobile = !drv || !eng || !trans || u.trackOut;
    u.gunOut = !gnr;
    u.reloadK = (!ldr && u.gunTier >= 2) ? 1.7f : 1.0f;
    if (ready) u.reloadK *= 0.85f;
    if (u.mgParts > 0) {
        // placed machine guns: each one that is intact and has a living crewman within reach fires
        auto hx = [&](const VPart& p, float x) { return x + (p.turret ? u.shape.tx : 0.0f); };
        std::vector<bool> busy(u.parts.size(), false);
        int manned = 0;
        for (auto& m : u.parts) {
            if (m.type != PA_MG || m.dead) continue;
            for (size_t c = 0; c < u.parts.size(); c++) {
                const VPart& q = u.parts[c];
                if (busy[c] || q.dead || !isCrew(q.type)) continue;
                float dx = std::max({hx(m, m.x0) - hx(q, q.x1), hx(q, q.x0) - hx(m, m.x1), 0.0f});
                float dy = std::max({m.y0 - q.y1, q.y0 - m.y1, 0.0f}), dz = std::max({m.z0 - q.z1, q.z0 - m.z1, 0.0f});
                if (dx * dx + dy * dy + dz * dz > 0.3f * 0.3f) continue;
                busy[c] = true;
                manned++;
                break;
            }
        }
        if (u.gunTier > 0) { u.w2 = manned > 0 ? W_MG : W_NONE; u.twinMG = manned >= 2; }
        else {
            u.gunOut = manned == 0;
            u.reloadK = manned >= 3 ? 0.45f : (manned == 2 ? 0.6f : 1.0f); // several MGs: a denser stream of fire
        }
    }
    u.accK = (set ? 1.08f : 1.0f) * (cmd ? 1.0f : 0.9f);
    u.scanK = !cmd ? 1.6f : ((u.shape.turret && !cmdTurret) ? 1.25f : 1.0f);
}

// a crewman is hit: someone else takes over the vital seats (driver, gunner) after a moment
void Game::crewCasualty(Unit& t, int idx) {
    VPart& p = t.parts[idx];
    p.dead = true;
    if (p.type == PA_DRIVER || p.type == PA_GUNNER) {
        static const int prefDrv[] = {PA_RADIO, PA_LOADER, PA_COMMANDER};
        static const int prefGnr[] = {PA_COMMANDER, PA_LOADER, PA_RADIO};
        const int* pref = p.type == PA_DRIVER ? prefDrv : prefGnr;
        for (int k = 0; k < 3; k++) {
            bool done = false;
            for (auto& q : t.parts)
                if (!q.dead && q.type == pref[k]) {
                    q.type = p.type;
                    t.stunT = std::max(t.stunT, 4.0f);
                    done = true;
                    break;
                }
            if (done) break;
        }
    }
    refreshCrew(t);
}

// why: English (N_ at the call; "Ammo ..." makes the bigger blast), shown translated
void Game::killUnit(Unit& t, const std::string& why) {
    if (!t.alive) return;
    t.hp = 0;
    t.alive = false;
    if (t.kind == UK_INF) {
        int fac = sd[t.team].faction;
        for (auto& m : t.troops) fallen.push_back({m.x, m.y, m.facing + hash01(t.id, (int)fallen.size()) * 2 - 1, 0, fac, t.designed && m.weapon ? (WeaponId)m.weapon : t.w1});
        t.troops.clear();
    }
    if (t.kind != UK_INF) wrecks.push_back({t.look, t.x, t.y, t.facing, t.turret, 0});
    if (t.kind == UK_VEHICLE) {
        bool ammo = why.find("mmo") != std::string::npos;
        booms.push_back({t.x, t.y, ammo ? 1.3f : 0.9f, ammo ? 2.6f : 1.6f});
        ftexts.push_back({t.x, t.y, 2.0f, tr(why), Color(1, 0.4f, 0.2f)});
        int ti = (int)t.y * MAP_W + (int)t.x;
        if (ti >= 0 && ti < (int)decor.size()) decor[ti] = 3; // wreck scorch
    } else {
        ftexts.push_back({t.x, t.y, 1.6f, t.kind == UK_ATGUN ? tr("Gun knocked out") : tr("Squad lost"), Color(1, 0.5f, 0.4f)});
    }
    if (t.towed) sd[t.team].trucksUsed = std::max(0, sd[t.team].trucksUsed - 1);
    if (t.team == 0 || versus) notify(t.team, t.cargo > 0 ? trf("%s lost with its passengers.", t.name.c_str()) : trf("%s lost.", t.name.c_str()), Color(1, 0.55f, 0.45f));
}

static float boxDist(const VPart& b, float x, float y, float z) {
    float dx = std::max({b.x0 - x, 0.0f, x - b.x1});
    float dy = std::max({b.y0 - y, 0.0f, y - b.y1});
    float dz = std::max({b.z0 - z, 0.0f, z - b.z1});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// which parts a shell (and its spall / burst) passes through; entry point and direction in the hull frame
static void shellPath(const Unit& t, float ex, float ey, float ez, float dx, float dy, float dz, float len, float radius,
                      float burstAt, float burstR, std::vector<int>& hits) {
    float rel = t.turret - t.facing;
    float c = std::cos(-rel), s = std::sin(-rel);
    for (int i = 0; i < (int)t.parts.size(); i++) {
        const VPart& p = t.parts[i];
        if (p.dead) continue;
        auto local = [&](float x, float y, float z, float& qx, float& qy, float& qz) {
            if (!p.turret) { qx = x; qy = y; qz = z; return; }
            float rx = x - t.shape.tx, ry = y;
            qx = rx * c - ry * s; qy = rx * s + ry * c; qz = z;
        };
        bool hit = false;
        for (float k = 0; k <= len && !hit; k += 0.07f) {
            float qx, qy, qz;
            local(ex + dx * k, ey + dy * k, ez + dz * k, qx, qy, qz);
            if (boxDist(p, qx, qy, qz) <= radius) hit = true;
        }
        if (!hit && burstR > 0) {
            float qx, qy, qz;
            local(ex + dx * burstAt, ey + dy * burstAt, ez + dz * burstAt, qx, qy, qz);
            if (boxDist(p, qx, qy, qz) <= burstR) hit = true;
        }
        if (hit) hits.push_back(i);
    }
}

void Game::damageUnit(Unit& t, const Unit& src, WeaponId w, bool he) {
    Weapon Wsel = WEAPONS[w];
    if (he) { // a high-explosive shell on armour: only thin plates give way, and it does less inside
        Wsel.pen = Wsel.caliber * 0.2f;
        Wsel.penLoss = 0;
        Wsel.shell = SH_HEAT;
        Wsel.dmgHard *= 0.75f;
    }
    const Weapon& W = Wsel;
    float scale = infScale(src, w);
    float dmg = 0;
    if (t.kind == UK_INF || t.kind == UK_ATGUN) {
        dmg = W.dmgSoft * scale * frand(rng, 0.7f, 1.3f);
        if (t.kind == UK_ATGUN) {
            float toSrc = std::atan2(src.y - t.y, src.x - t.x);
            float rel = std::fabs(angDiff(t.facing, toSrc));
            if (rel < 0.9f && t.arm.hf.t > 0) { // the gun shield protects whoever kneels behind it
                ImpactResult r = resolveImpact(W, t.arm.hf, rel * 180 / PI_F, std::hypot(src.x - t.x, src.y - t.y), frand(rng, 0, 1), 1.0f);
                if (!r.pen) dmg *= 1.0f - 0.75f * t.cover;
            }
            if (w >= W_GUN1) dmg = std::max(dmg, W.dmgHard * 0.25f);
        }
        int menBefore = t.men;
        t.hp -= dmg;
        if (t.maxMen > 0) t.men = std::max(0, (int)std::ceil(t.hp / (t.maxHp / t.maxMen) - 0.001f));
        if (t.men < menBefore && t.hp > 0)
            ftexts.push_back({t.x, t.y, 1.2f, "-" + std::to_string(menBefore - t.men), Color(1, 0.6f, 0.5f)});
        t.flash = 0.15f;
        if (t.hp <= 0) killUnit(t, "");
        return;
    }
    t.flash = 0.15f;
    float toSrc = std::atan2(src.y - t.y, src.x - t.x);
    float dist = std::hypot(src.x - t.x, src.y - t.y);
    // small arms into an open fighting compartment
    if (t.arm.openTop && w <= W_MG) {
        if (frand(rng, 0, 1) < 0.35f && t.hasShape) {
            std::vector<int> exposed;
            for (int i = 0; i < (int)t.parts.size(); i++)
                if (!t.parts[i].dead && isPerson(t.parts[i].type) && t.parts[i].z1 > t.shape.zR - 0.3f) exposed.push_back(i);
            if (!exposed.empty() && frand(rng, 0, 1) < (w == W_MG ? 0.35f : 0.25f) * scale) {
                int i = exposed[(size_t)(frand(rng, 0, 0.999f) * exposed.size())];
                bool pax = t.parts[i].type == PA_PASSENGER;
                if (pax) { t.parts[i].dead = true; t.cargo = std::max(0, t.cargo - 1); }
                else crewCasualty(t, i);
                g_moduleHits[src.team & 1][0]++;
                ftexts.push_back({t.x, t.y, 1.2f, pax ? std::string(tr("Passenger hit")) : trf("%s hit", partName(t.parts[i].type, t.dk)), Color(1, 0.6f, 0.5f)});
                int need = t.crewTotal >= 3 ? 2 : 1;
                if (t.crewAlive < need) killUnit(t, N_("Crew knocked out!"));
            }
        }
        return;
    }
    // designed vehicles: every plate is its own target. A shell lands on a plate in proportion to the area it
    // shows the gun; the angle between the shell and that plate's normal is the impact angle.
    const ArmorFace* hitFace = nullptr;
    ImpactResult faceR;
    bool wheelHit = false;
    float hx = 0, hy = 0, hz = 0, sdx = 0, sdy = 0;
    if (t.arm.faces && !t.arm.faces->empty()) {
        const auto& F = *t.arm.faces;
        float wx = t.x - src.x, wy = t.y - src.y, wl = std::max(0.01f, std::hypot(wx, wy));
        wx /= wl; wy /= wl;
        float cf = std::cos(-t.facing), sf = std::sin(-t.facing);
        sdx = wx * cf - wy * sf; sdy = wx * sf + wy * cf; // shell direction, hull frame
        float rel = t.turret - t.facing, cr = std::cos(-rel), sr = std::sin(-rel);
        float tdx = sdx * cr - sdy * sr, tdy = sdx * sr + sdy * cr; // turret frame
        float tot = 0;
        for (auto& f : F) {
            float c = f.turret ? -(f.nx * tdx + f.ny * tdy) : -(f.nx * sdx + f.ny * sdy);
            if (c > 0.02f) tot += f.area * c;
        }
        float pick = frand(rng, 0, tot), cosE = 1;
        for (auto& f : F) {
            float c = f.turret ? -(f.nx * tdx + f.ny * tdy) : -(f.nx * sdx + f.ny * sdy);
            if (c <= 0.02f) continue;
            hitFace = &f;
            cosE = c;
            pick -= f.area * c;
            if (pick <= 0) break;
        }
        if (hitFace) {
            // where on the plate: a random point of its triangles, by area
            const auto& tri = hitFace->tri;
            float atot = 0;
            for (size_t i = 0; i + 8 < tri.size(); i += 9) {
                float ux = tri[i + 3] - tri[i], uy = tri[i + 4] - tri[i + 1], uz = tri[i + 5] - tri[i + 2];
                float vx = tri[i + 6] - tri[i], vy = tri[i + 7] - tri[i + 1], vz = tri[i + 8] - tri[i + 2];
                atot += std::sqrt((uy * vz - uz * vy) * (uy * vz - uz * vy) + (uz * vx - ux * vz) * (uz * vx - ux * vz) + (ux * vy - uy * vx) * (ux * vy - uy * vx));
            }
            float ap = frand(rng, 0, atot);
            for (size_t i = 0; i + 8 < tri.size(); i += 9) {
                float ux = tri[i + 3] - tri[i], uy = tri[i + 4] - tri[i + 1], uz = tri[i + 5] - tri[i + 2];
                float vx = tri[i + 6] - tri[i], vy = tri[i + 7] - tri[i + 1], vz = tri[i + 8] - tri[i + 2];
                ap -= std::sqrt((uy * vz - uz * vy) * (uy * vz - uz * vy) + (uz * vx - ux * vz) * (uz * vx - ux * vz) + (ux * vy - uy * vx) * (ux * vy - uy * vx));
                if (ap <= 0 || i + 17 >= tri.size()) {
                    float a = frand(rng, 0, 1), b = frand(rng, 0, 1);
                    if (a + b > 1) { a = 1 - a; b = 1 - b; }
                    hx = tri[i] + ux * a + vx * b; hy = tri[i + 1] + uy * a + vy * b; hz = tri[i + 2] + uz * a + vz * b;
                    break;
                }
            }
            if (hitFace->turret) { // turret frame -> hull frame
                float c = std::cos(rel), sn = std::sin(rel);
                float lx = hx, ly = hy;
                hx = t.shape.tx + lx * c - ly * sn;
                hy = lx * sn + ly * c;
            }
            Plate pl{hitFace->t, std::acos(std::clamp(cosE, 0.0f, 1.0f)) * 180 / PI_F};
            if (hitFace->low) { // behind the running gear: track links, and maybe a road wheel first
                if (!t.wheeled) pl.t += 8;
                if (frand(rng, 0, 1) < t.arm.wheelCover) { pl.t += t.arm.wheelArmor; wheelHit = true; }
            }
            ImpactResult r = resolveImpact(W, pl, 0, dist, frand(rng, 0, 1), frand(rng, 0.93f, 1.07f));
            if (wheelHit && t.wheels > 0 && (r.pen || W.caliber >= 37) && frand(rng, 0, 1) < 0.55f) {
                int sd = hitFace->ny > 0 ? 0 : 1;
                t.wheelsLost[sd]++;
                t.speed *= 0.94f;
                bool loud = w >= W_ATRIFLE;
                if (t.wheeled) t.speed *= 0.88f; // a car limps on a shot-off tyre
                if (t.wheels - t.wheelsLost[sd] < (int)std::ceil(t.wheels * 0.6f) && !t.trackOut) {
                    t.trackOut = true;
                    refreshCrew(t);
                    if (loud) ftexts.push_back({t.x, t.y - 0.3f, 1.4f, t.wheeled ? tr("Wheels shot off - immobilised!") : tr("Track thrown - immobilised!"), Color(1, 0.7f, 0.4f)});
                    g_moduleHits[src.team & 1][3]++;
                } else if (loud) ftexts.push_back({t.x, t.y - 0.3f, 1.2f, t.wheeled ? tr("Tyre shot off") : tr("Road wheel shot off"), Color(1, 0.75f, 0.5f)});
            }
            faceR = r;
        }
    }
    // War Thunder-style armour: the face the shell strikes (weighted by the area that face presents), then
    // upper hull, lower hull or turret by their projected areas, then the compound angle of that plate
    float relH = angDiff(t.facing, toSrc); // > 0: the shooter is on the vehicle's left
    float aH = std::fabs(relH);
    float len = std::max(0.5f, t.look.len), wid = std::max(0.3f, t.look.wid);
    float aF = wid * std::fabs(std::cos(aH)), aS = len * std::fabs(std::sin(aH));
    int face = frand(rng, 0, aF + aS) < aS ? 1 : (aH < PI_F * 0.5f ? 0 : 2);
    const float* A = face == 0 ? t.arm.aF : (face == 1 ? t.arm.aS : t.arm.aR);
    float tot = A[0] + A[1] + (t.arm.turret ? A[2] : 0.0f);
    float pick = frand(rng, 0, tot);
    int part = pick < A[0] ? 0 : (pick < A[0] + A[1] ? 1 : 2);
    if (part == 2 && !t.arm.turret) part = 0;
    float horiz;
    Plate p;
    float relT = relH;
    if (part == 2) { // the turret faces its own way
        relT = angDiff(t.turret, toSrc);
        float aT = std::fabs(relT);
        float tf = std::fabs(std::cos(aT)), ts = std::fabs(std::sin(aT)) * 1.15f;
        face = frand(rng, 0, tf + ts) < ts ? 1 : (aT < PI_F * 0.5f ? 0 : 2);
        horiz = face == 0 ? aT : (face == 1 ? std::fabs(PI_F * 0.5f - aT) : PI_F - aT);
        p = face == 0 ? t.arm.tf : (face == 1 ? t.arm.ts : t.arm.tr);
    } else {
        horiz = face == 0 ? aH : (face == 1 ? std::fabs(PI_F * 0.5f - aH) : PI_F - aH);
        if (part == 0) p = face == 0 ? t.arm.hf : (face == 1 ? t.arm.hs : t.arm.hr);
        else {
            p = face == 0 ? t.arm.hfl : (face == 1 ? t.arm.hsl : t.arm.hrl);
            if (face == 1 && t.look.kind == LK_TANK && !t.wheeled) p.t += 10; // road wheels and track links soak up some of it
        }
    }
    if (p.t <= 0 && !hitFace) p = face == 0 ? t.arm.hf : t.arm.hs; // data without lower plates
    ImpactResult r = hitFace ? faceR : resolveImpact(W, p, horiz * 180 / PI_F, dist, frand(rng, 0, 1), frand(rng, 0.93f, 1.07f));
    bool loud = w >= W_ATRIFLE;
    g_armourHits[src.team & 1][r.pen ? 0 : (r.ricochet ? 1 : 2)]++;
    char buf[96];
    if (!r.pen) {
        if (r.ricochet) {
            if (loud) {
                snprintf(buf, sizeof buf, tr("Ricochet! (%d deg)"), (int)r.angle);
                ftexts.push_back({t.x, t.y, 1.1f, buf, Color(0.6f, 0.8f, 1.0f)});
                float a = toSrc + PI_F + frand(rng, -1.0f, 1.0f);
                Tracer trc{t.x, t.y, t.x + std::cos(a) * 2.5f, t.y + std::sin(a) * 2.5f, 0.22f, 0.6f};
                trc.z0 = 0.35f; trc.z1 = 1.3f;
                tracers.push_back(trc);
            }
        } else {
            if (W.caliber >= 70) t.hp -= W.dmgHard * 0.05f; // concussion / spalling from a heavy shell
            if (loud) {
                snprintf(buf, sizeof buf, tr("No pen %d<%dmm"), (int)r.penNow, (int)r.effective);
                ftexts.push_back({t.x, t.y, 1.1f, buf, Color(0.75f, 0.75f, 0.75f)});
            }
        }
        if (t.hp <= 0) killUnit(t, N_("Destroyed!"));
        return;
    }
    // ---- penetration: structural damage plus whatever the shell meets inside
    dmg = W.dmgHard * SHELLS[W.shell].afterPen * frand(rng, 0.8f, 1.2f) * 0.8f;
    t.hp -= dmg;
    std::string what;
    bool detonated = false;
    if (t.hasShape) {
        const HullShape& S = t.shape;
        float zLo = part == 0 ? S.zF : (part == 1 ? S.zB : S.tz0), zHi = part == 0 ? S.zR : (part == 1 ? S.zF : S.tz1);
        float z = frand(rng, zLo, std::max(zLo + 0.01f, zHi));
        float ex, ey;
        if (hitFace) { ex = hx; ey = hy; z = hz; }
        else if (part == 2) {
            float h = z - S.tz0;
            float fx = S.tFrontAt(h), rx = S.tRearAt(h), hw = std::max(0.1f, S.tHalfWAt(h));
            float lx, ly;
            if (face == 0) { lx = fx; ly = frand(rng, -0.8f, 0.8f) * hw; }
            else if (face == 2) { lx = rx; ly = frand(rng, -0.8f, 0.8f) * hw; }
            else { lx = frand(rng, rx, fx); ly = (relT > 0 ? 1 : -1) * hw; }
            float rel = t.turret - t.facing, c = std::cos(rel), s = std::sin(rel);
            ex = S.tx + lx * c - ly * s;
            ey = lx * s + ly * c;
        } else {
            float hw = S.halfWAt(z);
            if (face == 0) { ex = S.frontAt(z); ey = frand(rng, -0.85f, 0.85f) * hw; }
            else if (face == 2) { ex = S.rearAt(z); ey = frand(rng, -0.85f, 0.85f) * hw; }
            else { ex = frand(rng, S.rearAt(z), S.frontAt(z)); ey = (relH > 0 ? 1 : -1) * hw; }
        }
        // shell direction in the hull frame
        float wx = t.x - src.x, wy = t.y - src.y, wl = std::max(0.01f, std::hypot(wx, wy));
        wx /= wl; wy /= wl;
        float cf = std::cos(-t.facing), sf = std::sin(-t.facing);
        float dx = wx * cf - wy * sf, dy = wx * sf + wy * cf, dz = -0.05f;
        (void)sdx; (void)sdy;
        float run, rad, burstAt = 0, burstR = 0, kill, det, fire;
        switch (W.shell) {
            case SH_APHE: run = 0.9f; rad = 0.25f; burstAt = 0.9f; burstR = 1.1f; kill = 0.9f; det = 0.55f; fire = 0.5f; break;
            case SH_APCBC: run = 3.5f; rad = 0.3f; burstAt = 1.0f; burstR = 0.6f; kill = 0.8f; det = 0.45f; fire = 0.45f; break;
            case SH_HEAT: run = 2.2f; rad = 0.14f; kill = 0.7f; det = 0.5f; fire = 0.5f; break;
            case SH_AP: run = 2.5f; rad = 0.07f; kill = 0.55f; det = 0.15f; fire = 0.25f; break;
            default: run = 1.5f; rad = 0.04f; kill = 0.4f; det = 0.05f; fire = 0.1f; break;
        }
        std::vector<int> hits;
        shellPath(t, ex, ey, z, dx, dy, dz, run, rad, burstAt, burstR, hits);
        std::vector<std::string> said;
        auto say = [&](const std::string& s) {
            for (auto& x : said) if (x == s) return;
            said.push_back(s);
        };
        for (int i : hits) {
            VPart& q = t.parts[i];
            if (q.dead) continue;
            switch (q.type) {
                case PA_AMMO:
                    if (frand(rng, 0, 1) < det) detonated = true;
                    else { q.dead = true; say(tr("Ammo rack hit")); }
                    break;
                case PA_FUEL:
                    q.dead = true;
                    if (frand(rng, 0, 1) < fire) { t.burnT = std::max(t.burnT, 12.0f); say(tr("Fire!")); g_moduleHits[src.team & 1][2]++; }
                    else say(tr("Fuel tank hit"));
                    break;
                case PA_ENGINE:
                    q.dead = true;
                    say(tr("Engine destroyed"));
                    g_moduleHits[src.team & 1][3]++;
                    if (frand(rng, 0, 1) < 0.25f) { t.burnT = std::max(t.burnT, 10.0f); say(tr("Fire!")); g_moduleHits[src.team & 1][2]++; }
                    break;
                case PA_TRANSMISSION:
                    q.dead = true;
                    say(tr("Transmission hit"));
                    g_moduleHits[src.team & 1][3]++;
                    break;
                case PA_RADIOSET:
                    q.dead = true;
                    say(tr("Radio destroyed"));
                    break;
                case PA_MG:
                    q.dead = true;
                    say(tr("Machine gun destroyed"));
                    break;
                case PA_PASSENGER:
                    if (frand(rng, 0, 1) < kill) { q.dead = true; t.cargo = std::max(0, t.cargo - 1); say(tr("Passengers hit")); }
                    break;
                default: // crew
                    if (frand(rng, 0, 1) < kill) {
                        say(trf("%s knocked out", partName(q.type, t.dk)));
                        crewCasualty(t, i);
                        g_moduleHits[src.team & 1][0]++;
                    }
                    break;
            }
        }
        refreshCrew(t);
        for (size_t k = 0; k < said.size() && k < 2; k++) what += (k ? ", " : "") + said[k];
    }
    if (detonated) {
        g_moduleHits[src.team & 1][1]++;
        killUnit(t, N_("Ammo rack detonated!"));
        return;
    }
    if (loud) {
        snprintf(buf, sizeof buf, "%s %d>%dmm", r.overmatch > 0.5f ? tr("Overmatch!") : tr("Penetrated!"), (int)r.penNow, (int)r.effective);
        ftexts.push_back({t.x, t.y, 1.3f, buf, Color(1, 0.8f, 0.3f)});
        if (!what.empty()) ftexts.push_back({t.x, t.y - 0.35f, 1.5f, what, Color(1, 0.65f, 0.35f)});
    }
    int need = t.crewTotal >= 3 ? 2 : 1;
    if (t.hasShape && t.crewTotal > 0 && t.crewAlive < need) killUnit(t, N_("Crew knocked out!"));
    else if (t.hp <= 0) killUnit(t, N_("Destroyed!"));
}

// where a shot leaves the unit (the man who fires, or the muzzle of the gun)
void Game::muzzle(const Unit& u, WeaponId w, float& mx, float& my, float& mz) const {
    float ml = u.kind == UK_INF ? 0.3f : (u.kind == UK_ATGUN ? 0.7f : 0.55f + 0.12f * u.gunTier);
    mz = u.kind == UK_INF ? 0.25f : (u.kind == UK_ATGUN ? 0.3f : 0.5f);
    float ox = u.x, oy = u.y;
    if (u.kind == UK_INF && !u.troops.empty()) { // the shot comes from one of the men (the gunner fires the team weapon)
        int i = (w == W_MG || w == W_ATRIFLE) ? 0 : (int)(hash01(u.id, (int)(time * 13)) * u.troops.size()) % (int)u.troops.size();
        if (u.designed) { // one of the men who carry it
            int cand[16], nc = 0;
            for (int j = 0; j < (int)u.troops.size() && nc < 16; j++) if (u.troops[j].weapon == w) cand[nc++] = j;
            if (nc > 0) i = cand[(int)(hash01(u.id, (int)(time * 13) + (int)tracers.size()) * nc) % nc];
        }
        ox = u.troops[i].x; oy = u.troops[i].y;
        if (manPosture(u, i) == PO_PRONE) mz = 0.1f;
    }
    mx = ox + std::cos(u.turret) * ml;
    my = oy + std::sin(u.turret) * ml;
}

bool Game::fireHE(const Unit& u, const Unit* tgt, WeaponId w) const {
    if (w < W_GUN1) return false;
    if (u.ammo == AM_HE) return true;
    if (u.ammo == AM_AP) return false;
    return !tgt || tgt->kind != UK_VEHICLE; // armour-piercing for armour, high explosive for everything else
}

// small-arms fire: how much of it the way the men hold themselves lets through (lying down shows little)
static float postureK(const Game& g, const Unit& t) {
    if (t.troops.empty()) return 1.0f;
    float sum = 0;
    for (int i = 0; i < (int)t.troops.size(); i++) {
        int po = g.manPosture(t, i);
        sum += po == PO_PRONE ? 0.55f : (po == PO_CROUCH ? 0.8f : 1.0f);
    }
    return sum / t.troops.size();
}

// high explosive: how hard the men are to land a shell among (standing in the open: easy)
static float burstK(const Game& g, const Unit& t) {
    if (t.troops.empty()) return 1.0f;
    float sum = 0;
    for (int i = 0; i < (int)t.troops.size(); i++) {
        int po = g.manPosture(t, i);
        sum += po == PO_DUG ? 0.45f : (po == PO_PRONE ? 0.55f : (po == PO_CROUCH ? 0.85f : 1.0f));
    }
    return sum / t.troops.size();
}

void Game::hitBuilding(Unit& u, WeaponId w, int bIdx) {
    const Weapon& W = WEAPONS[w];
    Building& b = buildings[bIdx];
    float scale = infScale(u, w);
    float dmg = (w >= W_GUN1 ? W.dmgHard : W.dmgSoft * 0.6f) * scale;
    b.hp -= dmg;
    if (b.hp <= 0 && b.alive) {
        booms.push_back({b.x + b.w * 0.5f, b.y + b.h * 0.5f, 1.2f, 2.2f});
        if (b.type == B_HQ) {
            gameOver = true;
            winner = 1 - b.owner;
            notify(b.owner, tr("The headquarters has fallen."), Color(1, 0.2f, 0.2f));
            if (versus) notify(1 - b.owner, tr("The enemy headquarters has fallen!"), Color(0.5f, 1, 0.5f));
        } else notify(b.owner, trf("%s destroyed by enemy fire!", tr(BDEFS[b.type].name)), Color(1, 0.4f, 0.3f));
        demolish(bIdx, false);
    }
}

void Game::fire(Unit& u, WeaponId w, Unit* tgt, int bIdx) {
    const Weapon& W = WEAPONS[w];
    float tx, ty;
    if (tgt) { tx = tgt->x; ty = tgt->y; }
    else {
        Building& b = buildings[bIdx];
        tx = b.x + b.w * 0.5f; ty = b.y + b.h * 0.5f;
    }
    bool big = w >= W_GUN1;
    bool he = big && fireHE(u, tgt, w);
    bool burst = he && tgt && tgt->kind != UK_VEHICLE; // aimed at the ground among the men (or at the gun)
    if (burst && tgt->kind == UK_INF && !tgt->troops.empty()) { // the gunner lays on one of the men
        const Soldier& m = tgt->troops[(size_t)(frand(rng, 0, 0.999f) * tgt->troops.size()) % tgt->troops.size()];
        tx = m.x; ty = m.y;
    }
    if (tgt) tgt->shotAtT = time;
    float dist = std::hypot(tx - u.x, ty - u.y);
    float chance;
    if (tgt) {
        chance = W.acc * (burst ? 1.0f : tgt->size) * (1.0f - 0.45f * dist / W.range);
        if (u.moving) chance *= u.kind == UK_VEHICLE ? u.moveAcc : 0.55f;
        if (tgt->moving) chance *= 0.85f;
        if (!burst) {
            if (tgt->kind != UK_VEHICLE && inTrench(*this, tgt->x, tgt->y)) chance *= 0.4f;
            else if (tgt->kind == UK_INF) chance *= (1.0f - protection(*tgt, u.x, u.y)) * postureK(*this, *tgt);
        } else if (tgt->kind == UK_INF) {
            // a flat-trajectory shell at men lying down or in a hole: aimed a hair high it flies over and bursts far
            // behind, a hair low it bursts short - landing it right among them takes luck
            chance *= burstK(*this, *tgt) * (1.0f - 0.5f * protection(*tgt, u.x, u.y));
        } else chance *= tgt->size; // a gun: low behind its shield, a small thing to drop a shell beside
        if (u.kind == UK_VEHICLE) chance *= u.accK;
        if (u.kind == UK_INF && !u.moving && !u.troops.empty() && manPosture(u, 0) != PO_STAND) chance *= 1.12f; // steadier lying or kneeling
        if (u.dc) chance = std::min(0.95f, chance * 1.2f); // a player aiming by hand
    } else chance = 0.9f;
    bool hit = frand(rng, 0, 1) < chance;
    float ex = tx, ey = ty;
    if (burst) { // close to the man aimed at, or over / short along the line of fire
        float dl = std::max(0.01f, dist), fx = (tx - u.x) / dl, fy = (ty - u.y) / dl;
        float along, across;
        if (hit) { along = frand(rng, -0.45f, 0.45f); across = frand(rng, -0.2f, 0.2f); }
        else {
            along = frand(rng, 0.7f, 2.6f) * (frand(rng, 0, 1) < 0.5f ? -1.0f : 1.0f);
            across = frand(rng, -0.8f, 0.8f);
        }
        ex = tx + fx * along - fy * across;
        ey = ty + fy * along + fx * across;
    } else if (!hit) { ex += frand(rng, -1.2f, 1.2f); ey += frand(rng, -1.2f, 1.2f); }
    ex = std::clamp(ex, 0.1f, MAP_W - 0.1f);
    ey = std::clamp(ey, 0.1f, MAP_H - 0.1f);
    float mx, my, mz;
    muzzle(u, w, mx, my, mz);
    Tracer trc{mx, my, ex, ey, big ? 0.18f : 0.08f, big ? 1.0f : (w == W_ATRIFLE ? 0.5f : 0.0f)};
    trc.z0 = mz; trc.z1 = hit && tgt && !burst ? (tgt->kind == UK_VEHICLE ? 0.35f : 0.15f) : 0.05f;
    tracers.push_back(trc);
    if (big) {
        if (!he) booms.push_back({ex, ey, 0.45f, 0.4f + 0.15f * (w - W_GUN1)});
        // muzzle blast and dust
        emitPuff(mx, my, mz, 0.22f + 0.04f * (w - W_GUN1), 1.4f, Color(0.78f, 0.76f, 0.72f, 0.55f), 0.25f, 0.35f);
        if (u.kind == UK_ATGUN) emitPuff(u.x, u.y, 0.05f, 0.35f, 1.8f, Color(0.62f, 0.56f, 0.44f, 0.45f), 0.15f, 0.6f);
        if (!hit && !he) emitPuff(ex, ey, 0.05f, 0.3f, 2.0f, Color(0.42f, 0.36f, 0.28f, 0.6f), 0.5f, 0.3f); // a solid shot kicks up dirt
    }
    // every HE shell bursts where it lands: men around it die (a direct hit on a vehicle: the hull takes the rest)
    if (he) heBlast(ex, ey, w, u, hit && tgt && tgt->kind == UK_VEHICLE ? tgt->id : -1);
    if (!hit) return;
    if (tgt) {
        if (!burst && tgt->alive) damageUnit(*tgt, u, w, he);
    } else hitBuilding(u, w, bIdx);
}

void Game::updateBattle(float dt) {
    const float hqx = HQ_X + 1.5f, hqy = HQ_Y + 1.5f;
    struct Dismount { float x, y; int men, team; };
    std::vector<Dismount> dismounts;
    for (auto& u : units) {
        if (!u.alive) continue;
        u.flash = std::max(0.0f, u.flash - dt);
        u.stunT = std::max(0.0f, u.stunT - dt);
        if (u.burnT > 0) {
            u.burnT -= dt;
            u.hp -= 7 * dt;
            if (std::uniform_real_distribution<float>(0, 1)(vrng) < 6 * dt)
                emitPuff(u.x, u.y, 0.5f, 0.3f, 2.6f, Color(0.16f, 0.15f, 0.14f, 0.7f), 0.7f, 0.15f);
            if (u.hp <= 0) { killUnit(u, N_("Burned out!")); continue; }
        }
        // mechanised infantry gets out once the vehicle reaches its position
        if (u.cargo > 0 && !u.hasMove && u.kind == UK_VEHICLE) {
            dismounts.push_back({u.x - std::cos(u.facing) * 0.9f, u.y - std::sin(u.facing) * 0.9f, u.cargo, u.team});
            u.cargo = 0;
            u.parts.erase(std::remove_if(u.parts.begin(), u.parts.end(), [](const VPart& p) { return p.type == PA_PASSENGER; }), u.parts.end());
            int n = 0;
            for (int i = 0; i < u.look.nSeats; i++)
                if (u.look.seatType[i] != PA_PASSENGER) {
                    for (int k = 0; k < 3; k++) u.look.seat[n][k] = u.look.seat[i][k];
                    u.look.seatType[n++] = u.look.seatType[i];
                }
            u.look.nSeats = n;
        }
        u.rl1 -= dt;
        u.rl2 -= dt;
        u.rl3 -= dt;
        u.bob += dt;
        float maxRange = std::max(WEAPONS[u.w1].range, WEAPONS[u.w2].range);
        if (u.dc) { // a player drives it
            updateDirect(u, dt);
            if (gameOver) return;
            continue;
        }

        // ---- target acquisition
        u.scanT -= dt;
        if (u.scanT <= 0) {
            u.scanT = frand(rng, 0.35f, 0.6f) * (u.kind == UK_VEHICLE ? u.scanK : 1.0f);
            const Weapon& W1 = WEAPONS[u.w1];
            float maxPen = std::max(W1.pen, WEAPONS[u.w2].pen);
            int best = -1;
            float bestScore = 1e9f;
            for (auto& o : units) {
                if (!o.alive || o.team == u.team) continue;
                float d = std::hypot(o.x - u.x, o.y - u.y);
                if (d > maxRange + 1.5f) continue;
                // AT guns and dug-in infantry are hard to spot until they open fire
                bool concealed = hidden(o);
                if (concealed && d > maxRange * 0.55f) continue;
                float score = d;
                bool veh = o.kind == UK_VEHICLE;
                if (veh && maxPen < o.armorS * 0.7f && !o.arm.openTop) continue; // can't hurt it at all
                if (W1.pen >= 20 && veh) score -= 5;           // AT weapons hunt armour
                if (W1.pen < 20 && !veh) score -= 5;           // small arms hunt infantry
                if (score < bestScore) { bestScore = score; best = o.id; }
            }
            u.target = best;
            u.targetB = -1;
            if (best < 0 && (u.team == 1 || versus)) {
                // enemies shoot up the factory when nothing else is in reach
                float bd = 1e9f;
                for (int i = 0; i < (int)buildings.size(); i++) {
                    const Building& b = buildings[i];
                    if (!b.alive || b.type == B_TRENCH || b.owner == u.team) continue;
                    float cx = std::clamp(u.x, (float)b.x, (float)(b.x + b.w));
                    float cy = std::clamp(u.y, (float)b.y, (float)(b.y + b.h));
                    float d = std::hypot(cx - u.x, cy - u.y);
                    if (b.type == B_BELT || b.type == B_INSERTER) d += 2.0f; // prefer real buildings
                    if (d < WEAPONS[u.w1].range && d < bd) { bd = d; u.targetB = i; }
                }
            }
        }
        Unit* tgt = unitById(u.target);
        if (!tgt) u.target = -1;
        if (u.targetB >= 0 && !buildings[u.targetB].alive) u.targetB = -1;
        float tx = 0, ty = 0;
        bool haveT = false;
        if (tgt) { tx = tgt->x; ty = tgt->y; haveT = true; }
        else if (u.targetB >= 0) {
            const Building& b = buildings[u.targetB];
            tx = b.x + b.w * 0.5f; ty = b.y + b.h * 0.5f; haveT = true;
        }
        float tdist = haveT ? std::hypot(tx - u.x, ty - u.y) : 1e9f;
        if (u.targetB >= 0 && !tgt) tdist = std::max(0.0f, tdist - 1.5f);

        // ---- movement
        float gx = 0, gy = 0;
        bool wantMove = false;
        if (u.team == 0 || versus) { // commanded by a player (the computer's waves march on the HQ)
            if (u.hasMove) { gx = u.mx; gy = u.my; wantMove = true; u.hasPost = false; }
            else {
                u.running = false;
                if (!u.hasPost) { u.hasPost = true; u.postX = u.x; u.postY = u.y; }
                // step out (up to 4 tiles from the post) to reach a visible target just out of range,
                // otherwise drift back to the post. AT guns stay put.
                const float leash = 4.0f;
                float r1 = WEAPONS[u.w1].range;
                bool dugIn = inTrench(*this, u.postX, u.postY) || u.order != ORD_NONE; // never leave a trench, foxhole or cover on its own
                if (u.kind != UK_ATGUN && !dugIn && tgt && tdist > r1 * 0.95f &&
                    std::hypot(tgt->x - u.postX, tgt->y - u.postY) < r1 + leash) {
                    float dx = tgt->x - u.x, dy = tgt->y - u.y, d = std::max(0.01f, std::hypot(dx, dy));
                    gx = u.x + dx / d; gy = u.y + dy / d;
                    if (std::hypot(gx - u.postX, gy - u.postY) <= leash) wantMove = true;
                } else if (!haveT && std::hypot(u.x - u.postX, u.y - u.postY) > 0.3f) {
                    gx = u.postX; gy = u.postY; wantMove = true;
                }
            }
        } else {
            bool inRange = haveT && tdist <= WEAPONS[u.w1].range * 0.95f;
            if (!inRange) {
                gx = hqx; gy = hqy;
                // close in on the nearest defender in sight, otherwise head for the HQ
                float best = 13.0f;
                for (auto& o : units) {
                    if (!o.alive || o.team == u.team) continue;
                    bool concealed = hidden(o);
                    float d = std::hypot(o.x - u.x, o.y - u.y);
                    if (concealed) d *= 1.8f;
                    if (o.kind == UK_VEHICLE && !o.arm.openTop && WEAPONS[u.w1].pen < o.armorS * 0.7f && WEAPONS[u.w2].pen < o.armorS * 0.7f) continue;
                    if (d < best) { best = d; gx = o.x; gy = o.y; }
                }
                wantMove = true;
            }
        }
        u.moving = false;
        if (u.kind == UK_VEHICLE && (u.immobile || u.stunT > 0)) wantMove = false;
        if (wantMove) {
            float dx = gx - u.x, dy = gy - u.y;
            float d = std::hypot(dx, dy);
            if (d < 0.12f) {
                if (u.hasMove) { u.hasMove = false; u.hasPost = true; u.postX = gx; u.postY = gy; u.running = false; }
            } else {
                float a = std::atan2(dy, dx);
                float step = u.speed * dt * (u.kind == UK_INF ? stanceSpeed(u) : 1.0f);
                if (u.kind == UK_VEHICLE) {
                    u.facing = rotateToward(u.facing, a, u.turnRate * dt);
                    float off = std::fabs(angDiff(u.facing, a));
                    if (off < 0.8f) {
                        float k = std::cos(off);
                        u.x += std::cos(u.facing) * step * k;
                        u.y += std::sin(u.facing) * step * k;
                        u.trackPhase += step * k;
                        u.moving = true;
                    } else u.trackPhase += u.turnRate * dt * 0.2f; // pivoting turns the tracks too
                } else {
                    float s = std::min(step, d);
                    u.x += dx / d * s;
                    u.y += dy / d * s;
                    u.facing = a;
                    u.trackPhase += s;
                    u.moving = true;
                }
            }
        }
        if (!wantMove && !u.hasMove && u.hasFace) { // turn to the heading set with a right-drag
            if (u.kind == UK_INF) { u.facing = u.faceAng; u.hasFace = false; }
            else if (!u.immobile) {
                u.facing = rotateToward(u.facing, u.faceAng, u.turnRate * dt);
                u.trackPhase += u.turnRate * dt * 0.2f;
                if (std::fabs(angDiff(u.facing, u.faceAng)) < 0.01f) u.hasFace = false;
            } else u.hasFace = false;
        }
        u.x = std::clamp(u.x, 0.5f, MAP_W - 0.2f);
        u.y = std::clamp(u.y, 0.3f, MAP_H - 0.3f);

        // ---- aiming & firing
        if (!haveT) {
            if (u.hasTurret && !u.moving) u.turret = rotateToward(u.turret, u.facing, u.traverse * dt);
            if (u.hasTurret && u.moving) u.turret = rotateToward(u.turret, u.facing, u.traverse * dt);
            if (!u.hasTurret) u.turret = u.facing;
            continue;
        }
        float a = std::atan2(ty - u.y, tx - u.x);
        bool aligned;
        if (u.kind == UK_INF) {
            if (!u.moving) u.facing = a;
            u.turret = a;
            aligned = true;
        } else if (u.casemate) {
            if (!u.moving) u.facing = rotateToward(u.facing, a, u.turnRate * dt);
            u.turret = u.facing;
            aligned = !u.moving && std::fabs(angDiff(u.facing, a)) < (u.kind == UK_ATGUN ? 0.3f : 0.15f);
            if (u.kind == UK_ATGUN && u.moving) aligned = false; // must unlimber
        } else {
            u.turret = rotateToward(u.turret, a, u.traverse * dt);
            aligned = std::fabs(angDiff(u.turret, a)) < 0.1f;
        }
        auto tryFire = [&](WeaponId w, float& rl) {
            if (w == W_NONE || rl > 0) return;
            const Weapon& W = WEAPONS[w];
            if (tdist > W.range) return;
            if (tgt && tgt->kind == UK_VEHICLE && W.pen < tgt->armorS * 0.7f && !tgt->arm.openTop) return; // pointless
            if (!tgt && w == W_MG && u.kind == UK_VEHICLE) return; // don't waste MG on buildings
            fire(u, w, tgt, u.targetB);
            if (u.designed && w == W_ATRIFLE) { // every AT rifle of the squad fires
                int n = 0;
                for (auto& m : u.troops) n += m.weapon == W_ATRIFLE;
                for (int k = 1; k < n && (!tgt || tgt->alive); k++) fire(u, w, tgt, u.targetB);
            }
            u.lastFired = time;
            float k = 1;
            if (u.kind != UK_INF) k = &rl == &u.rl1 ? u.reloadK : (u.twinMG ? 0.6f : 1.0f);
            rl = W.reload * frand(rng, 0.9f, 1.15f) * k;
        };
        if (u.kind == UK_VEHICLE && u.stunT > 0) continue;
        // fire at will; return fire only when shot at lately; hold fire. Sprinting men don't stop to shoot.
        if (u.fireMode == FM_HOLD || (u.fireMode == FM_RETURN && time - u.shotAtT > 6.0f)) continue;
        if (u.running && u.moving) continue;
        if (aligned && !(u.kind == UK_VEHICLE && u.gunOut)) tryFire(u.w1, u.rl1);
        bool secAligned = u.kind == UK_INF || std::fabs(angDiff(u.turret, a)) < 0.3f || u.dk == DK_HALFTRACK;
        if (secAligned) tryFire(u.w2, u.rl2);
        if (secAligned && u.kind == UK_INF) tryFire(u.w3, u.rl3);
        if (gameOver) return;
    }

    for (auto& d : dismounts) {
        Unit& s = spawnPlayerInfantry(0, d.team);
        s.name = sd[d.team].faction == F_GERMANY ? tr("Panzergrenadiers") : tr("Motor rifle squad");
        s.men = s.maxMen = d.men;
        s.hp = s.maxHp = d.men * 10.0f;
        s.x = d.x; s.y = d.y;
        s.hasMove = false;
        notify(d.team, trf("%s dismounted.", s.name.c_str()), Color(0.7f, 0.9f, 0.7f));
    }
    // ---- light separation so units don't stack
    for (size_t i = 0; i < units.size(); i++) {
        Unit& a = units[i];
        if (!a.alive) continue;
        for (size_t j = i + 1; j < units.size(); j++) {
            Unit& b = units[j];
            if (!b.alive) continue;
            float dx = b.x - a.x, dy = b.y - a.y;
            float d2 = dx * dx + dy * dy;
            float r = 0.7f;
            if (d2 < r * r && d2 > 1e-6f) {
                float d = std::sqrt(d2);
                float push = (r - d) * 0.5f * std::min(1.0f, dt * 6);
                a.x -= dx / d * push; a.y -= dy / d * push;
                b.x += dx / d * push; b.y += dy / d * push;
            }
        }
    }
    units.erase(std::remove_if(units.begin(), units.end(), [](const Unit& u) { return !u.alive; }), units.end());
}

// ------------------------------------------------------------------ squads as individual men
// place of man i in his squad's formation (local frame: x forward, y left): a shallow wedge, about a tile apart
void Game::slotOffset(const Unit& u, int i, float& lx, float& ly) {
    if (i >= 0 && i < (int)u.troops.size() && u.troops[i].slot) { // where the bureau put him
        lx = u.troops[i].sx + (hash01(u.id, i * 3 + 1) - 0.5f) * 0.15f;
        ly = u.troops[i].sy + (hash01(u.id, i * 3) - 0.5f) * 0.15f;
        return;
    }
    float sp = u.w1 == W_RIFLE ? 1.0f : 0.75f;
    int k = (i + 1) / 2 * (i % 2 ? 1 : -1); // 0, +1, -1, +2, -2 ...
    ly = k * sp + (hash01(u.id, i * 3) - 0.5f) * 0.3f;
    lx = -std::fabs((float)k) * sp * 0.35f + (hash01(u.id, i * 3 + 1) - 0.5f) * 0.4f;
    if (i > 0 && (u.w1 == W_MG || u.w1 == W_ATRIFLE)) lx -= 0.3f; // the crew lies just behind the gunner
}

void Game::updateTroops(float dt) {
    for (auto& f : fallen) {
        f.t += dt;
        if (f.z > 0 || f.vz > 0) { // thrown by a burst: flies, tumbles, lands
            f.x = std::clamp(f.x + f.vx * dt, 0.1f, MAP_W - 0.1f);
            f.y = std::clamp(f.y + f.vy * dt, 0.1f, MAP_H - 0.1f);
            f.z += f.vz * dt;
            f.vz -= 9.8f / 4.5f * dt;
            f.facing += f.spin * dt;
            if (f.z <= 0) { f.z = 0; f.vx = f.vy = f.vz = f.spin = 0; }
        }
    }
    fallen.erase(std::remove_if(fallen.begin(), fallen.end(), [](const Fallen& f) { return f.t > 150; }), fallen.end());
    if (fallen.size() > 400) fallen.erase(fallen.begin(), fallen.begin() + (fallen.size() - 400));
    std::vector<Soldier*> all;
    for (auto& u : units) {
        if (!u.alive || u.kind != UK_INF) continue;
        int fac = sd[u.team].faction;
        // casualties: a man falls where he stands; reinforcements appear at the squad
        while ((int)u.troops.size() > u.men && !u.troops.empty()) {
            int i = u.troops.size() > 1 ? 1 + (int)(hash01(u.id, u.men * 7 + 1) * (u.troops.size() - 1)) % (int)(u.troops.size() - 1) : 0;
            const Soldier& m = u.troops[i];
            int wpn = u.designed ? (m.weapon ? m.weapon : (int)W_RIFLE) : (i == 0 ? (int)u.w1 : (int)W_RIFLE);
            if (u.designed && wpn != W_RIFLE) // a rifleman picks up the fallen man's MG or AT rifle
                for (int j = 0; j < (int)u.troops.size(); j++)
                    if (j != i && u.troops[j].weapon == W_RIFLE) { u.troops[j].weapon = wpn; wpn = W_RIFLE; break; }
            fallen.push_back({m.x, m.y, m.facing + hash01(u.id, u.men) * 2 - 1, 0, fac, (WeaponId)wpn});
            u.troops.erase(u.troops.begin() + i);
            refreshSquadWeapons(u);
        }
        while ((int)u.troops.size() < u.men) {
            Soldier m;
            int i = (int)u.troops.size();
            float lx, ly;
            slotOffset(u, i, lx, ly);
            float ca = std::cos(u.facing), sa = std::sin(u.facing);
            m.x = u.x + lx * ca - ly * sa; m.y = u.y + lx * sa + ly * ca;
            m.facing = u.facing;
            m.moving = u.moving;
            m.phase = hash01(u.id, i) * 6;
            u.troops.push_back(m);
        }
        bool trench = inTrench(*this, u.x, u.y);
        bool engaged = u.target >= 0 || time - u.lastFired < 2.0f;
        if (u.order == ORD_DIG && !u.hasMove && u.dig < 1) { // digging: faster with every man at his hole
            int at = 0;
            for (auto& m : u.troops) if (m.hole && std::hypot(m.x - m.fx, m.y - m.fy) < 0.2f) at++;
            if (at > 0) u.dig = std::min(1.0f, u.dig + dt / 18.0f * (0.4f + 0.6f * at / (float)u.troops.size()));
            for (auto& f : foxholes) if (f.owner == u.id) f.depth = std::max(f.depth, u.dig);
            for (int i = 0; i < (int)u.troops.size(); i++) {
                Soldier& m = u.troops[i];
                if (!m.hole || std::hypot(m.x - m.fx, m.y - m.fy) > 0.2f) continue;
                m.phase += dt * 6;
                float k = time * 0.9f + i * 0.37f;
                if ((int)k != (int)(k - dt * 0.9f)) emitPuff(m.x + std::cos(m.facing) * 0.15f, m.y + std::sin(m.facing) * 0.15f, 0.05f, 0.1f, 0.8f, Color(0.5f, 0.4f, 0.28f, 0.55f), 0.45f, 0.2f);
            }
        }
        float ca = std::cos(u.facing), sa = std::sin(u.facing);
        for (int i = 0; i < (int)u.troops.size(); i++) {
            Soldier& m = u.troops[i];
            float lx, ly;
            slotOffset(u, i, lx, ly);
            float sx = lx * ca - ly * sa, sy = lx * sa + ly * ca;
            if (trench) { // dug in: everyone finds a spot inside the trench
                float t = 1;
                while (t > 0 && !inTrench(*this, u.x + sx * t, u.y + sy * t)) t -= 0.2f;
                sx *= std::max(0.0f, t); sy *= std::max(0.0f, t);
            }
            float tx = std::clamp(u.x + sx, 0.2f, MAP_W - 0.2f), ty = std::clamp(u.y + sy, 0.2f, MAP_H - 0.2f);
            if (m.fixed) { tx = m.fx; ty = m.fy; }
            float dx = tx - m.x, dy = ty - m.y, d = std::sqrt(dx * dx + dy * dy);
            if (d > 8) { m.x = tx; m.y = ty; d = 0; } // dismounted or teleported
            float run = u.speed * (d > 1.2f ? 1.9f : 1.3f) * stanceSpeed(u);
            if (d > 0.12f) {
                float st = std::min(d, run * dt);
                m.x += dx / d * st; m.y += dy / d * st;
                m.facing = std::atan2(dy, dx);
                m.phase += st * 9;
                m.moving = true;
            } else {
                m.moving = u.moving && d > 0.03f;
                float want = engaged ? u.turret : u.facing;
                m.facing = rotateToward(m.facing, want, 4 * dt);
                if (u.moving) m.phase += u.speed * dt * 9;
            }
            all.push_back(&m);
        }
    }
    // men keep a little apart, also from other squads
    for (size_t i = 0; i < all.size(); i++)
        for (size_t j = i + 1; j < all.size(); j++) {
            float dx = all[j]->x - all[i]->x, dy = all[j]->y - all[i]->y, d2 = dx * dx + dy * dy;
            const float r = 0.42f;
            if (d2 < r * r && d2 > 1e-8f) {
                float d = std::sqrt(d2), push = (r - d) * 0.5f * std::min(1.0f, dt * 8);
                all[i]->x -= dx / d * push; all[i]->y -= dy / d * push;
                all[j]->x += dx / d * push; all[j]->y += dy / d * push;
            }
        }
}

bool Game::splitSquad(int ui) {
    if (ui < 0 || ui >= (int)units.size()) return false;
    Unit& u = units[ui];
    if (!u.alive || u.kind != UK_INF || u.w1 != W_RIFLE || u.men < 2) return false;
    clearOrder(u);
    int k = u.men / 2;
    float per = u.maxHp / std::max(1, u.maxMen);
    Unit n = u;
    n.id = nextUnitId++;
    n.men = n.maxMen = k;
    n.hp = n.maxHp = k * per;
    n.troops.assign(u.troops.end() - std::min<int>(k, (int)u.troops.size()), u.troops.end());
    u.troops.resize(u.troops.size() - n.troops.size());
    u.hp = std::max(per * 0.5f, u.hp - k * per);
    u.maxHp -= k * per;
    u.maxMen -= k;
    u.men = std::max(1, (int)std::ceil(u.hp / per - 0.001f));
    // the new squad steps off to the flank
    float ca = std::cos(u.facing), sa = std::sin(u.facing);
    float side = u.men * 0.5f + k * 0.5f + 0.6f;
    n.hasMove = true;
    n.mx = std::clamp(u.x - sa * side, 0.5f, MAP_W - 0.5f);
    n.my = std::clamp(u.y + ca * side, 0.5f, MAP_H - 0.5f);
    n.hasPost = false;
    n.selected = false;
    n.target = -1;
    if (n.name.find("(2)") == std::string::npos) n.name += " (2)";
    for (auto& m : u.troops) m.slot = false; // both halves fall into the usual wedge
    for (auto& m : n.troops) m.slot = false;
    refreshSquadWeapons(u);
    refreshSquadWeapons(n);
    units.push_back(n);
    return true;
}

bool Game::mergeSquads(std::vector<int> idx) {
    std::vector<int> ok;
    for (int i : idx)
        if (i >= 0 && i < (int)units.size() && units[i].alive && units[i].kind == UK_INF && units[i].w1 == W_RIFLE &&
            (ok.empty() || units[i].team == units[ok[0]].team)) ok.push_back(i);
    if (ok.size() < 2) return false;
    Unit& a = units[ok[0]];
    clearOrder(a);
    bool merged = false;
    for (size_t j = 1; j < ok.size(); j++) {
        Unit& b = units[ok[j]];
        if (a.maxMen + b.maxMen > 10) continue;
        a.men += b.men; a.maxMen += b.maxMen;
        a.hp += b.hp; a.maxHp += b.maxHp;
        for (auto m : b.troops) { m.fixed = m.hole = m.cover = false; a.troops.push_back(m); }
        b.troops.clear();
        b.alive = false; // removed at the end of the next battle update
        b.men = 0;
        b.selected = false;
        merged = true;
    }
    if (merged) {
        auto p = a.name.find(" (2)");
        if (p != std::string::npos) a.name.erase(p);
        for (auto& m : a.troops) m.slot = false;
        refreshSquadWeapons(a);
    }
    return merged;
}

// ------------------------------------------------------------------ dig in, take cover, formations
void Game::gatherCover(std::vector<CoverObj>& out) const {
    out = coverStatic;
    for (auto& w : wrecks) { // a knocked-out tank is the best cover there is
        float ca = std::cos(w.facing), sa = std::sin(w.facing);
        for (int k = -1; k <= 1; k++) out.push_back({w.x + ca * 0.45f * k, w.y + sa * 0.45f * k, 0.75f, 0.45f, false});
    }
    for (auto& f : foxholes)
        if (f.depth > 0.5f) out.push_back({f.x, f.y, 0.6f * f.depth, 0.0f, true});
}

void Game::clearOrder(Unit& u) {
    u.order = ORD_NONE;
    u.dig = 0;
    for (auto& m : u.troops) m.fixed = m.hole = m.cover = false;
    for (auto& f : foxholes) if (f.owner == u.id) f.owner = -1;
}

bool Game::orderDig(int ui) {
    if (ui < 0 || ui >= (int)units.size()) return false;
    Unit& u = units[ui];
    if (!u.alive || u.kind != UK_INF || u.troops.empty()) return false;
    if (inTrench(*this, u.x, u.y)) return false;
    clearOrder(u);
    u.order = ORD_DIG;
    u.hasMove = false;
    u.hasPost = true; u.postX = u.x; u.postY = u.y;
    float ca = std::cos(u.facing), sa = std::sin(u.facing);
    float minDepth = 1;
    for (int i = 0; i < (int)u.troops.size(); i++) {
        Soldier& m = u.troops[i];
        float lx, ly;
        slotOffset(u, i, lx, ly);
        float hx = std::clamp(u.x + lx * ca - ly * sa, 0.3f, MAP_W - 0.3f), hy = std::clamp(u.y + lx * sa + ly * ca, 0.3f, MAP_H - 0.3f);
        Foxhole* fh = nullptr; // an empty foxhole close by is taken over
        for (auto& f : foxholes)
            if (f.owner < 0 && std::hypot(f.x - hx, f.y - hy) < 0.6f) { fh = &f; break; }
        if (fh) { fh->owner = u.id; hx = fh->x; hy = fh->y; minDepth = std::min(minDepth, fh->depth); }
        else { foxholes.push_back({hx, hy, 0, u.id}); minDepth = 0; }
        m.fixed = true; m.hole = true; m.fx = hx; m.fy = hy;
    }
    u.dig = minDepth;
    if (foxholes.size() > 400) foxholes.erase(foxholes.begin(), foxholes.begin() + (foxholes.size() - 400));
    return true;
}

int Game::orderCover(const std::vector<int>& uis, float px, float py, float radius) {
    std::vector<CoverObj> objs;
    gatherCover(objs);
    // where the enemy is: the nearest enemy to the spot, else straight ahead (east for side 0)
    int side = 0;
    for (int ui : uis) if (ui >= 0 && ui < (int)units.size()) { side = units[ui].team; break; }
    float tx = side == 0 ? 1.0f : -1.0f, ty = 0, best = 1e9f;
    for (auto& e : units) {
        if (!e.alive || e.team == side) continue;
        float d = std::hypot(e.x - px, e.y - py);
        if (d < best && d > 0.5f) { best = d; tx = (e.x - px) / d; ty = (e.y - py) / d; }
    }
    std::vector<int> cand;
    for (int i = 0; i < (int)objs.size(); i++)
        if (std::hypot(objs[i].x - px, objs[i].y - py) < radius) cand.push_back(i);
    std::sort(cand.begin(), cand.end(), [&](int a, int b) {
        return std::hypot(objs[a].x - px, objs[a].y - py) < std::hypot(objs[b].x - px, objs[b].y - py);
    });
    std::vector<bool> used(objs.size(), false);
    for (auto& o : units) // cover already held by other squads
        for (auto& m : o.troops)
            if (m.cover)
                for (int c : cand) if (std::fabs(objs[c].x - m.cx) < 0.05f && std::fabs(objs[c].y - m.cy) < 0.05f) used[c] = true;
    int placed = 0;
    for (int ui : uis) {
        if (ui < 0 || ui >= (int)units.size()) continue;
        Unit& u = units[ui];
        if (!u.alive || u.kind != UK_INF || u.team != side) continue;
        clearOrder(u);
        int got = 0, left = 0;
        float sx = 0, sy = 0;
        for (auto& m : u.troops) {
            int pick = -1;
            for (int c : cand) if (!used[c]) { pick = c; break; }
            if (pick >= 0) {
                const CoverObj& o = objs[pick];
                used[pick] = true;
                m.cover = true; m.cx = o.x; m.cy = o.y; m.cstr = o.str;
                m.fixed = true;
                float back = o.inside ? 0.0f : o.r + 0.22f;
                m.fx = std::clamp(o.x - tx * back, 0.3f, MAP_W - 0.3f);
                m.fy = std::clamp(o.y - ty * back, 0.3f, MAP_H - 0.3f);
                got++;
            } else { // nothing left: lie down in the open beside the others
                m.fixed = true;
                float k = (left + 1) / 2 * ((left % 2) ? 1.0f : -1.0f);
                m.fx = std::clamp(px - ty * k * 0.9f - tx * 0.4f, 0.3f, MAP_W - 0.3f);
                m.fy = std::clamp(py + tx * k * 0.9f - ty * 0.4f, 0.3f, MAP_H - 0.3f);
                left++;
            }
            sx += m.fx; sy += m.fy;
        }
        if (u.troops.empty()) continue;
        u.order = ORD_COVER;
        u.hasMove = true;
        u.mx = sx / u.troops.size(); u.my = sy / u.troops.size();
        u.hasFace = true;
        u.faceAng = std::atan2(ty, tx);
        placed += got;
    }
    return placed;
}

bool Game::takeCover(int ui) {
    if (ui < 0 || ui >= (int)units.size()) return false;
    Unit& u = units[ui];
    if (!u.alive || u.kind != UK_INF) return false;
    if (orderCover({ui}, u.x, u.y, 4.5f) > 0) return true;
    clearOrder(u); // nothing to hide behind: hit the dirt
    u.order = ORD_PRONE;
    u.hasMove = false;
    u.hasPost = true; u.postX = u.x; u.postY = u.y;
    return false;
}

float Game::protection(const Unit& t, float sx, float sy) const {
    if (t.troops.empty()) return t.order == ORD_PRONE ? 0.3f : 0.0f;
    float sum = 0;
    for (auto& m : t.troops) {
        float p = 0;
        bool at = !m.fixed || std::hypot(m.x - m.fx, m.y - m.fy) < 0.25f;
        if (t.order == ORD_PRONE) p = 0.3f;
        if (at && m.fixed) {
            if (m.hole) p = std::max(p, 0.62f * t.dig);
            if (t.order == ORD_COVER) {
                p = std::max(p, 0.3f); // lying or crouching
                if (m.cover) {
                    float ax = m.cx - m.x, ay = m.cy - m.y, bx = sx - m.x, by = sy - m.y;
                    float la = std::hypot(ax, ay), lb = std::hypot(bx, by);
                    // the object has to be between him and the shooter (or he lies in it)
                    if (la < 0.06f || lb < 0.01f || (ax * bx + ay * by) / (la * lb) > 0.35f) p = std::max(p, m.cstr);
                }
            }
        }
        sum += p;
    }
    return sum / t.troops.size();
}

bool Game::hidden(const Unit& o) const {
    if (o.moving || time - o.lastFired <= 4.0f) return false;
    if (o.kind == UK_ATGUN) return true;
    if (o.kind != UK_INF) return false;
    return inTrench(*this, o.x, o.y) || (o.order == ORD_DIG && o.dig >= 0.99f) || o.order == ORD_COVER || o.order == ORD_PRONE;
}

void Game::formation(const std::vector<int>& sel, float px, float py, float fa, std::vector<std::pair<float, float>>& out) const {
    out.assign(sel.size(), {px, py});
    if (sel.empty()) return;
    float fx = std::cos(fa), fy = std::sin(fa), rx = -fy, ry = fx; // forward and across
    std::vector<int> ord(sel.size());
    for (size_t i = 0; i < sel.size(); i++) ord[i] = (int)i;
    // keep the units' left-to-right order so they don't cross paths
    std::sort(ord.begin(), ord.end(), [&](int a, int b) {
        const Unit& ua = units[sel[a]]; const Unit& ub = units[sel[b]];
        return ua.x * rx + ua.y * ry < ub.x * rx + ub.y * ry;
    });
    auto width = [&](const Unit& u) { return u.kind == UK_INF ? std::max(1.4f, u.men * 0.95f) + 0.7f : 2.0f; };
    const int perRow = 6;
    for (size_t r0 = 0; r0 < ord.size(); r0 += perRow) {
        size_t r1 = std::min(ord.size(), r0 + perRow);
        float total = 0;
        for (size_t k = r0; k < r1; k++) total += width(units[sel[ord[k]]]);
        float off = -total * 0.5f, back = (float)(r0 / perRow) * 2.4f;
        for (size_t k = r0; k < r1; k++) {
            float w = width(units[sel[ord[k]]]);
            float c = off + w * 0.5f;
            off += w;
            out[ord[k]] = {std::clamp(px + rx * c - fx * back, 0.5f, MAP_W - 0.5f), std::clamp(py + ry * c - fy * back, 0.5f, MAP_H - 0.5f)};
        }
    }
}

// ------------------------------------------------------------------ HE shells, postures, direct control
int Game::manPosture(const Unit& u, int i) const {
    if (i < 0 || i >= (int)u.troops.size()) return PO_STAND;
    const Soldier& m = u.troops[i];
    bool atSpot = m.fixed && std::hypot(m.x - m.fx, m.y - m.fy) < 0.25f;
    if (inTrench(*this, m.x, m.y) || (atSpot && m.hole && u.dig > 0.6f)) return PO_DUG;
    bool ducking = time - u.shotAtT < 4.0f; // under fire the men keep their heads down
    if (m.moving) {
        if (u.stance == ST_PRONE) return PO_PRONE;
        if (u.stance == ST_CROUCH || (u.stance == ST_AUTO && ducking && !u.running && !(u.dc && u.dcSprint))) return PO_CROUCH;
        return PO_STAND;
    }
    bool special = u.designed ? (m.weapon == W_MG || m.weapon == W_ATRIFLE) : (i == 0 && (u.w1 == W_MG || u.w1 == W_ATRIFLE));
    if (u.stance == ST_PRONE || u.order == ORD_PRONE || (u.order == ORD_COVER && atSpot && !m.cover)) return PO_PRONE;
    if (u.order == ORD_COVER && atSpot) return special ? PO_PRONE : PO_CROUCH;
    if (u.stance == ST_CROUCH) return PO_CROUCH;
    if (u.stance == ST_STAND) return PO_STAND;
    if (special) return PO_PRONE; // machine guns and AT rifles fire lying down
    bool engaged = !u.moving && (u.target >= 0 || time - u.lastFired < 2.0f);
    if (engaged) return (i + u.id) % 3 == 0 ? PO_PRONE : (i % 2 ? PO_CROUCH : PO_STAND);
    return ducking ? PO_CROUCH : PO_STAND;
}

// man i of squad t is killed; a burst at (bx, by) throws him away from it
void Game::killMan(Unit& t, int i, float bx, float by, float power) {
    if (!t.alive || t.kind != UK_INF || i < 0 || i >= (int)t.troops.size()) return;
    Soldier m = t.troops[i];
    int fac = sd[t.team].faction;
    int wpn = t.designed ? (m.weapon ? m.weapon : (int)W_RIFLE) : (i == 0 ? (int)t.w1 : (int)W_RIFLE);
    if (t.designed && wpn != W_RIFLE) // a rifleman picks up the fallen man's MG or AT rifle
        for (int j = 0; j < (int)t.troops.size(); j++)
            if (j != i && t.troops[j].weapon == W_RIFLE) { t.troops[j].weapon = wpn; wpn = W_RIFLE; break; }
    Fallen f{m.x, m.y, m.facing + hash01(t.id, (int)fallen.size()) * 2 - 1, 0, fac, wpn};
    f.lie = (int)(hash01(t.id * 7 + i, (int)fallen.size() + 3) * 2.999f);
    if (bx >= 0 && power > 0) {
        float dx = m.x - bx, dy = m.y - by, d = std::max(0.05f, std::hypot(dx, dy));
        if (d < 0.06f) { dx = std::cos(m.facing); dy = std::sin(m.facing); d = 1; }
        float v = std::min(1.4f, power * 0.016f * (0.7f + 0.6f * hash01(t.id, i + 11))); // a few metres, a metre up
        f.vx = dx / d * v * 0.6f;
        f.vy = dy / d * v * 0.6f;
        f.vz = v * 0.7f;
        f.z = 0.01f;
        f.spin = (hash01(t.id + 5, i) - 0.5f) * 7;
    }
    fallen.push_back(f);
    t.troops.erase(t.troops.begin() + i);
    if (t.designed) refreshSquadWeapons(t);
    float per = t.maxMen > 0 ? t.maxHp / t.maxMen : t.hp;
    t.men = std::max(0, t.men - 1);
    t.hp = std::min(t.hp - per, t.men * per);
    if (t.men <= 0 || t.hp <= 0.001f) killUnit(t, "");
}

// the explosion: a flash, a fireball, a fountain of earth and smoke, clods flying, a fresh crater
void Game::heEffect(float x, float y, float cal) {
    float k = cal / 75.0f; // 0.5 (37-40 mm) .. 1.2 (88 mm)
    std::uniform_real_distribution<float> U(0, 1);
    blasts.push_back({x, y, 0, cal});
    for (int i = 0, n = 10 + (int)(8 * k); i < n; i++) // the fountain of earth thrown straight up
        emitPuff(x + (U(vrng) - 0.5f) * 0.25f * k, y + (U(vrng) - 0.5f) * 0.25f * k, 0.08f, (0.14f + 0.16f * U(vrng)) * k,
                 0.9f + 0.9f * U(vrng), Color(0.3f, 0.24f, 0.17f, 0.92f), (1.6f + 2.8f * U(vrng)) * k, 0.55f * k);
    for (int i = 0, n = 6 + (int)(6 * k); i < n; i++) // the dark column of earth and smoke
        emitPuff(x + (U(vrng) - 0.5f) * 0.3f * k, y + (U(vrng) - 0.5f) * 0.3f * k, 0.05f + U(vrng) * 0.5f * k, (0.26f + 0.22f * U(vrng)) * k,
                 2.6f + 2.5f * U(vrng), Color(0.2f, 0.17f, 0.14f, 0.85f), 0.6f + 1.9f * U(vrng) * k, 0.3f * k);
    for (int i = 0; i < 4; i++) // grey smoke that hangs about
        emitPuff(x, y, 0.15f + 0.2f * i * k, 0.45f * k, 5.0f + 3.0f * U(vrng), Color(0.4f, 0.38f, 0.34f, 0.5f), 0.22f, 0.45f * k);
    for (int i = 0; i < 12; i++) { // dust rolling out along the ground
        if (puffs.size() > 1800) break;
        float a = i * 2 * PI_F / 12 + U(vrng) * 0.4f;
        Puff p;
        p.x = x + std::cos(a) * 0.15f; p.y = y + std::sin(a) * 0.15f; p.z = 0.04f;
        float v = (1.4f + 0.8f * U(vrng)) * k;
        p.vx = std::cos(a) * v; p.vy = std::sin(a) * v; p.vz = 0.08f;
        p.t = 0; p.life = 1.6f + U(vrng);
        p.size = 0.22f * k; p.grow = 0.5f * k;
        p.col = Color(0.55f, 0.48f, 0.38f, 0.55f);
        puffs.push_back(p);
    }
    for (int i = 0, n = 26 + (int)(18 * k); i < n && debris.size() < 1200; i++) { // clods and stones on arcs
        float a = U(vrng) * 2 * PI_F, el = 0.55f + 0.95f * U(vrng);
        float v = (1.2f + 2.8f * U(vrng)) * std::sqrt(k);
        float c = 0.12f + 0.14f * U(vrng);
        debris.push_back({x, y, 0.05f, std::cos(a) * std::cos(el) * v, std::sin(a) * std::cos(el) * v, std::sin(el) * v * 1.3f, 0,
                          3.0f + 3.0f * U(vrng), (0.03f + 0.06f * U(vrng) * U(vrng) + 0.02f) * std::sqrt(k), Color(c * 1.25f, c, c * 0.8f)});
    }
    craters.push_back({x, y, (0.22f + 0.2f * k) * (0.85f + 0.3f * U(vrng)), 0});
    if (craters.size() > 160) craters.erase(craters.begin());
}

void Game::heBlast(float x, float y, WeaponId w, Unit& src, int skipId) {
    const Weapon& W = WEAPONS[w];
    float cal = W.caliber;
    heEffect(x, y, cal);
    // lethal radii (m -> tiles). Inside ri nobody lives (a man in a hole: half the time); up to rk a man in the open
    // always falls; fragments reach rf, thinning out. Lying down cuts the risk to a third, a trench or foxhole to
    // about a fifteenth (British WW2 field studies); solid cover between him and the burst helps too.
    const float M = 1.0f / 4.5f;
    float ri = 0.02f * cal * M, rk = 0.045f * cal * M, rf = 0.16f * cal * M;
    for (auto& t : units) {
        if (!t.alive || t.id == skipId) continue;
        float cd = std::hypot(t.x - x, t.y - y);
        if (cd > rf + 4.0f) continue;
        if (t.kind == UK_INF) {
            int killed = 0;
            bool near = false;
            for (int i = (int)t.troops.size() - 1; i >= 0 && t.alive; i--) {
                const Soldier& m = t.troops[i];
                float d = std::hypot(m.x - x, m.y - y);
                if (d > rf) continue;
                near = true;
                int po = manPosture(t, i);
                float p;
                if (d < ri) p = po == PO_DUG ? 0.5f : 1.0f;
                else {
                    p = d < rk ? 1.0f : (rf - d) / (rf - rk) * (rf - d) / (rf - rk);
                    p *= po == PO_DUG ? 0.07f : (po == PO_PRONE ? 0.33f : (po == PO_CROUCH ? 0.7f : 1.0f));
                    if (m.cover && m.fixed && std::hypot(m.x - m.fx, m.y - m.fy) < 0.25f) {
                        float ax = m.cx - m.x, ay = m.cy - m.y, bx = x - m.x, by = y - m.y;
                        float la = std::hypot(ax, ay), lb = std::hypot(bx, by);
                        if (la < 0.06f || (lb > 0.01f && (ax * bx + ay * by) / (la * lb) > 0.35f)) p *= 1.0f - m.cstr;
                    }
                }
                if (frand(rng, 0, 1) < p) {
                    killMan(t, i, x, y, cal * (1.0f - d / rf));
                    killed++;
                }
            }
            if (near && t.alive) {
                t.shotAtT = time;
                if (killed) {
                    t.flash = 0.15f;
                    ftexts.push_back({t.x, t.y, 1.2f, "-" + std::to_string(killed), Color(1, 0.6f, 0.5f)});
                }
            }
        } else if (t.kind == UK_ATGUN) {
            if (cd > rf) continue;
            t.shotAtT = time;
            // the crew kneels behind the shield: a burst beside the gun hurts them, splinters from further off seldom
            float p = cd < rk ? 1.0f : 0.35f * (rf - cd) / (rf - rk) * (rf - cd) / (rf - rk);
            if (frand(rng, 0, 1) < p) damageUnit(t, src, w);
            if (cd < ri && t.alive) damageUnit(t, src, w);              // right on the gun
        } else if (t.arm.openTop && cd < rk + 0.4f && frand(rng, 0, 1) < 0.6f) {
            damageUnit(t, src, W_MG); // fragments into an open fighting compartment
        }
    }
}

// a player's shot at a point on the map (direct control)
void Game::fireAt(Unit& u, WeaponId w, float ax, float ay) {
    const Weapon& W = WEAPONS[w];
    float dx = ax - u.x, dy = ay - u.y, d = std::hypot(dx, dy);
    float maxR = W.range * 1.15f;
    if (d > maxR) { ax = u.x + dx / d * maxR; ay = u.y + dy / d * maxR; d = maxR; }
    // whatever is under the cross-hair (friend or foe: the player decides)
    Unit* tgt = nullptr;
    float best = 1e9f;
    for (auto& o : units) {
        if (!o.alive || o.id == u.id) continue;
        float od = std::hypot(o.x - ax, o.y - ay), r = o.kind == UK_VEHICLE ? 0.9f : 0.7f;
        if (o.kind == UK_INF) {
            r = 0.45f;
            for (auto& m : o.troops) od = std::min(od, std::hypot(m.x - ax, m.y - ay));
        }
        if (od < r && od < best) { best = od; tgt = &o; }
    }
    bool big = w >= W_GUN1;
    bool he = big && fireHE(u, tgt, w);
    if (tgt && !(he && tgt->kind != UK_VEHICLE)) { fire(u, w, tgt, -1); return; }
    // at the ground: a shell lands about there (the farther, the wider)
    float spread = (0.12f + d * (big ? 0.03f : 0.05f)) * (u.moving ? 2.0f : 1.0f) / std::max(0.4f, u.kind == UK_VEHICLE ? u.accK : 1.0f);
    float fx = d > 0.01f ? dx / d : 1.0f, fy = d > 0.01f ? dy / d : 0.0f;
    float along = frand(rng, -1, 1) * spread, across = frand(rng, -0.6f, 0.6f) * spread;
    float ex = std::clamp(ax + fx * along - fy * across, 0.1f, MAP_W - 0.1f);
    float ey = std::clamp(ay + fy * along + fx * across, 0.1f, MAP_H - 0.1f);
    float mx, my, mz;
    muzzle(u, w, mx, my, mz);
    Tracer trc{mx, my, ex, ey, big ? 0.18f : 0.08f, big ? 1.0f : (w == W_ATRIFLE ? 0.5f : 0.0f)};
    trc.z0 = mz; trc.z1 = 0.05f;
    tracers.push_back(trc);
    if (big) emitPuff(mx, my, mz, 0.22f + 0.04f * (w - W_GUN1), 1.4f, Color(0.78f, 0.76f, 0.72f, 0.55f), 0.25f, 0.35f);
    int bi = at((int)ex, (int)ey);
    bool bld = bi >= 0 && buildings[bi].alive && buildings[bi].owner != u.team && buildings[bi].type != B_TRENCH && buildings[bi].type != B_BELT;
    if (he) {
        Unit* veh = nullptr;
        for (auto& o : units)
            if (o.alive && o.kind == UK_VEHICLE && o.id != u.id && std::hypot(o.x - ex, o.y - ey) < 0.6f) { veh = &o; break; }
        heBlast(ex, ey, w, u, veh ? veh->id : -1);
        if (veh && veh->alive) damageUnit(*veh, u, w, true);
    } else if (big) {
        booms.push_back({ex, ey, 0.45f, 0.4f + 0.15f * (w - W_GUN1)});
        emitPuff(ex, ey, 0.05f, 0.3f, 2.0f, Color(0.42f, 0.36f, 0.28f, 0.6f), 0.5f, 0.3f);
    } else emitPuff(ex, ey, 0.03f, 0.08f, 0.8f, Color(0.5f, 0.44f, 0.34f, 0.6f), 0.3f, 0.05f);
    if (bld) hitBuilding(u, w, bi);
}

void Game::updateDirect(Unit& u, float dt) {
    u.hasMove = false;
    u.hasFace = false;
    u.target = -1;
    u.targetB = -1;
    u.moving = false;
    float aimA = std::atan2(u.dcAy - u.y, u.dcAx - u.x);
    bool stuck = u.kind == UK_VEHICLE && (u.immobile || u.stunT > 0);
    if (u.kind == UK_INF) {
        float l = std::hypot(u.dcMx, u.dcMy);
        u.running = u.dcSprint && l > 0.05f;
        if (l > 0.05f) {
            float sp = u.speed * stanceSpeed(u) * dt / std::max(1.0f, l);
            u.x += u.dcMx * sp;
            u.y += u.dcMy * sp;
            u.facing = std::atan2(u.dcMy, u.dcMx);
            u.trackPhase += sp * l;
            u.moving = true;
        }
        u.turret = aimA;
        if (!u.moving) u.facing = aimA;
    } else if (u.kind == UK_VEHICLE) {
        float thr = std::clamp(u.dcMx, -1.0f, 1.0f), steer = std::clamp(u.dcMy, -1.0f, 1.0f);
        if (!stuck) {
            if (std::fabs(steer) > 0.05f) {
                u.facing += steer * u.turnRate * dt;
                u.trackPhase += u.turnRate * dt * 0.2f;
            }
            if (std::fabs(thr) > 0.05f) {
                float sp = u.speed * thr * (thr < 0 ? 0.45f : 1.0f) * dt; // reverse is slow
                u.x += std::cos(u.facing) * sp;
                u.y += std::sin(u.facing) * sp;
                u.trackPhase += std::fabs(sp);
                u.moving = true;
            }
        }
        if (u.casemate || !u.hasTurret) u.turret = u.facing; // the whole vehicle aims
        else u.turret = rotateToward(u.turret, aimA, u.traverse * dt);
    } else { // an AT gun: the crew heaves the trail round
        if (!u.towed) u.facing = rotateToward(u.facing, aimA, u.turnRate * 0.5f * dt);
        u.turret = u.facing;
    }
    u.x = std::clamp(u.x, 0.5f, MAP_W - 0.2f);
    u.y = std::clamp(u.y, 0.3f, MAP_H - 0.3f);
    u.hasPost = true;
    u.postX = u.x;
    u.postY = u.y;
    if (u.kind == UK_VEHICLE && u.stunT > 0) return;
    if (u.running) return; // no shooting on the run
    float off = std::fabs(angDiff(u.turret, aimA));
    auto trigger = [&](WeaponId w, float& rl, bool held, float k, bool needAim) {
        if (!held || w == W_NONE || rl > 0) return;
        if (needAim && off > 0.12f) return;
        fireAt(u, w, u.dcAx, u.dcAy);
        u.lastFired = time;
        rl = WEAPONS[w].reload * frand(rng, 0.9f, 1.15f) * k;
    };
    bool main = (u.dcFire & 1) != 0, mg = (u.dcFire & 2) != 0;
    if (u.kind == UK_INF) { // the whole squad fires where its leader points
        trigger(u.w1, u.rl1, main || mg, 1, false);
        trigger(u.w2, u.rl2, main || mg, 1, false);
        trigger(u.w3, u.rl3, main || mg, 1, false);
        return;
    }
    bool gunMain = u.w1 >= W_GUN1;
    if (!(u.kind == UK_VEHICLE && u.gunOut)) trigger(u.w1, u.rl1, gunMain ? main : (main || mg), u.kind == UK_VEHICLE ? u.reloadK : 1, true);
    if (u.w2 != W_NONE && off < 0.35f) trigger(u.w2, u.rl2, gunMain ? mg : (main || mg), u.twinMG ? 0.6f : 1.0f, false);
}
