#include "game.h"
#include "lang.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

const int DX[4] = {1, 0, -1, 0};
const int DY[4] = {0, 1, 0, -1};
int MAP_W = MAP_W_SP;

// versus: what can be researched, in the order of the single-player unlocks
const ResearchDef RESEARCH[RS_COUNT] = {
    {N_("Half-tracks"), 0, 300, 45, -1},
    {N_("Gun: %s"), 2, 400, 60, -1},
    {N_("Medium hull, torsion bar suspension"), 0, 600, 75, -1},
    {N_("%s, cast turrets"), 3, 800, 90, RS_GUN2},
    {N_("%s, wide tracks"), 4, 1100, 105, RS_GUN3},
    {N_("Heavy hull, large turret"), 0, 1400, 120, RS_MEDIUM},
    {N_("Gun: %s"), 5, 1500, 120, RS_GUN4},
};

void applyResearch(Tech& t, int r) {
    switch (r) {
        case RS_HALFTRACK: t.halftrack = true; break;
        case RS_GUN2: t.gunTier = std::max(t.gunTier, 2); break;
        case RS_MEDIUM: t.medium = true; t.torsion = true; break;
        case RS_GUN3: t.gunTier = std::max(t.gunTier, 3); t.cast = true; break;
        case RS_GUN4: t.gunTier = std::max(t.gunTier, 4); t.wide = true; break;
        case RS_HEAVY: t.heavy = true; t.large = true; break;
        case RS_GUN5: t.gunTier = 5; break;
        default: break;
    }
}

std::string researchName(int r, Faction f) {
    const ResearchDef& R = RESEARCH[r];
    return R.gunTier > 0 ? trf(R.name, gunName(R.gunTier, f)) : std::string(tr(R.name));
}

float frand(std::mt19937& r, float a, float b) {
    std::uniform_real_distribution<float> d(a, b);
    return d(r);
}

std::string fmtTime(float s) {
    if (s < 0) s = 0;
    int t = (int)std::ceil(s);
    char buf[32];
    snprintf(buf, sizeof buf, "%02d:%02d", t / 60, t % 60);
    return buf;
}

int defaultLimit(Item out) {
    switch (out) {
        case I_STEEL: return 0;               // raw steel is used everywhere - never pause on it
        case I_RIFLE: return 60;
        case I_MG: case I_ATRIFLE: return 12;
        case I_GUN1: case I_GUN2: case I_GUN3: case I_GUN4: case I_GUN5: case I_ENGINE: return 6;
        case I_CASTING: return 8;
        default: return 40;
    }
}

// ============================================================ setup
static unsigned freshSeed() {
    std::random_device rd;
    unsigned seed = rd() ^ (unsigned)std::chrono::steady_clock::now().time_since_epoch().count();
    return seed ? seed : 1;
}

// a side's starting factory: the HQ, the designs, a little stock and two squads at the rally point
static void startSide(Game& g, int s) {
    Side& S = g.sd[s];
    g.place(B_HQ, g.sideTX(s, HQ_X, 3), g.sideTY(s, HQ_Y, 3), Game::sideDir(s, 0), true, s);
    S.designs = defaultDesigns(S.faction);
    S.squads = defaultSquads(S.faction);
    S.stock.fill(0);
    S.stock[I_RIFLE] = 5;
    S.trainOrder = {{I_ORE, 2}, {I_COAL, 2}, {I_WOOD, 1}};
    S.rallyX = g.sideX(s, 52.5f);
    S.rallyY = g.sideY(s, 26.5f);
    // two squads already at the front
    for (int i = 0; i < 2; i++) {
        Unit& u = g.spawnSquad(S.squads[0], s);
        u.x = g.sideX(s, 52.5f + (i - 0.5f) * 2.0f);
        u.y = g.sideY(s, 26.5f + (i == 0 ? -3.0f : 3.0f));
        u.hasMove = false;
    }
}

void Game::init(Faction f, unsigned seed) {
    *this = Game();
    MAP_W = MAP_W_SP;
    sd[0].faction = f;
    sd[1].faction = f == F_GERMANY ? F_USSR : F_GERMANY;
    rng.seed((unsigned)(f * 7919 + 42));
    if (seed == 0) seed = freshSeed();
    mapSeed = seed;
    grid.assign(MAP_W * MAP_H, -1);
    genBattlefield(MAP_W);
    buildCover();
    startSide(*this, 0);
    planWave();
    notify(0, f == F_GERMANY ? tr("You command the German arsenal. Build a factory, arm your men, hold the line.")
                             : tr("You command the Soviet arsenal. Build a factory, arm your men, hold the line."),
           Color(1, 0.9f, 0.5f));
    notify(0, tr("Open Help (F1) for a quick start guide."), Color(0.8f, 0.9f, 1));
    notify(0, mapReport, Color(0.85f, 0.95f, 0.75f));
}

void Game::initVersus(Faction f0, unsigned seed) {
    *this = Game();
    MAP_W = MAP_W_VS;
    versus = true;
    sd[0].faction = f0;
    sd[1].faction = f0 == F_GERMANY ? F_USSR : F_GERMANY;
    rng.seed(seed * 2654435761u + 99);
    mapSeed = seed ? seed : 1;
    grid.assign(MAP_W * MAP_H, -1);
    // one half of the battlefield, then the same ground turned round for the other side
    genBattlefield(MAP_W / 2);
    int H = MAP_W / 2;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < H; x++) decor[(MAP_H - 1 - y) * MAP_W + (MAP_W - 1 - x)] = decor[y * MAP_W + x];
    for (size_t i = 0, n = ruins.size(); i < n; i++) {
        Ruin r = ruins[i];
        ruins.push_back({MAP_W - r.x - r.w, MAP_H - r.y - r.h, r.w, r.h, r.seed});
    }
    for (size_t i = 0, n = wire.size(); i < n; i++) wire.push_back({MAP_W - wire[i].x, MAP_H - wire[i].y, wire[i].gap});
    for (size_t i = 0, n = hedgehogs.size(); i < n; i++) hedgehogs.push_back({MAP_W - hedgehogs[i].x, MAP_H - hedgehogs[i].y, hedgehogs[i].ang + PI_F});
    for (size_t i = 0, n = lanes.size(); i < n; i++) {
        auto l = lanes[i];
        for (auto& p : l) p = {MAP_W - p.first, MAP_H - p.second};
        lanes.push_back(l);
    }
    buildCover();
    for (int s = 0; s < 2; s++) startSide(*this, s);
    for (int s = 0; s < 2; s++) {
        notify(s, sd[s].faction == F_GERMANY ? tr("You command the German arsenal. Take the enemy headquarters, hold your own.")
                                             : tr("You command the Soviet arsenal. Take the enemy headquarters, hold your own."),
               Color(1, 0.9f, 0.5f));
        notify(s, tr("Research new weapons in the Research window. The ministry sends money every few minutes."), Color(0.8f, 0.9f, 1));
        notify(s, mapReport, Color(0.85f, 0.95f, 0.75f));
    }
}

void Game::notify(int s, const std::string& text, Color c) {
    std::deque<Message>& log = sd[s & 1].log;
    log.push_back({text, 0, c});
    while (log.size() > 8) log.pop_front();
}

// ============================================================ queries
int Game::workersNeeded(int s) const {
    int n = 0;
    for (auto& b : buildings)
        if (b.alive && b.owner == s) n += BDEFS[b.type].workers;
    return n;
}
float Game::workEff(int s) const {
    int need = workersNeeded(s);
    if (need <= 0) return 1.0f;
    float e = std::min(1.0f, (float)sd[s].workers / need);
    if (sd[s].money <= 0) e *= 0.5f; // unpaid workers slack off
    return e;
}
int Game::incomePerMin(int s) const { return 220 + 20 * (versus ? sd[s].grants : wavesSurvived); }
int Game::upkeepPerMin(int s) const {
    // gun crews and tank crews (plus fuel) cost money too - an army cannot grow for free
    int army = 0;
    for (auto& u : units)
        if (u.alive && u.team == s) army += u.kind == UK_ATGUN ? 5 : (u.kind == UK_VEHICLE ? 8 : 0);
    return sd[s].workers * 2 + menCount(s) + sd[s].trucks * 2 + army;
}
int Game::menCount(int s) const {
    int n = 0;
    for (auto& u : units)
        if (u.alive && u.team == s && u.kind == UK_INF) n += u.men;
    return n;
}
Unit* Game::unitById(int id) {
    if (id <= 0) return nullptr;
    for (auto& u : units)
        if (u.id == id && u.alive) return &u;
    return nullptr;
}
int Game::unitIndex(int id) const {
    for (int i = 0; i < (int)units.size(); i++)
        if (units[i].id == id && units[i].alive) return i;
    return -1;
}
int Game::hqIndex(int s) const {
    for (int i = 0; i < (int)buildings.size(); i++)
        if (buildings[i].alive && buildings[i].type == B_HQ && buildings[i].owner == s) return i;
    return -1;
}

// ============================================================ battlefield props
static float hashf(int a, int b) {
    unsigned h = (unsigned)(a * 73856093 ^ b * 19349663) + 0x9e3779b9u;
    h = (h ^ (h >> 15)) * 2246822519u;
    h = (h ^ (h >> 13)) * 3266489917u;
    return ((h ^ (h >> 16)) & 0xffffff) / 16777215.0f;
}

// smooth value noise over the map for one battlefield (clumps of woods, shelled ground)
static float mapNoise(float x, float y, unsigned seed) {
    int ix = (int)std::floor(x), iy = (int)std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int sa = (int)(seed % 7919u), sb = (int)((seed / 7919u) % 7919u);
    float a = hashf(ix + sa, iy + sb), b = hashf(ix + 1 + sa, iy + sb), c = hashf(ix + sa, iy + 1 + sb), d = hashf(ix + 1 + sa, iy + 1 + sb);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

// A new battlefield from mapSeed: the road's course, villages and farms, woods, hedgerows, farm lanes,
// shelled ground, the wire and the obstacles all change from game to game.
void Game::genBattlefield(int genW) {
    std::mt19937 mr(mapSeed);
    auto U = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(mr); };
    auto I = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(mr); };
    ruins.clear(); wire.clear(); hedgehogs.clear(); lanes.clear();
    decor.assign(MAP_W * MAP_H, 0);
    auto D = [&](int x, int y) -> uint8_t& { return decor[y * MAP_W + x]; };
    unsigned ns = mr();

    // ---- the road: where it crosses the map and how much it winds
    roadA1 = U(1.5f, 7.0f); roadF1 = U(0.035f, 0.095f); roadP1 = U(0, 2 * PI_F);
    roadA2 = U(0.4f, 3.0f); roadF2 = U(0.12f, 0.26f); roadP2 = U(0, 2 * PI_F);
    float swing = roadA1 + roadA2;
    roadC = std::clamp(MAP_H * 0.5f + U(-10, 10), 5 + swing, MAP_H - 5 - swing);
    if (genW < MAP_W) { // versus: the road runs through the map's centre, so turned round it joins up with itself
        roadC = MAP_H * 0.5f;
        roadP1 = -roadF1 * MAP_W * 0.5f;
        roadP2 = -roadF2 * MAP_W * 0.5f;
    }

    // ---- what kind of country: open or wooded, lightly or heavily shelled, many hedges or few
    float woodAmt = U(0, 1), shellAmt = U(0.15f, 1), hedgeAmt = U(0, 1);
    float woodT = 0.80f - 0.22f * woodAmt;
    int woodTiles = 0;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < genW; x++) {
            float r = U(0, 1);
            uint8_t d = 0;
            bool edge = y < 2 || y >= MAP_H - 2;
            if (x >= FRONT_X + 1) {
                float wn = mapNoise(x * 0.11f, y * 0.11f, ns) * 0.65f + mapNoise(x * 0.31f, y * 0.31f, ns + 1) * 0.35f;
                bool inWood = wn > woodT && x > FRONT_X + 6;
                float sh = std::clamp((mapNoise(x * 0.14f, y * 0.14f, ns + 2) - 0.35f) * 2.5f, 0.0f, 1.0f);
                float crater = (0.012f + 0.10f * shellAmt * sh) * (x < FRONT_X + 20 ? 1.3f : 0.8f);
                if (edge && r < 0.35f) d = 5;                         // pines along the map edge
                else if (inWood) {                                    // a wood: a tree on most tiles
                    float q = U(0, 1);
                    d = q < 0.42f ? 4 : (q < 0.72f ? 5 : (q < 0.88f ? 2 : (sh > 0.5f ? DC_STUMP : 0)));
                    woodTiles++;
                } else if (wn > woodT - 0.05f && x > FRONT_X + 6 && r < 0.3f) d = 2; // brush round its edge
                else if (r < crater) d = 1;                          // shell crater
                else if (r < crater + 0.03f) d = 2;                  // bush
                else if (r < crater + 0.042f) d = 4;                 // lone tree
                else if (r < crater + 0.054f) d = DC_ROCK;
                else if (r < crater + 0.054f + 0.03f * sh && x < FRONT_X + 26) d = DC_STUMP; // shell-shattered trees
            } else if (x > 3) {
                if (edge && r < 0.18f) d = 5;
                else if (r < 0.010f) d = 2;
                else if (r < 0.016f) d = 4;
            }
            D(x, y) = d;
        }

    // ---- hedgerows along field boundaries, mostly across the line of advance
    int nHedge = 1 + (int)std::lround(hedgeAmt * 4);
    for (int k = 0; k < nHedge; k++) {
        float amp = U(0.4f, 2.4f), fr = U(0.08f, 0.22f), ph = U(0, 2 * PI_F), gapP = U(0.08f, 0.3f);
        if (U(0, 1) < 0.72f) { // north-south
            int hx = I(FRONT_X + 14, genW - 5), y0 = I(1, MAP_H / 3), y1 = I(MAP_H * 2 / 3, MAP_H - 2);
            int every = I(4, 7);
            for (int y = y0; y <= y1; y++) {
                int x = hx + (int)std::lround(amp * std::sin(y * fr + ph));
                if (x < FRONT_X + 1 || x >= genW) continue;
                if (U(0, 1) > gapP && (y / every + k) % 4 != 0) D(x, y) = DC_HEDGE;
            }
        } else { // a stretch east-west
            int hy = I(3, MAP_H - 4), x0 = I(FRONT_X + 8, genW - 14), len = I(8, 24);
            for (int x = x0; x < std::min(genW, x0 + len); x++) {
                int y = hy + (int)std::lround(amp * 0.5f * std::sin(x * fr + ph));
                if (y < 1 || y >= MAP_H - 1) continue;
                if (U(0, 1) > gapP && (x / 6 + k) % 4 != 0) D(x, y) = DC_HEDGE;
            }
        }
    }

    // ---- ruins: a house is a walled rectangle; its ground is cleared round it
    auto overlapsRuin = [&](float x, float y, float w, float h) {
        for (auto& r : ruins)
            if (x < r.x + r.w + 0.8f && x + w > r.x - 0.8f && y < r.y + r.h + 0.8f && y + h > r.y - 0.8f) return true;
        return false;
    };
    auto addRuin = [&](float hx, float hy, float w, float h) {
        if (hx < FRONT_X + 4 || hx + w > genW - 1 || hy < 1 || hy + h > MAP_H - 1) return false;
        if (overlapsRuin(hx, hy, w, h)) return false;
        for (int y = (int)hy; y <= (int)(hy + h); y++)
            for (int x = (int)hx; x <= (int)(hx + w); x++)
                if (inMap(x, y) && D(x, y) == DC_ROAD) return false;
        ruins.push_back({hx, hy, w, h, I(0, 99999)});
        for (int y = (int)hy - 1; y <= (int)(hy + h) + 1; y++)
            for (int x = (int)hx - 1; x <= (int)(hx + w) + 1; x++)
                if (inMap(x, y) && D(x, y) != DC_ROAD) D(x, y) = (x >= hx && x < hx + w && y >= hy && y < hy + h) ? DC_RUIN : 0;
        return true;
    };
    // a farmstead: house and barn side by side
    auto addFarm = [&](float cx, float cy) {
        bool ok = addRuin(cx - 2.2f, cy - 0.9f, 2.0f + U(0, 0.6f), 1.5f + U(0, 0.5f));
        if (addRuin(cx + 0.6f, cy - 1.4f + U(-0.4f, 0.4f), 1.6f + U(0, 0.5f), 2.4f + U(0, 0.6f))) ok = true;
        return ok;
    };

    // ---- the road clears everything in its way
    auto markRoad = [&]() {
        for (int x = FRONT_X - 1; x < genW; x++)
            for (int y = 0; y < MAP_H; y++)
                if (std::fabs(y + 0.5f - roadY(x + 0.5f)) < 1.3f) D(x, y) = DC_ROAD;
    };
    markRoad();

    // ---- farm lanes off the road, north or south, often ending at a farm
    int nLane = I(0, 2), farms = 0;
    for (int l = 0; l < nLane; l++) {
        float x = U(FRONT_X + 12, genW - 10), y = roadY(x), dir = U(0, 1) < 0.5f ? -1.0f : 1.0f;
        float len = U(8, 26), drift = U(-0.5f, 0.5f);
        std::vector<std::pair<float, float>> pts;
        pts.push_back({x, y});
        y += dir * 1.2f;
        for (float t = 0; t < len; t += 1.0f) {
            drift = std::clamp(drift + U(-0.25f, 0.25f), -0.7f, 0.7f);
            x += drift;
            y += dir;
            if (y < 1 || y > MAP_H - 1 || x < FRONT_X + 6 || x > genW - 2) break;
            pts.push_back({x, y});
        }
        if (pts.size() < 4) continue;
        for (size_t i = 0; i + 1 < pts.size(); i++) // clear the lane's tiles
            for (int k = 0; k <= 4; k++) {
                float px = pts[i].first + (pts[i + 1].first - pts[i].first) * k / 4, py = pts[i].second + (pts[i + 1].second - pts[i].second) * k / 4;
                for (int oy = -1; oy <= 1; oy++)
                    for (int ox = -1; ox <= 1; ox++) {
                        int tx = (int)std::floor(px + ox * 0.45f), ty = (int)std::floor(py + oy * 0.45f);
                        if (inMap(tx, ty) && D(tx, ty) != DC_RUIN) D(tx, ty) = DC_ROAD;
                    }
            }
        lanes.push_back(pts);
        auto e = pts.back();
        if (e.second > 4 && e.second < MAP_H - 4 && addFarm(e.first + 0.3f, e.second + dir * 2.6f)) farms++;
    }

    // ---- villages strung along the road
    int nVil = I(1, 3), villages = 0;
    std::vector<float> vxs;
    for (int tries = 0; tries < 40 && (int)vxs.size() < nVil; tries++) {
        float vx = U(FRONT_X + 15, genW - 9);
        bool far = true;
        for (float o : vxs) if (std::fabs(o - vx) < 16) far = false;
        if (far) vxs.push_back(vx);
    }
    for (float vx : vxs) {
        int n = I(3, 8), built = 0;
        float gap = U(3.2f, 4.2f);
        for (int k = 0; k < n; k++) {
            float w = U(1.8f, 3.2f), h = U(1.4f, 2.4f);
            float hx = vx + (k / 2 - (n - 1) / 4.0f) * gap + U(-0.5f, 0.5f);
            float side = k % 2 ? 1.0f : -1.0f;
            float off = U(1.9f, 2.8f) + (U(0, 1) < 0.25f ? 3.2f : 0.0f); // some stand back from the road
            float hy = roadY(hx + w * 0.5f) + side * off - (side < 0 ? h : 0);
            if (addRuin(hx, hy, w, h)) built++;
        }
        if (built > 0) villages++;
    }
    // ---- lone farmsteads out in the fields
    for (int f = I(0, 2); f > 0; f--)
        for (int tries = 0; tries < 20; tries++) {
            float cx = U(FRONT_X + 12, genW - 6), cy = U(5, MAP_H - 5);
            if (std::fabs(cy - roadY(cx)) < 6) continue;
            if (addFarm(cx, cy)) { farms++; break; }
        }

    // ---- barbed wire across no-man's land (sometimes a second belt), open at the road and cut in places
    int belts = U(0, 1) < 0.35f ? 2 : 1;
    float wireX = U(FRONT_X + 8, FRONT_X + 14), wire2X = 0;
    for (int b = 0; b < belts; b++) {
        float bx = b == 0 ? wireX : wireX + U(6, 14);
        if (b == 1) wire2X = bx;
        float amp = U(0.4f, 2.0f), fr = U(0.15f, 0.45f), ph = U(0, 2 * PI_F), gapP = U(0.06f, 0.2f);
        float y0 = b == 0 ? 1.5f : U(1.5f, MAP_H * 0.4f), y1 = b == 0 ? MAP_H - 1.0f : U(MAP_H * 0.6f, MAP_H - 1.0f);
        bool first = true;
        for (float y = y0; y < y1; y += 0.9f) {
            float x = bx + amp * std::sin(y * fr + ph);
            int tx = (int)x, ty = (int)y;
            bool blocked = inMap(tx, ty) && (D(tx, ty) == DC_RUIN || D(tx, ty) == DC_ROAD);
            bool gap = first || std::fabs(y - roadY(x)) < 2.0f || blocked || U(0, 1) < gapP; // first: no strand to the last belt
            wire.push_back({x, y, gap});
            first = false;
        }
    }
    // ---- anti-tank hedgehogs: a line in front of the wire, or strewn along the road
    int nHog = I(8, 30);
    bool alongRoad = U(0, 1) < 0.3f;
    for (int i = 0; i < nHog; i++) {
        float x, y;
        if (alongRoad) { x = U(FRONT_X + 8, FRONT_X + 30); y = roadY(x) + (U(0, 1) < 0.5f ? -1 : 1) * U(1.6f, 3.5f); }
        else { x = wireX + U(1.5f, 4.5f); y = U(2, MAP_H - 2); }
        int tx = (int)x, ty = (int)y;
        if (!inMap(tx, ty) || std::fabs(y - roadY(x)) < 1.6f || D(tx, ty) == DC_RUIN) continue;
        hedgehogs.push_back({x, y, U(0, 3)});
    }

    // ---- what the scouts report
    float wf = woodTiles / (float)((genW - FRONT_X) * MAP_H);
    // (in the player's language; each piece is a whole phrase so the Polish reads naturally)
    mapReport = trf("Scouts: %s, %s; %s%s; %s%s.",
                    wf < 0.04f ? tr("open fields") : (wf < 0.12f ? tr("copses and fields") : tr("thick woods")),
                    shellAmt < 0.45f ? tr("lightly shelled") : (shellAmt < 0.75f ? tr("cratered") : tr("heavily shelled")),
                    trn(villages, "the road runs through %d village", "the road runs through %d villages").c_str(),
                    farms ? (farms == 1 ? tr(", a farm off the road") : tr(", farms off the road")) : "",
                    belts == 2 ? tr("two belts of wire") : tr("a belt of wire"), nHedge >= 4 ? tr(", many hedgerows") : "");
    (void)wire2X;
}

// cover objects on the battlefield, where the props are drawn (same jitter as draw.cpp)
void Game::buildCover() {
    auto D = [&](int x, int y) -> uint8_t& { return decor[y * MAP_W + x]; };
    coverStatic.clear();
    auto dh = [](int x, int y) {
        unsigned h = (unsigned)(x * 374761393 + y * 668265263);
        h = (h ^ (h >> 13)) * 1274126177u;
        return (h & 0xffff) / 65535.0f;
    };
    int xEnd = versus ? MAP_W - FRONT_X + 1 : MAP_W; // (versus: both factory grounds left out alike)
    for (int y = 0; y < MAP_H; y++)
        for (int x = FRONT_X - 1; x < xEnd; x++) {
            uint8_t d = D(x, y);
            float cx = x + 0.3f + 0.4f * dh(x, y + 5), cy = y + 0.3f + 0.4f * dh(x + 9, y);
            switch (d) {
                case 1: coverStatic.push_back({cx, cy, 0.45f, 0.3f, true}); break;           // crater
                case 2: coverStatic.push_back({cx, cy, 0.2f, 0.25f, false}); break;          // bush (hides more than it stops)
                case 4: case 5: coverStatic.push_back({cx, cy, 0.3f, 0.08f, false}); break;  // tree trunk
                case DC_ROCK: coverStatic.push_back({cx, cy, 0.55f, 0.28f, false}); break;
                case DC_STUMP: coverStatic.push_back({cx, cy, 0.4f, 0.1f, false}); break;
                case DC_HEDGE:
                    coverStatic.push_back({x + 0.5f, y + 0.25f, 0.35f, 0.25f, false});
                    coverStatic.push_back({x + 0.5f, y + 0.75f, 0.35f, 0.25f, false});
                    break;
                default: break;
            }
        }
    for (auto& r : ruins) { // along the broken walls, inside and out
        auto run = [&](float ax, float ay, float bx, float by) {
            float len = std::hypot(bx - ax, by - ay);
            int n = std::max(1, (int)(len / 0.6f));
            for (int i = 0; i <= n; i++) coverStatic.push_back({ax + (bx - ax) * i / n, ay + (by - ay) * i / n, 0.65f, 0.1f, false});
        };
        run(r.x, r.y, r.x + r.w, r.y); run(r.x + r.w, r.y, r.x + r.w, r.y + r.h);
        run(r.x + r.w, r.y + r.h, r.x, r.y + r.h); run(r.x, r.y + r.h, r.x, r.y);
    }
    for (auto& h : hedgehogs) coverStatic.push_back({h.x, h.y, 0.3f, 0.3f, false});
}

// ============================================================ building
bool Game::canPlace(BType t, int x, int y, int dir, std::string* why, int s) const {
    const BuildingDef& d = BDEFS[t];
    auto fail = [&](const char* s) { if (why) *why = s; return false; };
    if (x < 0 || y < 0 || x + d.w > MAP_W || y + d.h > MAP_H) return fail(tr("Out of bounds"));
    int lx = sideTX(s, x, d.w); // the column as the side sees it: the railway on the left, the front on the right
    if (lx < 2) return fail(tr("That is the railway"));
    for (int j = 0; j < d.h; j++)
        for (int i = 0; i < d.w; i++)
            if (grid[(y + j) * MAP_W + (x + i)] >= 0) return fail(tr("Tile occupied"));
    for (int j = 0; j < d.h; j++)
        for (int i = 0; i < d.w; i++)
            if (decor[(y + j) * MAP_W + (x + i)] == DC_RUIN) return fail(tr("Ruins in the way"));
    if (t == B_TRENCH) {
        if (lx < FRONT_X) return fail(tr("Trenches go on the front line (east of the factory)"));
        if (versus && lx + d.w > MAP_W / 2) return fail(tr("Trenches go on your own half of the battlefield"));
    } else if (lx + d.w > FRONT_X) {
        return fail(tr("Too close to the front - build inside the factory grounds"));
    }
    if (t == B_PLATFORM && lx != 2) return fail(tr("Platforms must touch the railway"));
    if (sd[s].money < d.cost) return fail(tr("Not enough money"));
    return true;
}

int Game::place(BType t, int x, int y, int dir, bool free, int s) {
    if (!free && !canPlace(t, x, y, dir, nullptr, s)) return -1;
    const BuildingDef& d = BDEFS[t];
    if (!free) sd[s].money -= d.cost;
    Building b;
    b.type = t;
    b.owner = s;
    b.x = x; b.y = y; b.w = d.w; b.h = d.h;
    b.dir = dir;
    b.hp = d.hp;
    if (t == B_PLATFORM) b.filter = I_ORE;
    auto rs = recipesFor(t);
    if (!rs.empty()) b.recipe = rs[0];
    if (b.recipe >= 0) b.limit = defaultLimit(RECIPES[b.recipe].out);
    if (t == B_ASSEMBLY) b.design = sd[s].designs.empty() ? -1 : 0;
    int idx = -1;
    for (int i = 0; i < (int)buildings.size(); i++)
        if (!buildings[i].alive) { idx = i; break; }
    if (idx < 0) { idx = (int)buildings.size(); buildings.push_back(b); }
    else buildings[idx] = b;
    for (int j = 0; j < d.h; j++)
        for (int i = 0; i < d.w; i++) grid[(y + j) * MAP_W + (x + i)] = idx;
    return idx;
}

void Game::demolish(int idx, bool refund) {
    if (idx < 0 || idx >= (int)buildings.size()) return;
    Building& b = buildings[idx];
    if (!b.alive) return;
    if (refund) {
        if (b.type == B_HQ) return;
        sd[b.owner].money += BDEFS[b.type].cost / 2;
    }
    for (int j = 0; j < b.h; j++)
        for (int i = 0; i < b.w; i++) grid[(b.y + j) * MAP_W + (b.x + i)] = -1;
    b.alive = false;
    if (b.type == B_BELT) clearBelt(idx);
}

// ============================================================ factory
bool Game::accepts(const Building& b, Item it) const {
    if (it == I_NONE || !b.alive) return false;
    if (b.type == B_HQ) return true;
    if (b.type == B_ASSEMBLY) return b.designValid && b.need[it] > 0 && b.in[it] < b.need[it] * 2; // room for the next set
    if (isMachine(b.type) && b.recipe >= 0) {
        for (auto& p : RECIPES[b.recipe].in)
            if (p.first == it) return b.in[it] < p.second * 2 + 2;
    }
    return false;
}

void Game::insertItem(Building& b, Item it) {
    if (b.type == B_HQ) sd[b.owner].stock[it]++;
    else b.in[it]++;
}

bool Game::beltCanEnter(const Building& belt, int lane, float pos) const {
    const auto& v = belt.lane[lane & 1];
    if (v.size() >= 4) return false;
    for (auto& i : v)
        if (std::fabs(i.pos - pos) < BELT_SPACING - 0.001f) return false;
    return true;
}

void Game::beltInsert(Building& belt, int lane, Item it, float pos) {
    auto& v = belt.lane[lane & 1];
    BeltItem bi{it, pos};
    auto where = std::find_if(v.begin(), v.end(), [&](const BeltItem& o) { return o.pos < pos; });
    v.insert(where, bi);
}

int Game::beltFreeLane(const Building& belt, float pos) {
    bool ok0 = beltCanEnter(belt, 0, pos), ok1 = beltCanEnter(belt, 1, pos);
    if (ok0 && ok1) {
        size_t n0 = belt.lane[0].size(), n1 = belt.lane[1].size();
        if (n0 != n1) return n0 < n1 ? 0 : 1;
        return (belt.x + belt.y) & 1; // deterministic, keeps the battle RNG untouched
    }
    return ok0 ? 0 : (ok1 ? 1 : -1);
}

bool Game::beltFeeds(int x, int y, int intoDir) const {
    int i = at(x, y);
    return i >= 0 && buildings[i].alive && buildings[i].type == B_BELT && buildings[i].dir == intoDir;
}

// Push an item travelling in direction fromDir onto tile (tx,ty).
// Belts work like Factorio: straight on and round a curve an item keeps its lane; a belt joining another from
// the side (side-loading) puts everything onto the near lane of that belt.
bool Game::pushToTile(int tx, int ty, Item it, int fromDir, int srcIdx, int lane) {
    int ti = at(tx, ty);
    if (ti < 0 || ti == srcIdx) return false;
    Building& t = buildings[ti];
    if (t.type == B_BELT) {
        if (t.dir == (fromDir + 2) % 4) return false; // head-on
        int ln = lane;
        float pos = 0.0f;
        if (t.dir != fromDir) {
            // from the side: a curve if nothing else feeds this belt from behind or from the other side
            bool fromBelt = srcIdx >= 0 && buildings[srcIdx].type == B_BELT;
            int bx = tx - DX[t.dir], by = ty - DY[t.dir];
            int ox = tx + DX[fromDir], oy = ty + DY[fromDir]; // the far side
            bool curve = fromBelt && !beltFeeds(bx, by, t.dir) && !beltFeeds(ox, oy, (fromDir + 2) % 4);
            if (!curve) {
                ln = fromDir == (t.dir + 1) % 4 ? 0 : 1; // coming from the left side -> left lane
                pos = 0.5f;
            }
        }
        if (ln < 0) ln = beltFreeLane(t, pos);
        if (ln < 0 || !beltCanEnter(t, ln, pos)) return false;
        beltInsert(t, ln, it, pos);
        return true;
    }
    if (accepts(t, it)) {
        insertItem(t, it);
        return true;
    }
    return false;
}

void Game::outputMachine(int idx) {
    Building& b = buildings[idx];
    // collect output item types
    Item outs[I_COUNT];
    int nOut = 0;
    for (int i = 1; i < I_COUNT; i++)
        if (b.out[i] > 0) outs[nOut++] = (Item)i;
    if (nOut == 0) return;
    // perimeter tiles with outward direction
    auto tryTile = [&](int tx, int ty, int d) {
        int ti = at(tx, ty);
        if (ti < 0) return;
        Building& t = buildings[ti];
        if (t.type != B_BELT) return; // machines feed only belts (inserters pull by themselves)
        if (t.dir != d) return; // only belts pointing straight away take output (not ones passing by)
        Item it = outs[b.rr++ % nOut];
        if (b.out[it] <= 0) return;
        if (pushToTile(tx, ty, it, d, idx, -1)) b.out[it]--;
    };
    for (int i = 0; i < b.w; i++) {
        tryTile(b.x + i, b.y - 1, 3);
        tryTile(b.x + i, b.y + b.h, 1);
    }
    for (int j = 0; j < b.h; j++) {
        tryTile(b.x - 1, b.y + j, 2);
        tryTile(b.x + b.w, b.y + j, 0);
    }
}

void Game::updateMachine(int idx, float dt, float eff) {
    Building& b = buildings[idx];
    Side& S = sd[b.owner];
    const std::vector<Design>& designs = S.designs;
    if (b.type == B_ASSEMBLY) {
        if (b.design < 0 || b.design >= (int)designs.size()) {
            b.designValid = false;
            b.status = N_("No design selected"); // (English: the status light and test logs read it; shown with tr())
            return;
        }
        DesignStats s = computeStats(designs[b.design], S.tech, S.faction);
        b.designValid = s.errors.empty();
        b.need = s.bom;
        b.buildTime = s.buildTime;
        b.moneyCost = s.moneyCost;
        if (!b.working) {
            if (!b.designValid) { b.status = N_("Design not buildable"); return; }
            for (int i = 1; i < I_COUNT; i++)
                if (b.in[i] < b.need[i]) { b.status = N_("Collecting parts"); return; }
            if (S.money < b.moneyCost) { b.status = N_("Awaiting funds"); return; }
            S.money -= b.moneyCost;
            for (int i = 1; i < I_COUNT; i++) b.in[i] -= b.need[i];
            b.working = true;
            b.progress = 0;
        }
        b.status = N_("Assembling");
        b.progress += dt * eff * b.prodEff / std::max(1.0f, b.buildTime);
        if (b.progress >= 1) {
            b.working = false;
            b.progress = 0;
            b.prodEff = std::min(1.0f, b.prodEff + 0.05f);
            // out of the side facing the front
            float ex = b.owner == 0 ? b.x + b.w + 0.6f : b.x - 0.6f;
            spawnVehicle(designs[b.design], ex, b.y + b.h * 0.5f, b.owner);
            S.vehiclesBuilt++;
            notify(b.owner, trf("%s rolled off the line!", designs[b.design].name.c_str()), Color(0.6f, 1, 0.6f));
        }
        return;
    }
    if (b.recipe < 0) { b.status = N_("No recipe"); return; }
    const Recipe& r = RECIPES[b.recipe];
    if (r.gunTier > S.tech.gunTier) { b.status = N_("Calibre not unlocked yet"); return; }
    if (!b.working) {
        if (b.out[r.out] + r.outN > MACHINE_OUT_CAP) { b.status = N_("Output full"); return; }
        if (b.limit > 0 && S.stock[r.out] >= b.limit) { b.status = N_("Paused: HQ stock limit"); return; }
        for (auto& p : r.in)
            if (b.in[p.first] < p.second) { b.status = N_("Waiting for input"); return; }
        for (auto& p : r.in) b.in[p.first] -= p.second;
        b.working = true;
        b.progress = 0;
    }
    b.status = eff < 0.999f ? N_("Working (short of workers)") : N_("Working");
    b.progress += dt * eff * b.prodEff / r.time;
    if (b.progress >= 1) {
        b.out[r.out] += r.outN;
        S.produced[r.out] += r.outN;
        b.working = false;
        b.progress = 0;
        b.prodEff = std::min(1.0f, b.prodEff + 0.02f);
    }
}

void Game::updateBelt(int idx, float dt) {
    float step = BELT_SPEED * dt;
    for (int l = 0; l < 2; l++) {
        Building& b = buildings[idx]; // (the buildings vector is not resized here)
        auto& v = b.lane[l];
        if (v.empty()) continue;
        size_t start = 1;
        v[0].pos = std::min(1.0f, v[0].pos + step);
        if (v[0].pos >= 1.0f) {
            Item it = v[0].item;
            if (pushToTile(b.x + DX[b.dir], b.y + DY[b.dir], it, b.dir, idx, l)) {
                v.erase(v.begin());
                start = 0;
            }
        }
        for (size_t i = start; i < v.size(); i++) {
            float lim = (i == 0) ? 1.0f : v[i - 1].pos - BELT_SPACING;
            float np = std::min(lim, v[i].pos + step);
            if (np > v[i].pos) v[i].pos = np;
        }
    }
}

int Game::clearBelt(int idx) {
    if (idx < 0 || idx >= (int)buildings.size()) return 0;
    Building& b = buildings[idx];
    if (b.type != B_BELT) return 0;
    int n = 0;
    for (auto& v : b.lane) {
        for (auto& it : v) { sd[b.owner].stock[it.item]++; n++; }
        v.clear();
    }
    return n;
}

int Game::clearBeltLine(int idx) {
    if (idx < 0 || idx >= (int)buildings.size() || buildings[idx].type != B_BELT) return 0;
    std::vector<char> seen(buildings.size(), 0);
    std::vector<int> todo{idx};
    seen[idx] = 1;
    int n = 0;
    while (!todo.empty()) {
        int i = todo.back();
        todo.pop_back();
        n += clearBelt(i);
        const Building& b = buildings[i];
        for (int d = 0; d < 4; d++) {
            int j = at(b.x + DX[d], b.y + DY[d]);
            if (j < 0 || seen[j] || !buildings[j].alive || buildings[j].type != B_BELT) continue;
            // connected if this belt points into it or it points into this belt
            if (b.dir == d || buildings[j].dir == (d + 2) % 4) { seen[j] = 1; todo.push_back(j); }
        }
    }
    return n;
}

int Game::clearAllBelts() {
    int n = 0;
    for (int i = 0; i < (int)buildings.size(); i++)
        if (buildings[i].alive && buildings[i].type == B_BELT) n += clearBelt(i);
    return n;
}

void Game::updateInserter(int idx, float dt) {
    Building& b = buildings[idx];
    int sx = b.x - DX[b.dir], sy = b.y - DY[b.dir];
    int tx = b.x + DX[b.dir], ty = b.y + DY[b.dir];
    int si = at(sx, sy), ti = at(tx, ty);
    const float speed = 2.4f;
    if (b.held != I_NONE) {
        b.armT = std::min(1.0f, b.armT + dt * speed);
        if (b.armT >= 1.0f && ti >= 0) {
            Building& t = buildings[ti];
            if (t.type == B_BELT) {
                // like Factorio: an inserter beside a belt drops onto the far lane
                int ln;
                if (b.dir == t.dir || b.dir == (t.dir + 2) % 4) ln = beltFreeLane(t, 0.5f);
                else ln = b.dir == (t.dir + 1) % 4 ? 1 : 0; // inserter on the belt's left -> right lane
                if (ln >= 0 && beltCanEnter(t, ln, 0.5f)) { beltInsert(t, ln, b.held, 0.5f); b.held = I_NONE; }
            } else if (accepts(t, b.held)) {
                insertItem(t, b.held);
                b.held = I_NONE;
            }
        }
        return;
    }
    b.armT = std::max(0.0f, b.armT - dt * speed);
    if (b.armT > 0 || si < 0 || ti < 0 || si == ti) return;
    Building& s = buildings[si];
    Building& t = buildings[ti];
    auto wanted = [&](Item it) -> bool {
        if (t.type == B_BELT) return true;
        return accepts(t, it);
    };
    if (t.type == B_INSERTER || t.type == B_PLATFORM || t.type == B_TRENCH) return;
    if (s.type == B_BELT) {
        // take from either lane, the item nearest the pick-up point first
        int bl = -1;
        size_t bi = 0;
        float bd = 9;
        for (int l = 0; l < 2; l++)
            for (size_t i = 0; i < s.lane[l].size(); i++)
                if (wanted(s.lane[l][i].item) && std::fabs(s.lane[l][i].pos - 0.5f) < bd) {
                    bd = std::fabs(s.lane[l][i].pos - 0.5f);
                    bl = l;
                    bi = i;
                }
        if (bl >= 0) {
            b.held = s.lane[bl][bi].item;
            s.lane[bl].erase(s.lane[bl].begin() + bi);
        }
        return;
    } else if (s.type == B_HQ) {
        if (t.type == B_BELT) return; // don't dump the armory onto belts
        ItemCounts& stock = sd[s.owner].stock;
        for (int i = 1; i < I_COUNT; i++)
            if (stock[i] > 0 && wanted((Item)i)) { stock[i]--; b.held = (Item)i; return; }
    } else {
        for (int i = 1; i < I_COUNT; i++)
            if (s.out[i] > 0 && wanted((Item)i)) { s.out[i]--; b.held = (Item)i; return; }
    }
}

void Game::updateFactory(float dt) {
    float eff[2] = {workEff(0), versus ? workEff(1) : 1.0f};
    int n = (int)buildings.size();
    for (int i = 0; i < n; i++) {
        Building& b = buildings[i];
        if (!b.alive) continue;
        if (isMachine(b.type)) updateMachine(i, dt, eff[b.owner]);
        if (!buildings[i].alive) continue;
        if (isMachine(b.type) || b.type == B_PLATFORM) outputMachine(i);
    }
    for (int i = 0; i < n; i++)
        if (buildings[i].alive && buildings[i].type == B_BELT) updateBelt(i, dt);
    for (int i = 0; i < n; i++)
        if (buildings[i].alive && buildings[i].type == B_INSERTER) updateInserter(i, dt);
}

// ============================================================ trains & economy
int Game::trainOrderCost(int s) const {
    int c = 0, wag = 0;
    for (auto& p : sd[s].trainOrder) {
        c += ITEMS[p.first].importPrice * ITEMS[p.first].wagonCap * p.second;
        wag += p.second;
    }
    return wag > 0 ? c + 40 : 0;
}

bool Game::orderTrain(bool quiet, int s) {
    Side& S = sd[s];
    Train& train = S.train;
    if (train.state != 0) return false;
    int wag = 0;
    for (auto& p : S.trainOrder) wag += p.second;
    if (wag <= 0) { notify(s, tr("The train order is empty."), Color(1, 0.6f, 0.4f)); return false; }
    int cost = trainOrderCost(s);
    if (S.money < cost) {
        if (!quiet) notify(s, tr("Not enough money for the train order."), Color(1, 0.5f, 0.4f));
        return false;
    }
    S.money -= cost;
    train = Train();
    for (auto& p : S.trainOrder)
        for (int i = 0; i < p.second; i++) train.wagons.push_back({p.first, ITEMS[p.first].wagonCap});
    train.state = 1;
    train.timer = 10;
    train.y = -25;
    if (!quiet) notify(s, trf("Train dispatched (%s). Arrives shortly.", trn(wag, "%d wagon", "%d wagons").c_str()), Color(0.8f, 0.9f, 1));
    return true;
}

void Game::updateTrain(int s, float dt) {
    Side& S = sd[s];
    Train& t = S.train;
    const float stopY = MAP_H - 1.5f;
    float prevY = t.y;
    switch (t.state) {
        case 1:
            t.timer -= dt;
            if (t.timer <= 0) { t.state = 2; t.y = -6.0f; prevY = t.y; }
            break;
        case 2:
            t.y += 8.0f * dt * std::max(0.18f, std::min(1.0f, (stopY - t.y) / 7.0f));
            if (t.y >= stopY - 0.05f) { t.y = stopY; t.state = 3; t.stuckT = 0; }
            break;
        case 3: {
            t.unloadAcc += dt * 10.0f;
            bool anyLeft = false, moved = false;
            while (t.unloadAcc >= 1.0f) {
                t.unloadAcc -= 1.0f;
                for (auto& w : t.wagons) {
                    if (w.second <= 0) continue;
                    // the platform with the least stock that takes this cargo
                    Building* best = nullptr;
                    for (auto& b : buildings)
                        if (b.alive && b.owner == s && b.type == B_PLATFORM && b.filter == w.first && b.out[w.first] < PLATFORM_CAP)
                            if (!best || b.out[w.first] < best->out[w.first]) best = &b;
                    if (best) { best->out[w.first]++; w.second--; moved = true; }
                }
            }
            for (auto& w : t.wagons) if (w.second > 0) anyLeft = true;
            if (!anyLeft) { t.state = 4; break; }
            if (moved) t.stuckT = 0;
            else t.stuckT += dt;
            if (t.stuckT > 6.0f) {
                // platforms are full: the supplier takes the rest back and refunds it
                int refund = 0;
                for (auto& w : t.wagons) { refund += w.second * ITEMS[w.first].importPrice; w.second = 0; }
                S.money += refund;
                notify(s, trf("Platforms full - undelivered cargo sent back (%d refunded).", refund), Color(1, 0.75f, 0.4f));
                t.state = 4;
            }
            break;
        }
        case 4:
            t.y += std::min(7.0f, 0.4f + std::max(0.0f, t.y - stopY) * 0.9f) * dt; // pulls away slowly
            if (t.y > MAP_H + 30) {
                t.state = 0;
                S.trainRetry = 0;
                S.trainWarned = false;
            }
            break;
        default:
            // standing order: resupply only the cargo that runs low on its platforms (a third full or
            // less) - stockpiling raw material just ties up money
            if (S.trainRepeat) {
                S.trainRetry -= dt;
                if (S.trainRetry <= 0) {
                    S.trainRetry = 3;
                    std::vector<std::pair<Item, int>> full = S.trainOrder, need;
                    for (auto& p : full) {
                        if (p.second <= 0) continue;
                        int have = 0, cap = 0;
                        for (auto& b : buildings)
                            if (b.alive && b.owner == s && b.type == B_PLATFORM && b.filter == p.first) { have += b.out[p.first]; cap += PLATFORM_CAP; }
                        if (cap == 0 || have * 3 <= cap) need.push_back(p);
                    }
                    if (need.empty()) break;
                    S.trainOrder = need;
                    bool ok = orderTrain(true, s);
                    int cost = trainOrderCost(s);
                    S.trainOrder = full;
                    if (!ok && !S.trainWarned) {
                        S.trainWarned = true;
                        notify(s, trf("Standing train order waiting for funds (%d).", cost), Color(1, 0.7f, 0.4f));
                    }
                }
            }
            break;
    }
    if (dt > 0) {
        float dy = t.y - prevY;
        if (std::fabs(dy) < 20) { t.dist += dy; t.speed = dy / dt; }
        else t.speed = 0;
    }
}

void Game::emitPuff(float x, float y, float z, float size, float life, Color c, float vz, float spread) {
    if (puffs.size() > 1800) return;
    std::uniform_real_distribution<float> U(-1, 1);
    Puff p;
    p.x = x + U(vrng) * spread * 0.5f; p.y = y + U(vrng) * spread * 0.5f; p.z = z;
    p.vx = U(vrng) * spread; p.vy = U(vrng) * spread; p.vz = vz * (0.8f + 0.3f * U(vrng));
    p.t = 0; p.life = life * (0.85f + 0.3f * (U(vrng) * 0.5f + 0.5f));
    p.size = size; p.grow = size * 1.4f;
    p.col = c;
    puffs.push_back(p);
}

void Game::updateVisuals(float dt) {
    std::uniform_real_distribution<float> U01(0, 1);
    // shell bursts: the flash and fireball, then clods of earth falling back
    for (auto& b : blasts) b.t += dt;
    blasts.erase(std::remove_if(blasts.begin(), blasts.end(), [](const Blast& b) { return b.t > 0.8f; }), blasts.end());
    for (auto& d : debris) {
        d.t += dt;
        if (d.z > 0 || d.vz > 0) {
            d.x += d.vx * dt; d.y += d.vy * dt; d.z += d.vz * dt;
            d.vz -= 6.5f * dt;
            if (d.z <= 0) { d.z = 0.01f; d.vx = d.vy = d.vz = 0; }
        }
    }
    debris.erase(std::remove_if(debris.begin(), debris.end(), [](const Debris& d) { return d.t > d.life; }), debris.end());
    for (auto& c : craters) c.t += dt;
    // drifting smoke: rises, spreads, blown east-north-east by a light wind
    for (auto& p : puffs) {
        p.t += dt;
        p.x += (p.vx + 0.25f) * dt;
        p.y += (p.vy - 0.12f) * dt;
        p.z += p.vz * dt;
        p.vz *= std::pow(0.6f, dt);
        p.vx *= std::pow(0.7f, dt);
        p.vy *= std::pow(0.7f, dt);
        p.size += p.grow * dt / std::max(0.5f, p.life);
    }
    puffs.erase(std::remove_if(puffs.begin(), puffs.end(), [](const Puff& p) { return p.t >= p.life; }), puffs.end());
    // locomotive chimneys
    for (int s = 0; s < (versus ? 2 : 1); s++) {
        const Train& train = sd[s].train;
        if (train.state >= 2 && train.y > -8 && train.y < MAP_H + 4) {
            float rate = 3.0f + std::fabs(train.speed) * 1.6f;
            if (U01(vrng) < rate * dt) emitPuff(sideX(s, 1.0f), sideY(s, train.y - 0.62f), 1.12f, 0.28f, 3.2f, Color(0.30f, 0.29f, 0.28f, 0.75f), 0.8f, 0.12f);
            if (train.state == 3 && U01(vrng) < 2.0f * dt) emitPuff(sideX(s, 1.35f), sideY(s, train.y - 0.45f), 0.25f, 0.18f, 1.4f, Color(0.95f, 0.95f, 0.95f, 0.5f), 0.3f, 0.3f);
        }
    }
    // working furnaces and foundries smoke (from the chimney: side 1's buildings are drawn turned round)
    for (auto& b : buildings) {
        if (!b.alive || !b.working) continue;
        bool turned = versus && b.owner == 1;
        auto px = [&](float lx) { return turned ? b.x + b.w - lx : b.x + lx; };
        auto py = [&](float ly) { return turned ? b.y + b.h - ly : b.y + ly; };
        if (b.type == B_FURNACE && U01(vrng) < 1.6f * dt)
            emitPuff(px(0.5f), py(0.5f), BDEFS[b.type].height + 1.45f, 0.25f, 4.0f, Color(0.33f, 0.31f, 0.30f, 0.6f), 0.7f, 0.1f);
        if (b.type == B_FOUNDRY && U01(vrng) < 1.2f * dt)
            emitPuff(px(2.4f), py(0.6f), BDEFS[b.type].height + 1.2f, 0.22f, 3.5f, Color(0.36f, 0.34f, 0.32f, 0.55f), 0.7f, 0.1f);
        if (b.type == B_ENGINEWORKS && U01(vrng) < 0.6f * dt)
            emitPuff(px(0.6f), py(0.6f), BDEFS[b.type].height + 1.1f, 0.18f, 3.0f, Color(0.5f, 0.5f, 0.5f, 0.45f), 0.6f, 0.1f);
    }
    // burning wrecks
    for (auto& w : wrecks) {
        w.t += dt;
        float burn = w.t < 60 ? 1.0f : (w.t < 150 ? 0.35f : 0.0f);
        if (burn > 0 && U01(vrng) < 5.0f * burn * dt)
            emitPuff(w.x, w.y, 0.45f, 0.22f, 4.5f, Color(0.12f, 0.11f, 0.10f, 0.8f), 0.6f, 0.15f);
        if (w.t < 20 && U01(vrng) < 4.0f * dt)
            emitPuff(w.x, w.y, 0.4f, 0.12f, 0.6f, Color(1.0f, 0.55f, 0.15f, 0.9f), 0.9f, 0.12f); // flames
    }
    if (wrecks.size() > 40) wrecks.erase(wrecks.begin(), wrecks.begin() + (wrecks.size() - 40));
}

void Game::updateEconomy(int s, float dt) {
    Side& S = sd[s];
    S.moneyAcc += dt * (incomePerMin(s) - upkeepPerMin(s)) / 60.0f;
    if (S.moneyAcc >= 1 || S.moneyAcc <= -1) {
        int whole = (int)S.moneyAcc;
        S.money += whole;
        S.moneyAcc -= whole;
        if (S.money < 0) S.money = 0;
    }
}

bool Game::recruit(int what, int s) {
    Side& S = sd[s];
    if (what < 0 || what >= (int)S.squads.size()) return false;
    const SquadDesign& sq = S.squads[what];
    std::string why = squadProblem(sq);
    if (!why.empty()) { notify(s, sq.name + ": " + why, Color(1, 0.5f, 0.4f)); return false; }
    int cost = squadMoney(sq);
    if (S.money < cost) { notify(s, tr("Not enough money."), Color(1, 0.5f, 0.4f)); return false; }
    ItemCounts need{};
    squadItems(sq, need);
    for (int i = 1; i < I_COUNT; i++)
        if (S.stock[i] < need[i]) {
            notify(s, trf("Need %dx %s in the armory.", need[i], itemName(i, S.faction)), Color(1, 0.5f, 0.4f));
            return false;
        }
    S.money -= cost;
    for (int i = 1; i < I_COUNT; i++) S.stock[i] -= need[i];
    spawnSquad(sq, s);
    return true;
}

bool Game::buyTruck(int s) {
    Side& S = sd[s];
    if (S.money < 250) { notify(s, tr("Not enough money."), Color(1, 0.5f, 0.4f)); return false; }
    S.money -= 250;
    S.trucks++;
    notify(s, tr("Truck added to the motor pool - it will tow an AT gun."), Color(0.8f, 0.9f, 1));
    return true;
}

bool Game::deleteDesign(int s, int idx) {
    std::vector<Design>& v = sd[s].designs;
    if (idx < 0 || idx >= (int)v.size() || v.size() <= 1) return false;
    for (auto& b : buildings)
        if (b.alive && b.owner == s && b.type == B_ASSEMBLY && b.design == idx) return false; // still being built
    v.erase(v.begin() + idx);
    for (auto& b : buildings)
        if (b.alive && b.owner == s && b.type == B_ASSEMBLY && b.design > idx) b.design--;
    return true;
}

// ============================================================ versus: research and the ministry's money
bool Game::startResearch(int s, int r) {
    Side& S = sd[s];
    if (r < 0 || r >= RS_COUNT || S.research >= 0 || (S.researched >> r & 1u)) return false;
    const ResearchDef& R = RESEARCH[r];
    if (R.needs >= 0 && !(S.researched >> R.needs & 1u)) return false;
    if (S.money < R.cost) { notify(s, tr("Not enough money."), Color(1, 0.5f, 0.4f)); return false; }
    S.money -= R.cost;
    S.research = r;
    S.researchLeft = R.time;
    notify(s, trf("Research started: %s", researchName(r, S.faction).c_str()), Color(0.6f, 0.85f, 1));
    return true;
}

void Game::updateResearch(int s, float dt) {
    Side& S = sd[s];
    if (S.research < 0) return;
    S.researchLeft -= dt;
    if (S.researchLeft > 0) return;
    int r = S.research;
    S.research = -1;
    S.researchLeft = 0;
    S.researched |= 1u << r;
    applyResearch(S.tech, r);
    notify(s, trf("Research complete: %s", researchName(r, S.faction).c_str()), Color(0.6f, 0.85f, 1));
}

void Game::updateGrants() {
    // on the waves' timetable, the same for both sides: money now, and the state funding grows
    int n = sd[0].grants + 1;
    if (time < GRANT_FIRST + GRANT_INTERVAL * (n - 1)) return;
    int amount = 250 + 100 * n;
    for (int s = 0; s < 2; s++) {
        sd[s].grants = n;
        sd[s].money += amount;
        notify(s, trf("The ministry sends %d %s.", amount, currencyName(sd[s].faction)), Color(0.5f, 1, 0.5f));
    }
}

// ============================================================ waves
void Game::planWave() {
    WaveState& w = wave;
    w.intel.clear();
    int n = w.number;
    if (n == 1) w.intel = {E_INF, E_INF, E_INF};
    else if (n == 2) w.intel = {E_INF, E_INF, E_INF, E_INF, E_MG};
    else if (n == 3) w.intel = {E_INF, E_INF, E_INF, E_MG, E_ARMCAR};
    else {
        float budget = 1.5f * n + 0.45f * n * n; // 13 at wave 4, 25 at 6, 60 at 10, 83 at 12
        // guarantee the newest threat
        int newest = E_INF;
        for (int e = 0; e < E_COUNT; e++)
            if (ENEMIES[e].minWave <= n && ENEMIES[e].vehicle) newest = e;
        w.intel.push_back(newest);
        budget -= ENEMIES[newest].cost;
        int guard = 0;
        while (budget >= 1.0f && guard++ < 200) {
            // weighted: rifle squads are the backbone, support teams and armour are rarer
            std::vector<int> opts;
            int mgs = 0, infs = 0;
            for (int e : w.intel) { if (e == E_MG) mgs++; if (e == E_INF) infs++; }
            for (int e = 0; e < E_COUNT; e++)
                if (ENEMIES[e].minWave <= n && ENEMIES[e].cost <= budget) {
                    int wgt = e == E_INF ? 4 : (ENEMIES[e].vehicle ? (n >= 6 ? 2 : 1) : 1);
                    if (e == E_MG && mgs > infs / 2) wgt = 0;
                    for (int k = 0; k < wgt; k++) opts.push_back(e);
                }
            if (opts.empty()) break;
            int e = opts[std::uniform_int_distribution<int>(0, (int)opts.size() - 1)(rng)];
            w.intel.push_back(e);
            budget -= ENEMIES[e].cost;
        }
        std::sort(w.intel.begin(), w.intel.end());
    }
    w.timer = n == 1 ? WAVE_FIRST : WAVE_INTERVAL;
}

void Game::updateWaves(float dt) {
    WaveState& w = wave;
    // the enemy keeps to its own schedule: the next wave comes whether or not the last one is beaten
    float before = w.timer;
    w.timer -= dt;
    if (before > 60 && w.timer <= 60) notify(0, tr("Intel: enemy attack in 1 minute!"), Color(1, 0.7f, 0.3f));
    if (w.timer <= 0) {
        Front f;
        f.number = w.number;
        // infantry first, armour follows
        float tInf = 0, tVeh = 8;
        for (int e : w.intel) {
            if (ENEMIES[e].vehicle) { f.queue.push_back({tVeh, e}); tVeh += frand(rng, 3, 6); }
            else { f.queue.push_back({tInf, e}); tInf += frand(rng, 1.5f, 3.0f); }
        }
        w.fronts.push_back(f);
        notify(0, trf("WAVE %d: The enemy is attacking!", w.number), Color(1, 0.35f, 0.3f));
        w.number++;
        planWave();
    }
    for (size_t fi = 0; fi < w.fronts.size();) {
        Front& f = w.fronts[fi];
        f.clock += dt;
        for (size_t i = 0; i < f.queue.size();) {
            if (f.queue[i].first <= f.clock) {
                spawnEnemy(f.queue[i].second, f.number);
                f.queue.erase(f.queue.begin() + i);
            } else i++;
        }
        bool any = !f.queue.empty();
        for (auto& u : units) if (u.alive && u.team == 1 && u.wave == f.number) { any = true; break; }
        if (!any) {
            int n = f.number;
            w.fronts.erase(w.fronts.begin() + fi);
            onWaveCleared(n);
        } else fi++;
    }
}

int Game::enemiesLeft() const {
    int n = 0;
    for (auto& u : units) if (u.alive && u.team == 1) n++;
    for (auto& f : wave.fronts) n += (int)f.queue.size();
    return n;
}

void Game::onWaveCleared(int n) {
    wavesSurvived = std::max(wavesSurvived, n);
    int reward = 250 + 100 * n;
    Side& P = sd[0];
    Tech& tech = P.tech;
    Faction faction = P.faction;
    P.money += reward;
    notify(0, trf("Wave %d repelled! The ministry sends %d %s.", n, reward, currencyName(faction)), Color(0.5f, 1, 0.5f));
    auto unlock = [&](const std::string& s) { notify(0, trf("New: %s", s.c_str()), Color(0.6f, 0.85f, 1)); };
    if (n == 1) { tech.halftrack = true; tech.gunTier = std::max(tech.gunTier, 2); unlock(trf("half-tracks, %s", gunName(2, faction))); }
    if (n == 2) { tech.medium = true; tech.torsion = true; unlock(tr("medium hull, torsion bar suspension")); }
    if (n == 3) { tech.gunTier = std::max(tech.gunTier, 3); tech.cast = true; unlock(trf("%s, cast turrets", gunName(3, faction))); }
    if (n == 4) { tech.gunTier = std::max(tech.gunTier, 4); tech.wide = true; unlock(trf("%s, wide tracks", gunName(4, faction))); }
    if (n == 6) { tech.heavy = true; tech.large = true; tech.gunTier = 5; unlock(trf("heavy hull, large turret, %s", gunName(5, faction))); }
    if (n == 12 && !victory) { victory = true; }
}

// ============================================================ top level
void Game::update(float dt) {
    if (gameOver || paused) return;
    time += dt;
    int sides = versus ? 2 : 1;
    for (int s = 0; s < sides; s++) updateEconomy(s, dt);
    for (int s = 0; s < sides; s++) updateTrain(s, dt);
    updateFactory(dt);
    if (versus) {
        updateGrants();
        for (int s = 0; s < 2; s++) updateResearch(s, dt);
    } else updateWaves(dt);
    updateBattle(dt);
    updateTroops(dt);
    updateVisuals(dt);
    for (auto& t : tracers) t.t -= dt;
    tracers.erase(std::remove_if(tracers.begin(), tracers.end(), [](const Tracer& t) { return t.t <= 0; }), tracers.end());
    for (auto& b : booms) b.t -= dt;
    booms.erase(std::remove_if(booms.begin(), booms.end(), [](const Boom& b) { return b.t <= 0; }), booms.end());
    for (auto& f : ftexts) { f.t -= dt; }
    ftexts.erase(std::remove_if(ftexts.begin(), ftexts.end(), [](const FloatText& f) { return f.t <= 0; }), ftexts.end());
}
