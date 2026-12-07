// Scripted self-test: `iron_arsenal --autotest <dir>` builds a small factory through the
// normal game API, fast-forwards the simulation, writes a log and PNG screenshots.
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "app.h"

bool frame(App& a, GLFWwindow* win, Batch& batch, float dt, bool input);
extern std::string g_capturePath;

// ---------------------------------------------------------------- tiny PNG writer (stored deflate)
static uint32_t crcTab[256];
static void crcInit() {
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crcTab[n] = c;
    }
}
static uint32_t crc(const uint8_t* d, size_t n, uint32_t c = 0xffffffffu) {
    for (size_t i = 0; i < n; i++) c = crcTab[(c ^ d[i]) & 0xff] ^ (c >> 8);
    return c;
}
static void be32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(x >> 24); v.push_back(x >> 16); v.push_back(x >> 8); v.push_back(x);
}
static void chunk(FILE* f, const char* type, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> b;
    be32(b, (uint32_t)data.size());
    b.insert(b.end(), type, type + 4);
    b.insert(b.end(), data.begin(), data.end());
    uint32_t c = crc(b.data() + 4, b.size() - 4) ^ 0xffffffffu;
    be32(b, c);
    fwrite(b.data(), 1, b.size(), f);
}
void writePNG(const char* path, int w, int h, const std::vector<uint8_t>& rgbBottomUp) {
    crcInit();
    std::vector<uint8_t> raw;
    raw.reserve((size_t)(w * 3 + 1) * h);
    for (int y = h - 1; y >= 0; y--) {
        raw.push_back(0);
        raw.insert(raw.end(), rgbBottomUp.begin() + (size_t)y * w * 3, rgbBottomUp.begin() + (size_t)(y + 1) * w * 3);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    size_t pos = 0;
    uint32_t a1 = 1, a2 = 0;
    for (uint8_t c : raw) { a1 = (a1 + c) % 65521; a2 = (a2 + a1) % 65521; }
    while (pos < raw.size()) {
        size_t n = std::min<size_t>(65535, raw.size() - pos);
        z.push_back(pos + n == raw.size() ? 1 : 0);
        z.push_back(n & 0xff); z.push_back(n >> 8);
        z.push_back(~n & 0xff); z.push_back((~n >> 8) & 0xff);
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
        pos += n;
    }
    be32(z, (a2 << 16) | a1);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    std::vector<uint8_t> ih;
    be32(ih, w); be32(ih, h);
    ih.push_back(8); ih.push_back(2); ih.push_back(0); ih.push_back(0); ih.push_back(0);
    chunk(f, "IHDR", ih);
    chunk(f, "IDAT", z);
    chunk(f, "IEND", {});
    fclose(f);
}

// ---------------------------------------------------------------- script
static FILE* LOG = nullptr;
#define LOGF(...) do { fprintf(LOG, __VA_ARGS__); fflush(LOG); } while (0)

static void sim(App& a, GLFWwindow* win, Batch& batch, float seconds) {
    int steps = (int)(seconds * 30);
    for (int i = 0; i < steps; i++) {
        a.g.update(1.0f / 30.0f);
        if (i % 300 == 0) glfwPollEvents();
    }
    (void)win; (void)batch;
}

static const unsigned TEST_SEED = 20261207; // the tests all use this battlefield

static void shot(App& a, GLFWwindow* win, Batch& batch, const std::string& dir, const char* name) {
    for (int i = 0; i < 3; i++) frame(a, win, batch, 0.0f, false);
    g_capturePath = dir + "/" + name;
    frame(a, win, batch, 0.0f, false);
    g_capturePath.clear();
    LOGF("screenshot %s\n", name);
}

// The scripted layouts were written for the old 74x46 map; the map grew by 6 tiles each way.
// Everything east of the rail (x > 4) moves 6 tiles east, everything 6 tiles south.
static int SX(int x) { return x > 4 ? x + 6 : x; }
static int SY(int y) { return y + 6; }
static void belt(Game& g, int x0, int y0, int x1, int y1, int dir) {
    x0 = SX(x0); x1 = SX(x1); y0 = SY(y0); y1 = SY(y1);
    int dx = x1 > x0 ? 1 : (x1 < x0 ? -1 : 0), dy = y1 > y0 ? 1 : (y1 < y0 ? -1 : 0);
    int x = x0, y = y0;
    while (true) {
        if (g.place(B_BELT, x, y, dir) < 0) LOGF("  !! belt failed at %d,%d\n", x, y);
        if (x == x1 && y == y1) break;
        x += dx; y += dy;
    }
}
static int recipeOut(Item out) {
    for (int i = 0; i < (int)RECIPES.size(); i++) if (RECIPES[i].out == out) return i;
    return -1;
}
static int mustPlace(Game& g, BType t, int x, int y, int dir = 0) {
    x = SX(x); y = SY(y);
    std::string why;
    if (!g.canPlace(t, x, y, dir, &why)) { LOGF("  !! cannot place %s at %d,%d: %s\n", BDEFS[t].name, x, y, why.c_str()); return -1; }
    return g.place(t, x, y, dir);
}
static void dumpFactory(Game& g) {
    LOGF("  t=%.0fs money=%d workers=%d/%d eff=%.2f train=%d\n", g.time, g.money, g.workers, g.workersNeeded(), g.workEff(), g.train.state);
    for (auto& b : g.buildings) {
        if (!b.alive || b.type == B_BELT) continue;
        LOGF("  %-22s @%2d,%2d %-26s", BDEFS[b.type].name, b.x, b.y, b.status.c_str());
        for (int i = 1; i < I_COUNT; i++) if (b.in[i]) LOGF(" in[%s]=%d", ITEMS[i].name, b.in[i]);
        for (int i = 1; i < I_COUNT; i++) if (b.out[i]) LOGF(" out[%s]=%d", ITEMS[i].name, b.out[i]);
        LOGF(" eff=%.2f\n", b.prodEff);
    }
    int onBelts = 0;
    for (auto& b : g.buildings) if (b.alive && b.type == B_BELT) onBelts += b.beltCount();
    LOGF("  items on belts: %d   HQ stock:", onBelts);
    for (int i = 1; i < I_COUNT; i++) if (g.stock[i]) LOGF(" %s=%d", ITEMS[i].name, g.stock[i]);
    LOGF("\n");
}
static void dumpUnits(Game& g) {
    int p = 0, e = 0;
    for (auto& u : g.units) (u.team == 0 ? p : e)++;
    LOGF("  units: player %d, enemy %d\n", p, e);
    for (auto& u : g.units) LOGF("    [%d] %-24s hp %.0f/%.0f men %d at %.1f,%.1f\n", u.team, u.name.c_str(), u.hp, u.maxHp, u.men, u.x, u.y);
}

void runAutotest(App& a, GLFWwindow* win, Batch& batch, const char* dirC) {
    std::string dir = dirC;
    LOG = fopen((dir + "/autotest.log").c_str(), "w");
    if (!LOG) return;
    // 1. menu
    a.screen = SCR_MENU;
    shot(a, win, batch, dir, "01_menu.png");

    // 2. build a carbine factory exactly as a player would
    a.startGame(F_GERMANY, TEST_SEED);
    a.showHelp = false;
    Game& g = a.g;
    LOGF("== building factory\n");
    int pOre = mustPlace(g, B_PLATFORM, 2, 4), pCoal = mustPlace(g, B_PLATFORM, 2, 8), pWood = mustPlace(g, B_PLATFORM, 2, 12);
    if (pOre >= 0) g.buildings[pOre].filter = I_ORE;
    if (pCoal >= 0) g.buildings[pCoal].filter = I_COAL;
    if (pWood >= 0) g.buildings[pWood].filter = I_WOOD;
    mustPlace(g, B_FURNACE, 10, 5);
    belt(g, 4, 4, 9, 4, 0); belt(g, 10, 4, 10, 4, 1);              // ore -> furnace (from the north)
    belt(g, 4, 8, 9, 8, 0); belt(g, 10, 8, 10, 7, 3);              // coal -> furnace (from the south)
    int shop = mustPlace(g, B_MACHINESHOP, 16, 5);
    if (shop >= 0) g.buildings[shop].recipe = recipeOut(I_RBARREL);
    belt(g, 12, 5, 15, 5, 0);                                      // steel -> machine shop
    mustPlace(g, B_WOODSHOP, 10, 12);
    belt(g, 4, 12, 9, 12, 0);                                      // timber -> woodshop
    mustPlace(g, B_SMALLARMS, 16, 10);
    belt(g, 16, 7, 16, 9, 1);                                      // barrels -> small arms
    belt(g, 12, 12, 15, 12, 0); belt(g, 16, 12, 16, 12, 3);        // stocks -> small arms
    belt(g, 18, 10, 36, 10, 0); belt(g, 37, 10, 37, 17, 1);        // carbines -> HQ
    g.trainRepeat = true;
    g.orderTrain();
    dumpFactory(g);

    sim(a, win, batch, 90);
    LOGF("== after 90s\n");
    dumpFactory(g);
    a.cam.zoom = 0.95f;
    a.cam.centerOn(23, 14);
    a.selB = shop;
    shot(a, win, batch, dir, "02_factory.png");
    a.selB = -1;

    sim(a, win, batch, 210);
    LOGF("== after 300s\n");
    dumpFactory(g);
    a.cam.zoom = 0.55f;
    a.cam.centerOn(36, 24);
    a.showLogistics = true;
    shot(a, win, batch, dir, "03_overview.png");
    a.showLogistics = false;

    // 3. recruit and fight wave 1
    int rec = 0;
    while (g.stock[I_RIFLE] >= 5 && g.recruit(0)) rec++;
    LOGF("== recruited %d squads\n", rec);
    while (!g.wave.active() && g.time < 2000) sim(a, win, batch, 1);
    LOGF("== wave %d started at t=%.0f\n", g.wave.number - 1, g.time);
    sim(a, win, batch, 40);
    a.cam.zoom = 1.1f;
    a.cam.centerOn(58, 26);
    shot(a, win, batch, dir, "04_wave1.png");
    dumpUnits(g);
    for (int i = 0; i < 240 && g.wavesSurvived < 1; i++) sim(a, win, batch, 1);
    LOGF("== wave 1 done=%d at t=%.0f, money %d, gameOver=%d\n", g.wavesSurvived >= 1, g.time, g.money, g.gameOver);
    dumpUnits(g);
    {   // squads are individual men: split one, check the halves, merge them back
        int si = -1;
        for (int i = 0; i < (int)g.units.size(); i++)
            if (g.units[i].team == 0 && g.units[i].kind == UK_INF && g.units[i].w1 == W_RIFLE && g.units[i].men >= 4) { si = i; break; }
        if (si >= 0) {
            int id = g.units[si].id, men = g.units[si].men, troops = (int)g.units[si].troops.size();
            bool ok = g.splitSquad(si);
            Unit& a0 = g.units[si]; Unit& b0 = g.units.back();
            LOGF("== split squad %d (%d men, %d drawn): ok=%d -> %d + %d men, troops %d + %d, hp %.0f/%.0f + %.0f/%.0f\n", id, men, troops, ok,
                 a0.men, b0.men, (int)a0.troops.size(), (int)b0.troops.size(), a0.hp, a0.maxHp, b0.hp, b0.maxHp);
            sim(a, win, batch, 6);
            for (auto& u : g.units) u.selected = false;
            int ia = -1, ib = (int)g.units.size() - 1;
            for (int i = 0; i < (int)g.units.size(); i++) if (g.units[i].id == id) ia = i;
            g.units[ia].selected = g.units[ib].selected = true;
            a.cam.zoom = 2.2f;
            a.cam.centerOn(g.units[ia].x, g.units[ia].y);
            shot(a, win, batch, dir, "04b_split.png");
            float spread = 0;
            for (auto& m : g.units[ia].troops) spread = std::max(spread, std::hypot(m.x - g.units[ia].x, m.y - g.units[ia].y));
            bool merged = g.mergeSquads({ia, ib});
            sim(a, win, batch, 1);
            for (auto& u : g.units) if (u.id == id) LOGF("== merged=%d: %d/%d men, %d troops, max spread %.2f tiles, fallen so far %d\n", merged, u.men, u.maxMen, (int)u.troops.size(), spread, (int)g.fallen.size());
            for (auto& u : g.units) u.selected = false;
        }
    }
    {   // dig in, take cover, move orders
        std::vector<int> rif;
        for (int i = 0; i < (int)g.units.size(); i++)
            if (g.units[i].team == 0 && g.units[i].kind == UK_INF && g.units[i].w1 == W_RIFLE && g.units[i].men >= 3) rif.push_back(i);
        if (rif.size() >= 4) {
            int dId = g.units[rif[0]].id, cId = g.units[rif[1]].id;
            bool okDig = g.orderDig(rif[0]);
            const Ruin& r = g.ruins.empty() ? Ruin{70, 20, 2, 2, 0} : g.ruins[0];
            int inCov = g.orderCover({rif[1]}, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 3.5f);
            LOGF("== dig ordered=%d, cover ordered: %d men get cover at ruin (%.1f, %.1f), cover objects %d\n", okDig, inCov, r.x, r.y, (int)g.coverStatic.size());
            for (auto& u : g.units) u.selected = false;
            // a group move with a heading: the remaining squads line up abreast facing north-east
            std::vector<int> grp(rif.begin() + 2, rif.end());
            for (int i : grp) g.units[i].selected = true;
            issueOrder(a, FRONT_X + 6.0f, 30, true, -0.6f, true);
            sim(a, win, batch, 1.5f);
            for (auto& m : a.markers) m.t = 0.35f;
            a.cam.zoom = 1.3f;
            a.cam.centerOn(FRONT_X + 5.0f, 29);
            shot(a, win, batch, dir, "04e_move_orders.png");
            // right-drag preview
            a.rmbDown = true; a.rDrag = true; a.rStartX = FRONT_X + 8.0f; a.rStartY = 22; a.hover = {FRONT_X + 10.0f, 20.5f};
            a.markers.clear();
            a.cam.centerOn(FRONT_X + 6.0f, 25);
            shot(a, win, batch, dir, "04f_drag_preview.png");
            a.rmbDown = a.rDrag = false;
            for (auto& u : g.units) u.selected = false;
            sim(a, win, batch, 34);
            for (auto& u : g.units) {
                if (u.id == dId) {
                    LOGF("== dug in: dig=%.2f order=%d, foxholes %d, protection %.2f\n", u.dig, u.order, (int)g.foxholes.size(), g.protection(u, u.x + 8, u.y));
                    u.selected = true;
                    a.cam.zoom = 2.6f; a.cam.centerOn(u.x, u.y);
                    shot(a, win, batch, dir, "04c_foxholes.png");
                    u.selected = false;
                }
                if (u.id == cId) {
                    int at = 0;
                    for (auto& m : u.troops) if (m.cover && std::hypot(m.x - m.fx, m.y - m.fy) < 0.25f) at++;
                    LOGF("== in cover: %d/%d men at their spots, order=%d, protection vs east %.2f, vs west %.2f, hidden=%d\n", at, (int)u.troops.size(), u.order,
                         g.protection(u, u.x + 10, u.y), g.protection(u, u.x - 10, u.y), g.hidden(u));
                    u.selected = true;
                    a.cam.zoom = 2.2f; a.cam.centerOn(u.x, u.y);
                    shot(a, win, batch, dir, "04d_cover.png");
                    u.selected = false;
                }
            }
        }
    }

    // 4. armour battle: unlock everything, field AT guns + a tank against armour
    LOGF("== armour test\n");
    g.tech.gunTier = 5; g.tech.medium = g.tech.heavy = g.tech.cast = g.tech.large = g.tech.wide = g.tech.torsion = g.tech.halftrack = true;
    Design pak = g.designs[0];
    pak.gun = 4; pak.name = "7.5 cm PaK 40";
    g.trucks = 2;
    g.spawnVehicle(pak, 54, 20); g.spawnVehicle(pak, 54, 32);
    g.spawnVehicle(presetDesign(3, g.faction), 53, 26);
    g.spawnVehicle(presetDesign(2, g.faction), 52, 29);
    for (auto& u : g.units) if (u.team == 0 && u.kind != UK_INF) { u.hasMove = false; }
    g.units[g.units.size() - 4].x = 56; g.units[g.units.size() - 4].y = 20;
    g.units[g.units.size() - 3].x = 56; g.units[g.units.size() - 3].y = 32;
    g.spawnEnemy(E_MED1); g.spawnEnemy(E_MED1); g.spawnEnemy(E_LIGHT); g.spawnEnemy(E_ARMCAR);
    for (int i = 0; i < 4; i++) g.spawnEnemy(E_INF);
    sim(a, win, batch, 14);
    a.cam.zoom = 1.25f;
    a.cam.centerOn(60, 25);
    for (auto& u : g.units) if (u.team == 0 && u.kind == UK_VEHICLE) { u.selected = true; break; }
    shot(a, win, batch, dir, "05_armour.png");
    {   // camera angles: low over the battlefield, from the enemy side, near top-down
        struct CV { float yaw, pitch, zoom, x, y; const char* name; };
        CV views[] = {{0.785f, 0.40f, 0.55f, 66, 26, "05c_cam_low.png"},
                      {3.6f, 0.55f, 0.45f, 60, 26, "05d_cam_from_east.png"},
                      {1.9f, 1.40f, 0.5f, 70, 26, "05e_cam_top.png"},
                      {0.785f, 0.72f, 0.28f, 56, 26, "05f_cam_far.png"},
                      {0.6f, 0.62f, 1.3f, g.ruins.empty() ? FRONT_X + 24.0f : g.ruins[0].x, g.ruins.empty() ? g.roadY(FRONT_X + 24.0f) : g.ruins[0].y, "05g_village.png"},
                      {0.4f, 0.55f, 1.8f, FRONT_X + 12.0f, 18, "05h_wire.png"},
                      {2.2f, 0.5f, 0.9f, -14, 10, "05i_farm.png"}};
        for (auto& v : views) {
            a.cam.yaw = v.yaw; a.cam.pitch = v.pitch; a.cam.zoom = v.zoom;
            a.cam.centerOn(v.x, v.y);
            shot(a, win, batch, dir, v.name);
        }
        // close to the ground: the 1024 px textures and the single blades of grass
        auto clearSpot = [&](int x0, int x1, int y) {
            for (int x = x0; x < x1; x++)
                for (int dy = 0; dy < 20; dy++)
                    for (int sg = -1; sg <= 1; sg += 2) {
                        int yy = y + sg * dy, ok = 1;
                        for (int ox = -2; ox <= 2 && ok; ox++)
                            for (int oy = -2; oy <= 2 && ok; oy++) {
                                int tx = x + ox, ty = yy + oy;
                                if (tx < 0 || ty < 0 || tx >= MAP_W || ty >= MAP_H || g.decor[ty * MAP_W + tx] != 0) ok = 0;
                            }
                        if (ok) return std::make_pair(x + 0.5f, yy + 0.5f);
                    }
            return std::make_pair(x0 + 0.5f, y + 0.5f);
        };
        auto gs = clearSpot(FRONT_X + 16, MAP_W - 6, 12);
        CV close[] = {{0.785f, 0.42f, 4.5f, gs.first, gs.second, "05m_grass_close.png"},
                      {0.785f, 0.72f, 2.6f, gs.first, gs.second, "05n_grass_mid.png"},
                      {0.9f, 0.55f, 4.0f, FRONT_X + 20.0f, g.roadY(FRONT_X + 20.0f) + 0.8f, "05o_road_close.png"},
                      {0.785f, 0.6f, 4.0f, (float)HQ_X - 6, (float)HQ_Y + 6, "05p_yard_close.png"}};
        for (auto& v : close) {
            a.cam.yaw = v.yaw; a.cam.pitch = v.pitch; a.cam.zoom = v.zoom;
            a.cam.centerOn(v.x, v.y);
            shot(a, win, batch, dir, v.name);
        }
        a.cam.yaw = 0.7853982f; a.cam.pitch = 0.72f;
        const char* sn[3] = {"05j_shadows_off.png", "05k_shadows_blob.png", "05l_shadows_real.png"};
        for (int k = 0; k < 3; k++) {
            a.shadows = k;
            a.cam.yaw = 0.5f; a.cam.pitch = 0.62f; a.cam.zoom = 1.9f;
            a.cam.centerOn(HQ_X + 7.0f, HQ_Y + 3.0f);
            shot(a, win, batch, dir, sn[k]);
        }
        a.shadows = 2;
        a.cam.yaw = 0.7853982f; a.cam.pitch = 0.72f;
    }
    dumpUnits(g);
    for (int i = 0; i < 90; i++) {
        sim(a, win, batch, 1);
        bool any = false;
        for (auto& u : g.units) if (u.team == 1) any = true;
        if (!any) break;
    }
    LOGF("== armour test result t=%.0f\n", g.time);
    dumpUnits(g);
    for (auto& u : g.units) u.selected = false;

    // 5. assembly hall + inserter
    LOGF("== assembly + inserter test\n");
    g.money += 5000;
    int hall = mustPlace(g, B_ASSEMBLY, 24, 24);
    if (hall >= 0) {
        g.buildings[hall].design = 0; // AT gun
        g.update(0.01f);
        Building& h = g.buildings[hall];
        LOGF("  hall need:");
        for (int i = 1; i < I_COUNT; i++) if (h.need[i]) LOGF(" %s=%d", ITEMS[i].name, h.need[i]);
        LOGF("  valid=%d\n", h.designValid);
        for (int i = 1; i < I_COUNT; i++) h.in[i] = h.need[i];
        g.workers += 20; // fully staff it so the timing is predictable
        int before = g.nextUnitId;
        sim(a, win, batch, 25);
        LOGF("  vehicles spawned by hall: %d (status %s)\n", g.nextUnitId - before, g.buildings[hall].status.c_str());
    }
    int ws = mustPlace(g, B_WOODSHOP, 24, 30);
    belt(g, 20, 28, 27, 28, 0);
    mustPlace(g, B_INSERTER, 24, 29, 1); // takes from the belt at (24,28), drops into the woodshop at (24,30)
    for (int k = 0; k < 4; k++) { g.beltInsert(*g.bAt(SX(20), SY(28)), k & 1, I_WOOD, 0.0f); sim(a, win, batch, 0.6f); }
    sim(a, win, batch, 10);
    if (ws >= 0) LOGF("  woodshop via inserter: in wood=%d out stocks=%d\n", g.buildings[ws].in[I_WOOD], g.buildings[ws].out[I_STOCK]);

    // 5b. two-lane belts: coal side-loaded from the north, steel from the south, then round a corner
    {
        LOGF("== two-lane belts\n");
        belt(g, 20, 38, 29, 38, 0);  // main line east
        belt(g, 30, 38, 30, 41, 1);  // turns south at the end (a curve: lanes are kept)
        belt(g, 22, 36, 22, 37, 1);  // feeder from the north side
        belt(g, 25, 40, 25, 39, 3);  // feeder from the south side
        Building* nf = g.bAt(SX(22), SY(36));
        Building* sf = g.bAt(SX(25), SY(40));
        for (int k = 0; k < 30 && nf && sf; k++) {
            if (g.beltCanEnter(*nf, 0, 0.0f)) g.beltInsert(*nf, 0, I_COAL, 0.0f);
            if (g.beltCanEnter(*sf, 1, 0.0f)) g.beltInsert(*sf, 1, I_STEEL, 0.0f);
            sim(a, win, batch, 0.5f);
        }
        sim(a, win, batch, 8);
        int bad = 0, n[2][2] = {{0, 0}, {0, 0}}; // [lane][coal, steel]
        for (int y = 38; y <= 41; y++) {
            Building* b = g.bAt(SX(30), SY(y));
            if (!b) continue;
            for (int l = 0; l < 2; l++)
                for (auto& it : b->lane[l]) {
                    if (it.item == I_COAL) n[l][0]++;
                    else if (it.item == I_STEEL) n[l][1]++;
                    else bad++;
                }
        }
        int main0 = 0, main1 = 0;
        for (int x = 20; x <= 29; x++)
            if (Building* b = g.bAt(SX(x), SY(38))) { main0 += (int)b->lane[0].size(); main1 += (int)b->lane[1].size(); }
        LOGF("  after the corner: left lane coal=%d steel=%d | right lane coal=%d steel=%d | other=%d\n", n[0][0], n[0][1], n[1][0], n[1][1], bad);
        LOGF("  main line: left lane %d items, right lane %d items\n", main0, main1);
        LOGF("  lanes %s\n", (n[0][0] > 0 && n[1][1] > 0 && n[0][1] == 0 && n[1][0] == 0) ? "OK (coal left, steel right)" : "WRONG");
        a.cam.zoom = 3.0f;
        a.cam.centerOn((float)SX(26), (float)SY(39));
        shot(a, win, batch, dir, "05b_lanes.png");
        int coal0 = g.stock[I_COAL], steel0 = g.stock[I_STEEL];
        int i0 = g.at(SX(24), SY(38));
        int cleared = g.clearBeltLine(i0);
        int left = 0;
        for (int y = 36; y <= 41; y++)
            for (int x = 20; x <= 30; x++)
                if (Building* b = g.bAt(SX(x), SY(y))) if (b->type == B_BELT) left += b->beltCount();
        LOGF("  clear line: %d items to the HQ (coal +%d, steel +%d), %d left on these belts\n", cleared,
             g.stock[I_COAL] - coal0, g.stock[I_STEEL] - steel0, left);
    }

    // 6. design bureau
    a.showDesign = true;
    a.designSel = 3;
    a.cam.zoom = 0.8f;
    a.cam.centerOn(30, 28);
    shot(a, win, batch, dir, "06_design.png");
    a.designSel = 0;
    g.designs[0].gun = 4;
    shot(a, win, batch, dir, "07_design_atgun.png");
    a.showDesign = false;

    // 7. every game has its own battlefield: a few seeds from high above, and what the scouts report
    LOGF("== random battlefields\n");
    {
        unsigned seeds[] = {11, 2024, 777777, 31337};
        for (int k = 0; k < 4; k++) {
            a.startGame(F_GERMANY, seeds[k]);
            int n[16] = {};
            for (int i = 0; i < MAP_W * MAP_H; i++) if (g.decor[i] < 16) n[g.decor[i]]++;
            LOGF("  seed %u: %s\n    trees %d pines %d bushes %d craters %d rocks %d hedges %d road %d ruins %d lanes %d\n", seeds[k],
                 g.mapReport.c_str(), n[4], n[5], n[2], n[1], n[DC_ROCK], n[DC_HEDGE], n[DC_ROAD], (int)g.ruins.size(), (int)g.lanes.size());
            a.showHelp = false;
            a.cam.yaw = 1.5707963f; a.cam.pitch = 1.3f; a.cam.zoom = 0.45f; // from the south, nearly straight down
            a.cam.centerOn(FRONT_X + 30.0f, MAP_H * 0.5f);
            char nm[32];
            snprintf(nm, sizeof nm, "08_map_%d.png", k + 1);
            shot(a, win, batch, dir, nm);
        }
    }
    LOGF("== done. gameOver=%d\n", g.gameOver);
    fclose(LOG);
}

// ================================================================ playtest bot
// `iron_arsenal --playtest <dir> [su]` plays a full game with a fixed build order and logs
// economy + wave outcomes. It is a deliberately simple player: a lower bound for balance.
#include <functional>
#include <map>
#include <set>

struct BotStep {
    int cost;
    const char* name;
    std::function<void(Game&)> fn;
};

static void countUnits(Game& g, int& squads, int& men, int& guns, int& veh, int& enemies) {
    squads = men = guns = veh = enemies = 0;
    for (auto& u : g.units) {
        if (u.team == 1) { enemies++; continue; }
        if (u.kind == UK_INF) { squads++; men += u.men; }
        else if (u.kind == UK_ATGUN) guns++;
        else veh++;
    }
}

void runPlaytest(App& a, GLFWwindow* win, Batch& batch, const char* dirC, Faction f) {
    std::string dir = dirC;
    LOG = fopen((dir + (f == F_GERMANY ? "/playtest_de.log" : "/playtest_su.log")).c_str(), "w");
    if (!LOG) return;
    a.startGame(f, TEST_SEED);
    a.showHelp = false;
    Game& g = a.g;
    auto setRecipe = [&](int idx, Item out) {
        if (idx < 0) return;
        g.buildings[idx].recipe = recipeOut(out);
        g.buildings[idx].limit = defaultLimit(out);
    };

    // Layout idea (what a sensible player does): a dedicated steel lane with inserters, which backs
    // up when full; finished parts are collected into the HQ warehouse; the assembly hall and gun
    // works draw from the HQ through inserters; stock limits stop overproduction.
    std::vector<BotStep> plan;
    plan.push_back({1050, "rifle line", [&](Game& g) {
        int p;
        p = mustPlace(g, B_PLATFORM, 2, 4); if (p >= 0) g.buildings[p].filter = I_ORE;
        p = mustPlace(g, B_PLATFORM, 2, 8); if (p >= 0) g.buildings[p].filter = I_COAL;
        p = mustPlace(g, B_PLATFORM, 2, 12); if (p >= 0) g.buildings[p].filter = I_WOOD;
        mustPlace(g, B_FURNACE, 10, 5);
        belt(g, 4, 4, 9, 4, 0); belt(g, 10, 4, 10, 4, 1);
        belt(g, 4, 8, 9, 8, 0); belt(g, 10, 8, 10, 7, 3);
        setRecipe(mustPlace(g, B_MACHINESHOP, 16, 5), I_RBARREL);
        belt(g, 12, 5, 15, 5, 0);
        mustPlace(g, B_WOODSHOP, 10, 12);
        belt(g, 4, 12, 9, 12, 0);
        mustPlace(g, B_SMALLARMS, 16, 10);
        belt(g, 16, 7, 16, 9, 1);
        belt(g, 12, 12, 15, 12, 0); belt(g, 16, 12, 16, 12, 3);
        belt(g, 18, 10, 36, 10, 0); belt(g, 37, 10, 37, 17, 1);
        g.trainOrder = {{I_ORE, 2}, {I_COAL, 2}, {I_WOOD, 1}};
        g.trainRepeat = true;
    }});
    plan.push_back({520, "furnace 2 + steel lane", [&](Game& g) {
        int p;
        p = mustPlace(g, B_PLATFORM, 2, 16); if (p >= 0) g.buildings[p].filter = I_ORE;
        p = mustPlace(g, B_PLATFORM, 2, 20); if (p >= 0) g.buildings[p].filter = I_COAL;
        mustPlace(g, B_FURNACE, 10, 17);
        belt(g, 4, 16, 9, 16, 0); belt(g, 10, 16, 10, 16, 1);
        belt(g, 4, 20, 9, 20, 0); belt(g, 10, 20, 10, 19, 3);
        belt(g, 12, 18, 32, 18, 0); // steel lane, ends in the gun works
        g.trainOrder = {{I_ORE, 3}, {I_COAL, 3}, {I_WOOD, 1}};
    }});
    plan.push_back({290, "machine shop (mech) + parts belt", [&](Game& g) {
        setRecipe(mustPlace(g, B_MACHINESHOP, 18, 15), I_MECH);
        mustPlace(g, B_INSERTER, 18, 17, 3);
        mustPlace(g, B_INSERTER, 19, 14, 3);
        belt(g, 14, 13, 36, 13, 0); // parts belt, side-loads into the carbine belt -> HQ
    }});
    plan.push_back({400, "trenches", [&](Game& g) {
        for (int k = 0; k < 8; k++) { mustPlace(g, B_TRENCH, 45, 12 + 2 * k); mustPlace(g, B_TRENCH, 46, 13 + 2 * k); }
    }});

    plan.push_back({590, "gun works", [&](Game& g) {
        int gw = mustPlace(g, B_GUNWORKS, 33, 18);
        if (gw >= 0) setRecipe(gw, gunItem(std::min(g.tech.gunTier, 4)));
        mustPlace(g, B_INSERTER, 36, 18, 0); // barrels -> HQ
        mustPlace(g, B_INSERTER, 36, 19, 2); // HQ -> gun works (mechanical parts)
    }});
    plan.push_back({290, "rolling mill", [&](Game& g) {
        setRecipe(mustPlace(g, B_ROLLING, 14, 15), I_PLATE);
        mustPlace(g, B_INSERTER, 14, 17, 3);
        mustPlace(g, B_INSERTER, 15, 14, 3);
    }});
    plan.push_back({340, "rubber + wheel shop", [&](Game& g) {
        int p = mustPlace(g, B_PLATFORM, 2, 22); if (p >= 0) g.buildings[p].filter = I_RUBBER;
        belt(g, 4, 22, 21, 22, 0); belt(g, 22, 22, 22, 22, 3);
        setRecipe(mustPlace(g, B_WHEELSHOP, 22, 20), I_WHEEL);
        mustPlace(g, B_INSERTER, 22, 19, 1);
        belt(g, 24, 21, 36, 21, 0); belt(g, 37, 21, 37, 21, 3);
        g.trainOrder = {{I_ORE, 3}, {I_COAL, 3}, {I_WOOD, 1}, {I_RUBBER, 1}};
    }});
    plan.push_back({790, "assembly hall (AT guns)", [&](Game& g) {
        int h = mustPlace(g, B_ASSEMBLY, 37, 22);
        if (h >= 0) g.buildings[h].design = 0;
        mustPlace(g, B_INSERTER, 38, 21, 1);
        mustPlace(g, B_INSERTER, 39, 21, 1);
    }});

    size_t next = 0;
    std::set<int> placed;
    int trenchIdx = 0, gunIdx = 0;
    float botT = 0, logT = 0;
    long trainSpent = 0;
    std::map<int, float> waveStart;
    std::map<int, int> waveMen, waveGuns;
    int lastLaunched = 0, lastCleared = 0;
    bool shotFactory = false, shotBattle = false;
    float hqMax = BDEFS[B_HQ].hp;
    auto hqHp = [&]() { for (auto& b : g.buildings) if (b.alive && b.type == B_HQ) return b.hp; return 0.0f; };

    LOGF("faction %s\n", factionName(f));
    while (g.time < 100 * 60 && !g.gameOver && g.wavesSurvived < 14) {
        std::vector<int> intelBefore = g.wave.intel;
        int trainStateBefore = g.train.state;
        sim(a, win, batch, 1.0f);
        if (trainStateBefore == 0 && g.train.state != 0) {
            trainSpent += 40;
            for (auto& w : g.train.wagons) trainSpent += ITEMS[w.first].importPrice * ITEMS[w.first].wagonCap;
        }
        botT += 1; logT += 1;
        int sq, men, guns, veh, en;
        countUnits(g, sq, men, guns, veh, en);
        if (botT >= 5) {
            botT = 0;
            if (next < plan.size() && g.money >= plan[next].cost + 60) {
                int m0 = g.money;
                plan[next].fn(g);
                LOGF("[%s] BUILD %s (spent %d)\n", fmtTime(g.time).c_str(), plan[next].name, m0 - g.money);
                next++;
            }
            int miss = g.workersNeeded() - g.workers;
            if (miss > 0 && g.money >= miss * 8 + 40) { g.money -= miss * 8; g.workers += miss; }
            int wantSq = 4 + g.wavesSurvived;
            int reserve = next < plan.size() ? plan[next].cost / 2 : 100;
            // armour announced or on the field: switch the small arms shop to AT rifles for a while
            bool armour = false;
            for (int e : g.wave.intel) if (ENEMIES[e].vehicle) armour = true;
            for (auto& u : g.units) if (u.alive && u.team == 1 && u.kind != UK_INF) armour = true;
            int atTeams = 0;
            for (auto& u : g.units) if (u.alive && u.team == 0 && u.kind == UK_INF && u.w1 == W_ATRIFLE) atTeams++;
            int wantAT = armour ? 3 + g.wavesSurvived / 2 : 0;
            for (int i = 0; i < (int)g.buildings.size(); i++) {
                auto& b = g.buildings[i];
                if (!b.alive || b.type != B_SMALLARMS) continue;
                bool onAT = RECIPES[b.recipe].out == I_ATRIFLE;
                Item want = (atTeams + g.stock[I_ATRIFLE] < wantAT && g.stock[I_RIFLE] >= (onAT ? 2 : 12)) ? I_ATRIFLE : I_RIFLE;
                if (RECIPES[b.recipe].out != want) {
                    setRecipe(i, want);
                    LOGF("[%s] small arms -> %s\n", fmtTime(g.time).c_str(), want == I_ATRIFLE ? "AT rifles" : "carbines");
                }
            }
            // a sensible player stops building guns once their crews eat the budget
            int netNow = g.incomePerMin() - g.upkeepPerMin();
            for (auto& b : g.buildings)
                if (b.alive && b.type == B_ASSEMBLY && !b.working) {
                    if (b.design >= 0 && netNow < 25 && g.money < 1500) b.design = -1;
                    else if (b.design < 0 && (netNow >= 45 || g.money >= 1500)) b.design = 0;
                }
            bool soon = g.wave.timer < 100 || g.wave.active();
            if (sq < 2) soon = true;
            while (soon && atTeams < wantAT && g.stock[I_ATRIFLE] >= 1 && g.stock[I_RIFLE] >= 1 && g.money >= 60) { g.recruit(2); atTeams++; LOGF("[%s] recruited AT rifle team (%d)\n", fmtTime(g.time).c_str(), atTeams); }
            while (soon && sq < wantSq && g.stock[I_RIFLE] >= 5 && g.money >= 60 + (g.wave.timer < 100 || g.wave.active() ? 0 : reserve)) { g.recruit(0); sq++; }
            if (g.trucks < std::min(guns + 1, 5) && g.money > 600 && next >= plan.size()) g.buyTruck();
            int tier = std::min(g.tech.gunTier, 4);
            if (g.designs[0].gun != tier) {
                g.designs[0].gun = tier;
                g.designs[0].name = gunDesignName(tier, f);
                g.designs[0].shield = 8;
                for (int i = 0; i < (int)g.buildings.size(); i++)
                    if (g.buildings[i].alive && g.buildings[i].type == B_GUNWORKS) { setRecipe(i, gunItem(tier)); g.buildings[i].in.fill(0); g.buildings[i].prodEff = 0.6f; }
                LOGF("[%s] AT gun design now uses %s\n", fmtTime(g.time).c_str(), gunName(tier, f));
            }
            if (g.stock[I_STEEL] > 100) { g.money += (g.stock[I_STEEL] - 100) * ITEMS[I_STEEL].sellPrice; g.stock[I_STEEL] = 100; }
            bool haveTrench = next >= 4;
            for (auto& u : g.units) {
                if (u.team != 0 || placed.count(u.id) || u.hasMove) continue;
                if (u.kind == UK_INF && haveTrench) {
                    // first free trench, filling the line from the centre out
                    static const int ord[8] = {4, 3, 5, 2, 6, 1, 7, 0};
                    for (int k = 0; k < 16; k++) {
                        float tx = (k % 2 ? 52.5f : 51.5f), ty = (k % 2 ? 19.5f : 18.5f) + 2 * ord[k / 2];
                        bool taken = false;
                        for (auto& o : g.units)
                            if (o.alive && o.team == 0 && o.id != u.id && placed.count(o.id)) {
                                float px = o.hasMove ? o.mx : o.postX, py = o.hasMove ? o.my : o.postY;
                                if (std::fabs(px - tx) < 0.6f && std::fabs(py - ty) < 0.6f) taken = true;
                            }
                        if (taken) continue;
                        u.mx = tx; u.my = ty;
                        u.hasMove = true; placed.insert(u.id);
                        break;
                    }
                    trenchIdx++;
                } else if (u.kind == UK_ATGUN) {
                    static const float ys[] = {20, 16, 24, 12, 28, 18, 22, 14, 26, 10, 30};
                    u.mx = 49.5f; u.my = ys[gunIdx++ % 11] + 6.5f;
                    u.hasMove = true; placed.insert(u.id);
                }
            }
        }
        // wave bookkeeping
        if (g.wave.number - 1 > lastLaunched) {
            lastLaunched = g.wave.number - 1;
            waveStart[lastLaunched] = g.time;
            waveMen[lastLaunched] = men; waveGuns[lastLaunched] = guns;
            std::map<int, int> c;
            for (int e : intelBefore) c[e]++;
            std::string comp;
            for (auto& kv : c) comp += std::to_string(kv.second) + "x " + enemyName(kv.first, g.enemyFaction) + ", ";
            LOGF("[%s] WAVE %d attacks: %s\n", fmtTime(g.time).c_str(), lastLaunched, comp.c_str());
            LOGF("         defenders: %d squads (%d men), %d AT guns (%s), %d vehicles | money %d | %d enemies already on field\n", sq,
                 men, guns, guns ? gunName(g.designs[0].gun, f) : "-", veh, g.money, en);
        }
        while (g.wavesSurvived > lastCleared) {
            lastCleared++;
            LOGF("[%s] WAVE %d beaten after %.0fs. Men %d->%d, AT guns %d->%d, HQ %.0f%%\n", fmtTime(g.time).c_str(), lastCleared,
                 g.time - waveStart[lastCleared], waveMen[lastCleared], men, waveGuns[lastCleared], guns, 100 * hqHp() / hqMax);
        }
        if (g.wave.active() && !shotBattle && lastLaunched >= 6 && g.time - waveStart[lastLaunched] > 35) {
            shotBattle = true;
            a.cam.zoom = 0.9f; a.cam.centerOn(54, 26);
            shot(a, win, batch, dir, f == F_GERMANY ? "pt_battle_de.png" : "pt_battle_su.png");
        }
        if (logT >= 60) {
            logT = 0;
            LOGF("[%s] money %5d net %+4d/min trains %ld | workers %d/%d | steel %d rifles %d guns %d plate %d mech %d wheels %d | ATg %d | %d sq %d men %d guns | HQ: plate %d mech %d wheel %d gun %d | en %d\n",
                 fmtTime(g.time).c_str(), g.money, g.incomePerMin() - g.upkeepPerMin(), trainSpent, g.workers, g.workersNeeded(),
                 g.produced[I_STEEL], g.produced[I_RIFLE], g.produced[I_GUN1] + g.produced[I_GUN2] + g.produced[I_GUN3] + g.produced[I_GUN4],
                 g.produced[I_PLATE], g.produced[I_MECH], g.produced[I_WHEEL], g.vehiclesBuilt, sq, men, guns, g.stock[I_PLATE],
                 g.stock[I_MECH], g.stock[I_WHEEL], g.stock[I_GUN1] + g.stock[I_GUN2] + g.stock[I_GUN3] + g.stock[I_GUN4], en);
        }
        if (!shotFactory && g.time > 25 * 60) {
            shotFactory = true;
            a.cam.zoom = 0.62f; a.cam.centerOn(28, 22);
            shot(a, win, batch, dir, f == F_GERMANY ? "pt_factory_de.png" : "pt_factory_su.png");
        }
    }
    LOGF("END t=%s nextWave=%d gameOver=%d survived=%d money=%d\n", fmtTime(g.time).c_str(), g.wave.number, g.gameOver, g.wavesSurvived, g.money);
    for (int i = 0; i < (int)g.buildings.size(); i++) {
        auto& b = g.buildings[i];
        if (b.alive && isMachine(b.type)) LOGF("  %-20s @%d,%d %s eff %.2f\n", BDEFS[b.type].name, b.x, b.y, b.status.c_str(), b.prodEff);
    }
    for (auto& m : g.log) LOGF("  msg: %s\n", m.text.c_str());
    fclose(LOG);
}

// ================================================================ combat duels
// `iron_arsenal --duel <dir>`: isolated fights, repeated, to measure balance.
static Unit& addEnemy(Game& g, int type, float x, float y) {
    g.spawnEnemy(type, 99);
    Unit& u = g.units.back();
    u.x = x; u.y = y;
    return u;
}
void runDuel(App& a, const char* dirC, Faction pf) {
    std::string dir = dirC;
    LOG = fopen((dir + (pf == F_GERMANY ? "/duel.log" : "/duel_su.log")).c_str(), "w");
    if (!LOG) return;
    struct Setup { const char* name; std::function<void(Game&)> fn; };
    auto squads = [](Game& g, int n, float x) {
        for (int i = 0; i < n; i++) { Unit& u = g.spawnPlayerInfantry(0); u.x = x; u.y = 18.0f + i * 1.5f; u.hasMove = false; }
    };
    auto atguns = [](Game& g, int n, int tier, float x) {
        Design d = g.designs[0]; d.gun = tier; d.shield = 8;
        for (int i = 0; i < n; i++) { g.spawnVehicle(d, x, 18.0f + i * 2.0f); Unit& u = g.units.back(); u.hasMove = false; }
    };
    std::vector<Setup> setups = {
        {"4 squads vs 3 squads", [&](Game& g) { squads(g, 4, 46); for (int i = 0; i < 3; i++) addEnemy(g, E_INF, 60, 18.0f + i * 1.5f); }},
        {"3 squads vs 3 squads", [&](Game& g) { squads(g, 3, 46); for (int i = 0; i < 3; i++) addEnemy(g, E_INF, 60, 18.0f + i * 1.5f); }},
        {"3 squads in trenches vs 4 squads", [&](Game& g) {
             for (int i = 0; i < 3; i++) { g.place(B_TRENCH, 52, 24 + i * 2, 0, true); }
             for (int i = 0; i < 3; i++) { Unit& u = g.spawnPlayerInfantry(0); u.x = 46.5f; u.y = 18.5f + i * 2; u.hasMove = false; }
             for (int i = 0; i < 4; i++) addEnemy(g, E_INF, 60, 17.0f + i * 1.5f); }},
        {"4 squads + MG vs 4 squads + MG", [&](Game& g) { squads(g, 4, 46); { Unit& u = g.spawnPlayerInfantry(1); u.x = 46; u.y = 24; u.hasMove = false; }
             for (int i = 0; i < 4; i++) addEnemy(g, E_INF, 60, 18.0f + i * 1.5f); addEnemy(g, E_MG, 61, 20); }},
        {"2 PaK I + 3 squads vs armoured car + 3 inf", [&](Game& g) { atguns(g, 2, 1, 44); squads(g, 3, 46); addEnemy(g, E_ARMCAR, 60, 20); for (int i = 0; i < 3; i++) addEnemy(g, E_INF, 61, 18.0f + i * 1.5f); }},
        {"3 AT-rifle teams + 3 squads vs armoured car + 3 inf", [&](Game& g) { for (int i = 0; i < 3; i++) { Unit& u = g.spawnPlayerInfantry(2); u.x = 45; u.y = 17.0f + i * 2.5f; u.hasMove = false; }
             squads(g, 3, 46); addEnemy(g, E_ARMCAR, 60, 20); for (int i = 0; i < 3; i++) addEnemy(g, E_INF, 61, 18.0f + i * 1.5f); }},
        {"3 AT-rifle teams + 4 squads vs light tank + 4 inf", [&](Game& g) { for (int i = 0; i < 3; i++) { Unit& u = g.spawnPlayerInfantry(2); u.x = 45; u.y = 17.0f + i * 2.5f; u.hasMove = false; }
             squads(g, 4, 46); addEnemy(g, E_LIGHT, 60, 20); for (int i = 0; i < 4; i++) addEnemy(g, E_INF, 61, 17.0f + i * 1.5f); }},
        {"2 PaK II + 4 squads vs 2 light tanks + 4 inf", [&](Game& g) { atguns(g, 2, 2, 44); squads(g, 4, 46); addEnemy(g, E_LIGHT, 60, 18); addEnemy(g, E_LIGHT, 60, 22); for (int i = 0; i < 4; i++) addEnemy(g, E_INF, 61, 17.0f + i * 1.5f); }},
        {"3 PaK IV + 5 squads vs 3 T-34/Pz III + 5 inf", [&](Game& g) { atguns(g, 3, 4, 44); squads(g, 5, 46); for (int i = 0; i < 3; i++) addEnemy(g, E_MED1, 60, 16.0f + i * 3); for (int i = 0; i < 5; i++) addEnemy(g, E_INF, 61, 16.0f + i * 1.5f); }},
        {"3 Pz III-ish tanks vs 3 T-34/76", [&](Game& g) { for (int i = 0; i < 3; i++) { g.spawnVehicle(presetDesign(3, g.faction), 44, 16.0f + i * 3); g.units.back().hasMove = false; }
             for (int i = 0; i < 3; i++) addEnemy(g, E_MED1, 60, 16.0f + i * 3); }},
        {"3 medium tanks (gun IV, 60mm) vs 3 T-34/76", [&](Game& g) { Design d = presetDesign(3, g.faction); d.gun = 4; setRoleThick(d, PL_UFP, 60); setRoleThick(d, PL_TF, 60); d.bp.turret = TB_CAST;
             for (int i = 0; i < 3; i++) { g.spawnVehicle(d, 44, 16.0f + i * 3); g.units.back().hasMove = false; }
             for (int i = 0; i < 3; i++) addEnemy(g, E_MED1, 60, 16.0f + i * 3); }},
        {"5 PaK IV + 6 squads (trenches) vs 2 heavy+2 med2+6 inf", [&](Game& g) {
             for (int i = 0; i < 6; i++) { g.place(B_TRENCH, 52, 20 + i * 2, 0, true); Unit& u = g.spawnPlayerInfantry(0); u.x = 46.5f; u.y = 14.5f + i * 2; u.hasMove = false; }
             atguns(g, 5, 4, 43); addEnemy(g, E_HEAVY, 60, 17); addEnemy(g, E_HEAVY, 60, 23); addEnemy(g, E_MED2, 61, 20); addEnemy(g, E_MED2, 61, 14); for (int i = 0; i < 6; i++) addEnemy(g, E_INF, 62, 15.0f + i * 1.5f); }},
        {"5 PaK V + 6 squads (trenches) vs 2 heavy+2 med2+6 inf", [&](Game& g) {
             for (int i = 0; i < 6; i++) { g.place(B_TRENCH, 52, 20 + i * 2, 0, true); Unit& u = g.spawnPlayerInfantry(0); u.x = 46.5f; u.y = 14.5f + i * 2; u.hasMove = false; }
             atguns(g, 5, 5, 43); addEnemy(g, E_HEAVY, 60, 17); addEnemy(g, E_HEAVY, 60, 23); addEnemy(g, E_MED2, 61, 20); addEnemy(g, E_MED2, 61, 14); for (int i = 0; i < 6; i++) addEnemy(g, E_INF, 62, 15.0f + i * 1.5f); }},
    };
    extern int g_armourHits[2][3];
    for (auto& s : setups) {
        int wins = 0, trials = 12;
        std::memset(g_armourHits, 0, sizeof g_armourHits);
        float tsum = 0, survP = 0, survE = 0;
        for (int t = 0; t < trials; t++) {
            a.startGame(pf, TEST_SEED);
            Game& g = a.g;
            g.rng.seed(1000 + t * 77);
            g.units.clear();
            g.wave.timer = 1e9f;
            s.fn(g);
            for (auto& u : g.units) { // scenarios use old-map coordinates (see SX/SY)
                u.x += 6; u.y += 6; u.postX += 6; u.postY += 6; u.mx += 6; u.my += 6;
            }
            float hp0p = 0, hp0e = 0;
            for (auto& u : g.units) (u.team == 0 ? hp0p : hp0e) += u.hp;
            float t0 = g.time;
            while (g.time - t0 < 300) {
                g.update(1.0f / 30);
                int p = 0, e = 0;
                for (auto& u : g.units) (u.team == 0 ? p : e)++;
                if (!p || !e) break;
            }
            float hpP = 0, hpE = 0;
            for (auto& u : g.units) (u.team == 0 ? hpP : hpE) += u.hp;
            if (hpE <= 0) wins++;
            tsum += g.time - t0;
            survP += hpP / hp0p; survE += hpE / hp0e;
        }
        LOGF("%-48s player wins %2d/%d  avg %.0fs  player hp left %.0f%%  enemy hp left %.0f%%", s.name, wins, trials, tsum / trials,
             100 * survP / trials, 100 * survE / trials);
        if (g_armourHits[0][0] + g_armourHits[0][1] + g_armourHits[0][2] > 0)
            LOGF("  | hits on armour: %d pen, %d rico, %d no pen", g_armourHits[0][0], g_armourHits[0][1], g_armourHits[0][2]);
        LOGF("\n");
    }
    fclose(LOG);
}

// ================================================================ model gallery
// a tank the old sliders could not make: a stepped nose, bevelled sponsons, a bustle turret,
// Christie wheels on torsion bars put where we like
static const int VK_SIDE_TEST = 0; // the bureau's side view
static Design freeFormTank() {
    Design d = presetDesign(3, F_GERMANY);
    d.name = "Free-form test";
    d.bp.hull.side = {{-2.6f, 0.45f, 20}, {2.2f, 0.45f, 45}, {2.75f, 0.95f, 60}, {2.75f, 1.15f, 80},
                      {1.6f, 1.75f, 20}, {-2.2f, 1.75f, 40}, {-2.7f, 1.25f, 30}, {-2.7f, 0.8f, 25}};
    d.bp.hull.cross = {{0.85f, 0.45f, 30}, {0.85f, 1.0f, 15}, {1.45f, 1.0f, 45}, {1.45f, 1.3f, 45}, {1.3f, 1.45f, 45}, {1.3f, 1.75f, 0}};
    d.bp.tur.side = {{-0.8f, 0, 0}, {0.9f, 0, 80}, {1.0f, 0.35f, 80}, {0.75f, 0.75f, 20}, {-0.9f, 0.75f, 40}, {-1.3f, 0.6f, 30}, {-1.1f, 0.25f, 30}};
    d.bp.tur.cross = {{0.95f, 0, 50}, {0.8f, 0.75f, 0}};
    fixBody(d.bp.hull);
    fixBody(d.bp.tur);
    d.bp.turret = TB_WELDED;
    d.bp.tx = -0.2f;
    d.bp.trackH = 1.0f;
    d.susp = SU_TORSION;
    d.wheelStyle = WS_CHRISTIE;
    d.roadWheels = 5;
    d.rollers = 0;
    d.gun = 4;
    HullShape S = hullShape(d);
    autoWheelX(d.wheelStyle, d.roadWheels, S.xT, S.xN, S.zF, d.wheelX);
    if (d.wheelX.size() > 1) d.wheelX[1] += 0.12f; // not evenly spaced, on purpose
    autoLayout(d);
    return d;
}

// ================================================================ built by hand, as a player would in the bureau
static Tech allTech() {
    Tech t;
    t.gunTier = 5; t.halftrack = t.medium = t.heavy = t.cast = t.large = t.wide = t.torsion = true;
    return t;
}
static int g_dropFails = 0;
static void drop(Design& d, int view, int cat, int id, float u = 0, float v = 0, bool expect = true) {
    std::string msg;
    bool ok = designerDrop(d, allTech(), F_GERMANY, view, cat, id, u, v, msg);
    if (ok != expect) { g_dropFails++; LOGF("  FAIL drop cat %d id %d at %.2f,%.2f: %s\n", cat, id, u, v, msg.c_str()); }
}
// an armoured car on four tyres, a crew of three and an MG 34 mounted for the commander
static Design handBuiltCar() {
    Design d = blankDesign(DK_TANK, F_GERMANY);
    d.name = "Hand-built car";
    for (int t : {PA_DRIVER, PA_COMMANDER}) drop(d, -1, IC_PART, t);
    drop(d, -1, IC_ENGINE, 0);
    drop(d, -1, IC_PART, PA_TRANSMISSION);
    drop(d, -1, IC_PART, PA_FUEL);
    drop(d, VK_SIDE_TEST, IC_WHEEL, WS_TYRE, 1.25f, 0.4f);
    drop(d, VK_SIDE_TEST, IC_WHEEL, WS_TYRE, -1.25f, 0.4f);
    drop(d, -1, IC_PART, PA_MG); // goes to the commander
    drop(d, VK_SIDE_TEST, IC_ARMOUR, 15, 0.0f, 0.8f);   // inside the hull: every plate 15 mm
    drop(d, VK_SIDE_TEST, IC_ARMOUR, 30, 2.0f, 1.2f);   // the upper front plate 30 mm
    drop(d, -1, IC_ROOF, 0);
    return d;
}
// a half-track: two tyres in front, four road wheels under a track at the back, a 3.7 cm gun on an open mount
static Design handBuiltHalftrack() {
    Design d = blankDesign(DK_TANK, F_GERMANY);
    d.name = "Hand-built half-track";
    drop(d, VK_SIDE_TEST, IC_WHEEL, WS_TYRE, 1.4f, 0.4f);
    for (float x : {-1.6f, -0.95f, -0.3f, 0.35f}) drop(d, VK_SIDE_TEST, IC_WHEEL, WS_TORSION, x, 0.4f);
    drop(d, -1, IC_TRACK, TR_STANDARD);
    drop(d, -1, IC_SUSP, SU_TORSION);
    drop(d, -1, IC_ROLLER, 0);
    for (int t : {PA_DRIVER, PA_GUNNER, PA_LOADER, PA_COMMANDER, PA_AMMO}) drop(d, -1, IC_PART, t);
    drop(d, -1, IC_ENGINE, 0);
    drop(d, -1, IC_PART, PA_TRANSMISSION);
    drop(d, -1, IC_PART, PA_FUEL);
    drop(d, -1, IC_GUN, 1);
    drop(d, -1, IC_ROOF, 0);
    drop(d, -1, IC_PART, PA_MG); // beside the gunner
    return d;
}

static void runBuildTest(App& a, GLFWwindow* win, Batch& batch, const std::string& dir) {
    Game& g = a.g;
    int fails = 0;
    auto check = [&](bool ok, const std::string& what) { LOGF("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str()); if (!ok) fails++; };
    LOGF("== built by hand from the palette\n");
    Tech all = allTech();
    auto stats = [&](const char* tag, const Design& d) {
        DesignStats s = computeStats(d, all, F_GERMANY);
        LOGF("  %-22s %5.1f t  speed %.2f  press %.2f  susp %.2f  crew %d  MGs %d/%d  wheeled %d  front %d mm  money %d\n", tag, s.weight, s.speed,
             s.pressure, s.suspLoad, s.crew, s.mgs, s.mgParts, (int)s.wheeled, (int)s.armorF, s.moneyCost);
        for (auto& e : s.errors) LOGF("      X %s\n", e.c_str());
        for (auto& n : s.notes) LOGF("      ! %s\n", n.c_str());
        return s;
    };
    DesignStats s0 = stats("blank hull", blankDesign(DK_TANK, F_GERMANY));
    check(!s0.errors.empty(), "a blank hull is not buildable yet");
    Design car = handBuiltCar();
    DesignStats sc = stats("car (4 tyres)", car);
    check(sc.errors.empty(), "car on four tyres is buildable");
    check(sc.wheeled && sc.wheels == 2, "car runs on wheels, two a side");
    check(sc.mgs == 1 && sc.mgParts == 1, "its MG is manned");
    {
        int t15 = 0, t30 = 0;
        for (auto& q : car.bp.hull.side) { t15 += (int)std::lround(q.t) == 15; t30 += (int)std::lround(q.t) == 30; }
        check(t30 == 1 && t15 >= 3, "armour plates dropped: whole hull 15 mm, front plate 30 mm");
    }
    Design ht = handBuiltHalftrack();
    DesignStats sh = stats("half-track", ht);
    check(sh.errors.empty(), "tyres in front of a track: a buildable half-track");
    {
        HullShape S = hullShape(ht);
        float xa, xb;
        trackRun(ht, S, xa, xb);
        LOGF("    track run %.2f .. %.2f (hull %.2f .. %.2f)\n", xa, xb, S.x0, S.x1);
        check(xb < 1.0f, "the track stops short of the front tyres");
    }
    check(sh.mgs == 1 && !sh.wheeled, "half-track: its MG manned, it is tracked");
    // an MG nobody can reach: take its man away, then drop a new crewman on the gun
    {
        Design d = car;
        int mg = -1;
        for (int i = 0; i < (int)d.bp.parts.size(); i++) if (d.bp.parts[i].type == PA_MG) mg = i;
        for (int i = (int)d.bp.parts.size(); i-- > 0;) if (d.bp.parts[i].type == PA_COMMANDER) { d.bp.parts.erase(d.bp.parts.begin() + i); if (i < mg) mg--; }
        DesignStats s = computeStats(d, all, F_GERMANY);
        bool says = false;
        for (auto& e : s.errors) says = says || e.find("Machine gun") != std::string::npos;
        check(says && s.mgs == 0 && s.mgParts == 1, "an MG with nobody beside it is refused");
        if (mg >= 0) {
            float b[6];
            partBox(d, d.bp.parts[mg], b);
            drop(d, VK_SIDE_TEST, IC_PART, PA_RADIO, (b[0] + b[1]) * 0.5f, (b[4] + b[5]) * 0.5f);
        }
        s = computeStats(d, all, F_GERMANY);
        LOGF("    a radio operator dropped on it: %d of %d manned%s%s\n", s.mgs, s.mgParts, s.errors.empty() ? "" : ", ", s.errors.empty() ? "" : s.errors[0].c_str());
        check(s.mgs == 1, "a crewman dropped on the MG mans it");
    }
    // refusals
    {
        Design d = car;
        drop(d, -1, IC_ROLLER, 0, 0, 0, false);
        Design at = blankDesign(DK_ATGUN, F_GERMANY);
        drop(at, -1, IC_PART, PA_ENGINE, 0, 0, false);
        drop(at, -1, IC_ARMOUR, 12);
        for (int t : {PA_GUNNER, PA_LOADER, PA_COMMANDER}) drop(at, -1, IC_PART, t);
        drop(at, -1, IC_CARRIAGE, 2);
        DesignStats s = stats("AT gun from scratch", at);
        check(s.errors.empty() && at.shield == 12 && at.splitTrail, "an AT gun from scratch");
    }
    // in battle: the car and the half-track fight; a tyre can be shot off
    {
        a.startGame(F_GERMANY, TEST_SEED);
        Game& b = a.g;
        b.tech = all;
        b.units.clear();
        b.spawnVehicle(car, 40, 20); b.units.back().hasMove = false;
        b.spawnVehicle(ht, 40, 24); b.units.back().hasMove = false;
        const Unit& c = b.units[0];
        LOGF("    car in battle: w1 %d w2 %d wheeled %d speed %.2f\n", c.w1, c.w2, (int)c.wheeled, c.speed);
        check(c.w1 == W_MG && c.wheeled, "the car fires its MG and runs on tyres");
        check(b.units[1].w2 == W_MG, "the half-track has its gun and an MG");
    }
    // squads: men placed by hand, weapons handed out
    {
        a.startGame(F_GERMANY, TEST_SEED);
        Game& b = a.g;
        SquadDesign sd;
        sd.name = "Assault group";
        sd.men = {{0, 0, W_MG}, {0, 1, W_MG}, {-0.5f, 0, W_ATRIFLE}, {-0.5f, 1, W_RIFLE}, {-0.5f, -1, W_RIFLE}};
        b.squads.push_back(sd);
        b.money = 1000;
        b.stock[I_RIFLE] = 10; b.stock[I_MG] = 2; b.stock[I_ATRIFLE] = 1;
        int before = (int)b.units.size();
        bool ok = b.recruit((int)b.squads.size() - 1);
        check(ok && (int)b.units.size() == before + 1, "a squad designed by hand is recruited");
        if (ok) {
            const Unit& u = b.units.back();
            LOGF("    %s: %d men, w1 %d w2 %d w3 %d, money left %d, MGs left %d\n", u.name.c_str(), u.men, u.w1, u.w2, u.w3, b.money, b.stock[I_MG]);
            check(u.designed && u.w1 == W_ATRIFLE && u.w2 == W_MG && u.w3 == W_RIFLE, "every weapon of the squad fires");
            check(b.money == 1000 - squadMoney(sd) && b.stock[I_MG] == 0 && b.stock[I_RIFLE] == 8, "it took its money and its weapons");
            check(std::fabs(b.infScale(u, W_MG) - 2) < 0.01f && std::fabs(b.infScale(u, W_RIFLE) - 0.4f) < 0.01f, "two MGs, two rifles' worth of fire");
        }
        check(!b.recruit((int)b.squads.size() - 1), "a second one: no MGs left in the armory");
        SquadDesign empty;
        check(!squadProblem(empty).empty(), "an empty squad can't be recruited");
    }
    LOGF("== built by hand: %d failures, %d refused drops\n", fails, g_dropFails);
    (void)win; (void)batch; (void)dir; (void)g;
}

// driving the Design Bureau with a made-up mouse
// a copy: the list is rebuilt every frame
struct Probe { bool ok = false; float x = 0, y = 0; explicit operator bool() const { return ok; } };
static Probe probe(int kind, int body, int prof, int idx, bool mirror = false) {
    for (auto& p : g_designerProbe)
        if (p.kind == kind && p.body == body && p.prof == prof && p.idx == idx && p.mirror == mirror) return {true, p.x, p.y};
    return {};
}
static void fakeFrames(App& a, GLFWwindow* win, Batch& batch, int n) {
    for (int i = 0; i < n; i++) frame(a, win, batch, 1 / 60.0f, false);
}
static void fakeDrag(App& a, GLFWwindow* win, Batch& batch, float x0, float y0, float x1, float y1, int button = 0) {
    g_fakeMouse.on = true;
    g_fakeMouse.x = x0; g_fakeMouse.y = y0;
    fakeFrames(a, win, batch, 2);
    g_fakeMouse.down[button] = true;
    fakeFrames(a, win, batch, 2);
    for (int i = 1; i <= 8; i++) {
        g_fakeMouse.x = x0 + (x1 - x0) * i / 8; g_fakeMouse.y = y0 + (y1 - y0) * i / 8;
        fakeFrames(a, win, batch, 1);
    }
    g_fakeMouse.down[button] = false;
    fakeFrames(a, win, batch, 2);
}
static void fakeClick(App& a, GLFWwindow* win, Batch& batch, float x, float y, int button = 0) { fakeDrag(a, win, batch, x, y, x, y, button); }

static void runEditTest(App& a, GLFWwindow* win, Batch& batch, const std::string& dir) {
    Game& g = a.g;
    a.designSel = (int)g.designs.size() - 1; // the free-form tank
    a.pvXray = false;
    fakeFrames(a, win, batch, 3);
    Design& d = g.designs[a.designSel];
    int fails = 0;
    auto check = [&](bool ok, const char* what) { LOGF("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; };
    LOGF("== design bureau editing (made-up mouse)\n");
    // 1. drag the roof's front corner forward
    if (Probe pp = probe(1 /*G_CORNER*/, 0, 0, 4)) {
        float u0 = d.bp.hull.side[4].u;
        fakeDrag(a, win, batch, pp.x, pp.y, pp.x + 30, pp.y);
        LOGF("    roof corner x %.2f -> %.2f\n", u0, d.bp.hull.side[4].u);
        check(d.bp.hull.side[4].u > u0 + 0.2f, "drag a hull corner");
    } else check(false, "hull corner 4 on screen");
    // 2. drag the dot on the belly up: a new corner (a notch)
    if (Probe pp = probe(2 /*G_MID*/, 0, 0, 0)) {
        size_t n0 = d.bp.hull.side.size();
        fakeDrag(a, win, batch, pp.x, pp.y, pp.x, pp.y - 12);
        LOGF("    outline corners %d -> %d\n", (int)n0, (int)d.bp.hull.side.size());
        check(d.bp.hull.side.size() == n0 + 1 && d.bp.hull.side[1].v > 0.5f, "drag a plate's dot: new corner");
        // 3. right-click it away
        if (Probe qq = probe(1, 0, 0, 1)) {
            fakeClick(a, win, batch, qq.x, qq.y, 1);
            check(d.bp.hull.side.size() == n0, "right-click removes the corner");
        } else check(false, "new corner on screen");
    } else check(false, "belly dot on screen");
    // 4. a click on a dot only selects the plate
    if (Probe pp = probe(2, 0, 0, 3)) {
        size_t n0 = d.bp.hull.side.size();
        fakeClick(a, win, batch, pp.x, pp.y);
        check(d.bp.hull.side.size() == n0 && g_designerSel[0] == 0 && g_designerSel[1] == 0 && g_designerSel[2] == 3, "click a plate: selected, no corner added");
        shot(a, win, batch, dir, "e1_plate_selected.png");
    } else check(false, "front plate dot on screen");
    // 5. slide a road wheel
    if (Probe pp = probe(3 /*G_WHEEL*/, 0, 0, 0)) {
        float x0 = d.wheelX.empty() ? 0 : d.wheelX[0];
        fakeDrag(a, win, batch, pp.x, pp.y, pp.x + 18, pp.y);
        LOGF("    wheel 0 x %.2f -> %.2f (%d wheels)\n", x0, d.wheelX.empty() ? 0.0f : d.wheelX[0], (int)d.wheelX.size());
        check(!d.wheelX.empty() && d.wheelX[0] > x0 + 0.1f, "drag a road wheel");
        // and remove one
        int n0 = d.roadWheels;
        fakeClick(a, win, batch, pp.x + 18, pp.y, 1);
        check(d.roadWheels == n0 - 1 && (int)d.wheelX.size() == d.roadWheels, "right-click removes a road wheel");
    } else check(false, "road wheel on screen");
    // 6. the cross-section: push the sponson out
    if (Probe pp = probe(1, 0, 1, 2)) {
        float u0 = d.bp.hull.cross[2].u;
        fakeDrag(a, win, batch, pp.x, pp.y, pp.x + 10, pp.y);
        LOGF("    sponson half width %.2f -> %.2f\n", u0, d.bp.hull.cross[2].u);
        check(d.bp.hull.cross[2].u > u0, "drag a cross-section corner");
    } else check(false, "cross corner on screen");
    // 7. an impossible move is refused: the nose corner dragged through the hull to the rear
    if (Probe pp = probe(1, 0, 0, 2)) {
        Probe r = probe(1, 0, 0, 6);
        float tx = r ? r.x - 40 : pp.x - 400;
        fakeDrag(a, win, batch, pp.x, pp.y, tx, pp.y);
        check(outlineSimple(d.bp.hull.side), "outline still simple after a crossing drag");
        LOGF("    message: %s\n", g_designerMsg.c_str());
        check(!g_designerMsg.empty(), "the refusal is explained");
    } else check(false, "nose corner on screen");
    // 8. zoom with the wheel over the side view
    if (Probe pp = probe(1, 0, 0, 3)) {
        g_fakeMouse.x = pp.x; g_fakeMouse.y = pp.y;
        fakeFrames(a, win, batch, 2);
        for (int i = 0; i < 4; i++) { g_fakeMouse.wheel = 1; fakeFrames(a, win, batch, 2); }
        Probe qq = probe(1, 0, 0, 3);
        check(qq && std::fabs(qq.x - pp.x) < 3 && std::fabs(qq.y - pp.y) < 3, "zoom keeps the point under the mouse");
        shot(a, win, batch, dir, "e2_zoomed.png");
        for (int i = 0; i < 4; i++) { g_fakeMouse.wheel = -1; fakeFrames(a, win, batch, 2); }
    }
    DesignStats st = computeStats(d, g.tech, g.faction);
    LOGF("    after editing: %d corners, %d wheels, %.1f t, errors: %s\n", (int)d.bp.hull.side.size(), d.roadWheels, st.weight,
         st.errors.empty() ? "none" : st.errors[0].c_str());
    shot(a, win, batch, dir, "e3_after_edits.png");
    // the other tabs of the right panel (where they sit at 1600x900)
    a.designSel = (int)g.designs.size() - 2; // a clean preset
    fakeFrames(a, win, batch, 2);
    struct Tab { int k; const char* name; };
    Tab tabs[] = {{1, "e4_vehicle_tab.png"}, {2, "e5_stats_tab.png"}, {3, "e6_armour_tab.png"}};
    for (auto& t : tabs) {
        fakeClick(a, win, batch, g_designerTabs[t.k][0], g_designerTabs[t.k][1]);
        g_fakeMouse.x = 10; g_fakeMouse.y = 450;
        fakeFrames(a, win, batch, 2);
        shot(a, win, batch, dir, t.name);
    }
    fakeClick(a, win, batch, g_designerTabs[0][0], g_designerTabs[0][1]);
    g_fakeMouse = FakeMouse{};
    fakeFrames(a, win, batch, 2);
    LOGF("== editing: %d failures\n", fails);
}

// `iron_arsenal --gallery <dir>`: every vehicle, gun, soldier pose and the train at close range.
void runGallery(App& a, GLFWwindow* win, Batch& batch, const char* dirC) {
    std::string dir = dirC;
    LOG = fopen((dir + "/gallery.log").c_str(), "w");
    if (!LOG) return;
    // every preset design, checked with all tech unlocked
    {
        Tech all;
        all.gunTier = 5; all.halftrack = all.medium = all.heavy = all.cast = all.large = all.wide = all.torsion = true;
        for (int f = 0; f < 2; f++)
            for (int i = 0; i <= 5; i++) {
                Design d = presetDesign(i, (Faction)f);
                DesignStats s = computeStats(d, all, (Faction)f);
                LOGF("%-22s %5.1f t  %4.0f hp  speed %.2f  crew %d+%d  hp %3.0f  size %.2f  press %.2f  susp %.2f  reload x%.2f  F %d/%d S %d/%d\n",
                     d.name.c_str(), s.weight, s.power, s.speed, s.crew, s.passengers, s.hp, s.size, s.pressure, s.suspLoad, s.reloadK,
                     (int)s.arm.hf.t, (int)s.arm.hf.a, (int)s.arm.hs.t, (int)s.arm.hs.a);
                for (auto& e : s.errors) LOGF("    X %s\n", e.c_str());
                for (auto& n : s.notes) LOGF("    ! %s\n", n.c_str());
                LOGF("    bom:");
                for (int k = 1; k < I_COUNT; k++) if (s.bom[k]) LOGF(" %s=%d", ITEMS[k].name, s.bom[k]);
                LOGF("\n");
            }
        // balance: the same box, upright plates vs sloped front and rear
        auto line = [&](const char* tag, const Design& d) {
            DesignStats s = computeStats(d, all, F_GERMANY);
            LOGF("%-26s %5.1f t  speed %.2f  build %3ds  money %3d  hull %2d plate %2d  front LOS %3d  side %3d  ride x%.2f  move acc %.2f  susp %.2f  cover %.2f  wheels %d  %s\n",
                 tag, s.weight, s.speed, (int)s.buildTime, s.moneyCost, s.bom[I_HULL], s.bom[I_PLATE], (int)s.armorF, (int)s.armorS, s.rideK,
                 s.moveAcc, s.suspLoad, s.arm.wheelCover, s.bom[I_WHEEL], s.errors.empty() ? "ok" : s.errors[0].c_str());
        };
        {
            Design box = presetDesign(3, F_GERMANY);
            box.bp.hull.side = {{-2.5f, 0.45f, 20}, {2.5f, 0.45f, 50}, {2.5f, 1.75f, 20}, {-2.5f, 1.75f, 30}};
            box.bp.hull.cross = {{1.0f, 0.45f, 30}, {1.0f, 1.05f, 15}, {1.4f, 1.05f, 30}, {1.4f, 1.75f, 0}};
            fixBody(box.bp.hull);
            box.bp.trackH = 1.05f;
            box.bp.tx = 0;
            box.wheelX.clear();
            autoLayout(box);
            line("box, upright plates", box);
            Design sl = box;
            sl.bp.hull.side = {{-2.5f, 0.45f, 20}, {2.5f, 0.45f, 50}, {1.2f, 1.75f, 20}, {-1.9f, 1.75f, 30}};
            sl.bp.tx = -0.3f;
            fixBody(sl.bp.hull);
            autoLayout(sl);
            line("box, front 45 rear 41 deg", sl);
            Design st = box;
            st.bp.hull.side = {{-2.5f, 0.45f, 20}, {2.5f, 0.45f, 50}, {2.5f, 0.9f, 50}, {2.2f, 1.3f, 50}, {2.2f, 1.75f, 20}, {-2.5f, 1.75f, 30}};
            fixBody(st.bp.hull);
            autoLayout(st);
            line("box, stepped nose", st);
            // balance: road wheels. More should be worth something, but not free
            for (int style = 0; style < 4; style++)
                for (int n : {3, 4, 5, 6, 8, 10}) {
                    Design w = presetDesign(3, F_GERMANY);
                    w.wheelStyle = style; w.roadWheels = n; w.wheelX.clear();
                    char tag[64];
                    static const char* sn[4] = {"bogie", "christie", "plain", "interleaved"};
                    snprintf(tag, sizeof tag, "%s x%d", sn[style], n);
                    line(tag, w);
                }
            line("free-form test", freeFormTank());
        }
        Tech start;
        for (int f = 0; f < 2; f++) {
            auto v = defaultDesigns((Faction)f);
            for (auto& d : v) {
                DesignStats s = computeStats(d, start, (Faction)f);
                LOGF("start tech: %-22s %s\n", d.name.c_str(), s.errors.empty() ? "buildable" : s.errors[0].c_str());
            }
        }
        fflush(LOG);
    }
    a.startGame(F_GERMANY, TEST_SEED);
    a.showHelp = false;
    a.showIntel = false;
    a.speed = 0;
    Game& g = a.g;
    g.units.clear();
    g.time = 100;
    auto enemyRow = [&](Faction f, float y) {
        g.enemyFaction = f;
        int types[5] = {E_ARMCAR, E_LIGHT, E_MED1, E_MED2, E_HEAVY};
        for (int i = 0; i < 5; i++) {
            g.spawnEnemy(types[i], 1);
            Unit& u = g.units.back();
            u.x = 56.0f + i * 2.2f; u.y = y;
            u.facing = 0.35f; u.turret = 0.35f + (i % 2 ? 0.5f : 0.0f);
            u.hasMove = false; u.moving = false;
        }
    };
    enemyRow(F_USSR, 20);
    enemyRow(F_GERMANY, 24);
    g.enemyFaction = F_USSR;
    // player designs: AT guns of every tier, a half-track, a casemate, a sloped Soviet-style tank
    for (int t = 1; t <= 5; t++) {
        Design d = g.designs[0]; d.gun = t; d.shield = 8; d.splitTrail = t >= 2;
        g.spawnVehicle(d, 56.0f + (t - 1) * 2.2f, 28);
        Unit& u = g.units.back(); u.x = 56.0f + (t - 1) * 2.2f; u.y = 28; u.facing = u.turret = 0.35f; u.hasMove = false;
    }
    {
        Design d = presetDesign(2, F_GERMANY); // half-track
        g.spawnVehicle(d, 56, 32); Unit& u = g.units.back(); u.x = 56; u.y = 32; u.facing = u.turret = 0.35f; u.hasMove = false;
        Design c = presetDesign(4, F_GERMANY);
        g.spawnVehicle(c, 58.2f, 32); Unit& v = g.units.back(); v.x = 58.2f; v.y = 32; v.facing = v.turret = 0.35f; v.hasMove = false;
        Design s = presetDesign(3, F_USSR);
        g.spawnVehicle(s, 60.4f, 32); Unit& w = g.units.back(); w.x = 60.4f; w.y = 32; w.facing = w.turret = 0.35f; w.hasMove = false;
        Design t2 = presetDesign(2, F_GERMANY); t2.gun = 4;
        g.spawnVehicle(t2, 62.6f, 32); Unit& h = g.units.back(); h.x = 62.6f; h.y = 32; h.facing = h.turret = 0.35f; h.hasMove = false;
        Design ff = freeFormTank();
        g.spawnVehicle(ff, 60.5f, 40); Unit& q = g.units.back(); q.x = 60.5f; q.y = 40; q.facing = 0.35f; q.turret = 0.9f; q.hasMove = false;
        Design car = handBuiltCar(), hb = handBuiltHalftrack(), ex = presetDesign(1, F_GERMANY);
        g.spawnVehicle(car, 58, 44); { Unit& c = g.units.back(); c.x = 58; c.y = 44; c.facing = c.turret = 0.35f; c.hasMove = false; }
        g.spawnVehicle(hb, 60.5f, 44); { Unit& c = g.units.back(); c.x = 60.5f; c.y = 44; c.facing = c.turret = 0.35f; c.hasMove = false; }
        g.spawnVehicle(ex, 63, 44); { Unit& c = g.units.back(); c.x = 63; c.y = 44; c.facing = c.turret = 0.35f; c.hasMove = false; }
        // towed gun behind a truck, a wreck
        Design p = g.designs[0]; p.gun = 4;
        g.spawnVehicle(p, 65, 32); Unit& tw = g.units.back(); tw.x = 65.5f; tw.y = 32; tw.facing = tw.turret = 0.35f; tw.towed = true; tw.moving = true; tw.hasMove = false;
        g.wrecks.push_back({enemyLook(E_MED1, F_USSR), 68.5f, 32, 0.35f, 1.2f, 30});
    }
    // infantry poses: walking, standing, aiming/kneeling, MG and AT rifle prone, in a trench
    for (int k = 0; k < 4; k++) {
        Unit& u = g.spawnPlayerInfantry(k == 2 ? 1 : (k == 3 ? 2 : 0));
        u.x = 56.0f + k * 2.0f; u.y = 36; u.facing = u.turret = 0.35f; u.hasMove = false;
        u.moving = k == 0; u.bob = 0.4f;
        if (k >= 1) u.lastFired = k == 1 ? -50.0f : 99.5f;
    }
    {
        SquadDesign sd;
        sd.name = "Assault group";
        sd.men = {{0, 0, W_MG}, {0, 1, W_MG}, {-0.5f, 0, W_ATRIFLE}, {-0.5f, 1, W_RIFLE}, {-0.5f, -1, W_RIFLE}};
        Unit& u = g.spawnSquad(sd);
        u.x = 69; u.y = 36; u.facing = u.turret = 0.35f; u.hasMove = false; u.lastFired = 99.5f;
        for (auto& m : u.troops) { m.x = 69 + m.sx * 0.94f - m.sy * 0.34f; m.y = 36 + m.sx * 0.34f + m.sy * 0.94f; }
    }
    g.place(B_TRENCH, 64, 36, 0, true); g.place(B_TRENCH, 64, 37, 0, true);
    {
        Unit& u = g.spawnPlayerInfantry(0);
        u.x = 64.5f; u.y = 36.8f; u.facing = u.turret = 0.35f; u.hasMove = false; u.lastFired = 99.5f;
    }
    g.faction = F_USSR;
    {
        Unit& u = g.spawnPlayerInfantry(0);
        u.x = 67; u.y = 36; u.facing = u.turret = 0.35f; u.hasMove = false; u.lastFired = 99.5f; u.team = 1;
    }
    g.faction = F_GERMANY;
    g.updateTroops(0); // place every man of every squad
    struct View { const char* name; float x, y, zoom; };
    View views[] = {{"g1_soviet.png", 60.5f, 20, 2.6f}, {"g2_german.png", 60.5f, 24, 2.6f}, {"g3_guns.png", 60.5f, 28, 2.6f},
                    {"g4_mixed.png", 62, 32, 2.4f}, {"g5_infantry.png", 61, 36, 4.0f}, {"g6_closeup.png", 63, 24, 4.0f},
                    {"g9_freeform.png", 60.5f, 40, 5.0f}, {"g10_handbuilt.png", 60.5f, 44, 4.2f}};
    for (auto& v : views) {
        a.cam.zoom = v.zoom;
        a.cam.centerOn(v.x, v.y);
        shot(a, win, batch, dir, v.name);
    }
    // the train, unloading at the platforms, then leaving
    g.train.state = 3;
    g.train.y = 30;
    g.train.wagons = {{I_ORE, 30}, {I_COAL, 20}, {I_WOOD, 30}, {I_RUBBER, 20}, {I_ENGINE, 2}};
    g.train.dist = 1.3f;
    a.cam.zoom = 1.6f;
    a.cam.centerOn(3, 24);
    shot(a, win, batch, dir, "g7_train.png");
    a.cam.zoom = 3.5f;
    a.cam.centerOn(2, 28.5f);
    shot(a, win, batch, dir, "g8_loco.png");
    // the Design Bureau: the example tank, things built by hand, the old presets, an AT gun
    g.designs.push_back(presetDesign(3, F_GERMANY)); // 2
    g.designs.push_back(presetDesign(4, F_GERMANY)); // 3
    g.designs.push_back(presetDesign(2, F_GERMANY)); // 4
    g.designs.push_back(handBuiltCar());             // 5
    g.designs.push_back(handBuiltHalftrack());       // 6
    g.designs.push_back(blankDesign(DK_TANK, F_GERMANY)); // 7
    g.designs.push_back(presetDesign(3, F_USSR));
    g.designs.push_back(presetDesign(5, F_GERMANY));
    g.designs.push_back(freeFormTank());
    a.showDesign = true;
    a.bureauMode = 0;
    struct DShot { int sel; const char* name; };
    DShot ds[] = {{1, "d0_example.png"}, {2, "d1_medium.png"}, {(int)g.designs.size() - 3, "d2_t34.png"}, {3, "d3_casemate.png"},
                  {4, "d4_halftrack.png"}, {0, "d5_atgun.png"}, {(int)g.designs.size() - 2, "d6_heavy.png"},
                  {(int)g.designs.size() - 1, "d7_freeform.png"}, {7, "d8_blank.png"}, {5, "d9_car.png"}, {6, "d10_handbuilt_halftrack.png"}};
    for (auto& s : ds) {
        a.designSel = s.sel;
        shot(a, win, batch, dir, s.name);
    }
    // the infantry page
    a.bureauMode = 1;
    a.squadSel = 1;
    shot(a, win, batch, dir, "d11_squads.png");
    a.bureauMode = 0;
    runEditTest(a, win, batch, dir);
    runBuildTest(a, win, batch, dir);
    // the UI at other window sizes (it scales with the window)
    struct WS { int w, h; const char* name; };
    WS sizes[] = {{1280, 720, "s1_1280x720.png"}, {1920, 1080, "s2_1920x1080.png"}};
    a.designSel = 3;
    for (auto& s : sizes) {
        glfwSetWindowSize(win, s.w, s.h);
        glfwPollEvents();
        int ww, wh;
        glfwGetWindowSize(win, &ww, &wh);
        LOGF("window %dx%d (asked %dx%d)\n", ww, wh, s.w, s.h);
        a.showDesign = false;
        a.cam.zoom = 1.0f;
        a.cam.centerOn(30, 28);
        shot(a, win, batch, dir, s.name);
        a.showDesign = true;
        std::string n = std::string("d_") + s.name;
        shot(a, win, batch, dir, n.c_str());
    }
    glfwSetWindowSize(win, 1600, 900);
    a.showDesign = false;
    fclose(LOG);
}

// ---------------------------------------------------------------- UI tour: every window once, one at a time.
// Run with --lang pl to see the Polish interface (the texts without a translation go to lang_missing.log).
void runUiTour(App& a, GLFWwindow* win, Batch& batch, const char* dirC) {
    std::string dir = dirC;
    LOG = fopen((dir + "/uitour.log").c_str(), "w");
    if (!LOG) return;
    a.screen = SCR_MENU;
    shot(a, win, batch, dir, "u01_menu.png");
    a.startGame(F_GERMANY, TEST_SEED);
    Game& g = a.g;
    auto closeAll = [&]() {
        a.showHelp = a.showIntel = a.showOptions = a.showArmory = a.showLogistics = a.showLabour = a.showDesign = false;
        a.selB = -1;
        for (auto& u : g.units) u.selected = false;
    };
    // a small factory so the inspector has something to show
    int pOre = mustPlace(g, B_PLATFORM, 2, 4);
    if (pOre >= 0) g.buildings[pOre].filter = I_ORE;
    mustPlace(g, B_FURNACE, 10, 5);
    belt(g, 4, 4, 9, 4, 0); belt(g, 10, 4, 10, 4, 1);
    int shop = mustPlace(g, B_MACHINESHOP, 16, 5);
    if (shop >= 0) g.buildings[shop].recipe = recipeOut(I_RBARREL);
    int hall = mustPlace(g, B_ASSEMBLY, 24, 20);
    g.orderTrain();
    sim(a, win, batch, 30);
    a.cam.zoom = 0.9f;
    a.cam.centerOn(24, 16);
    shot(a, win, batch, dir, "u02_help.png"); // the help window and the intel window are open at the start
    closeAll();
    a.showIntel = true;
    shot(a, win, batch, dir, "u03_intel.png");
    closeAll();
    a.showOptions = true;
    shot(a, win, batch, dir, "u04_options.png");
    closeAll();
    a.showArmory = true;
    shot(a, win, batch, dir, "u05_armory.png");
    closeAll();
    a.showLogistics = true;
    shot(a, win, batch, dir, "u06_trains.png");
    closeAll();
    a.showLabour = true;
    shot(a, win, batch, dir, "u07_labour.png");
    closeAll();
    a.selB = shop;
    shot(a, win, batch, dir, "u08_machine_shop.png");
    closeAll();
    a.selB = hall;
    shot(a, win, batch, dir, "u09_assembly_hall.png");
    closeAll();
    for (auto& u : g.units)
        if (u.team == 0 && u.kind == UK_INF) { u.selected = true; a.cam.centerOn(u.x, u.y); break; }
    shot(a, win, batch, dir, "u10_squad.png");
    closeAll();
    a.showDesign = true;
    a.bureauMode = 0;
    a.designSel = 1;
    shot(a, win, batch, dir, "u11_bureau.png");
    a.designSel = 0;
    shot(a, win, batch, dir, "u12_bureau_atgun.png");
    a.bureauMode = 1;
    a.squadSel = 0;
    shot(a, win, batch, dir, "u13_squads.png");
    a.bureauMode = 0;
    closeAll();
    // a fight: floating texts, unit labels, notifications
    Design pak = presetDesign(0, g.faction);
    g.spawnVehicle(pak, 54, 22);
    g.spawnVehicle(pak, 54, 30);
    for (auto& u : g.units) if (u.team == 0 && u.kind != UK_INF) u.hasMove = false;
    g.spawnEnemy(E_ARMCAR); g.spawnEnemy(E_LIGHT);
    for (int i = 0; i < 3; i++) g.spawnEnemy(E_INF);
    sim(a, win, batch, 16);
    a.cam.zoom = 1.2f;
    a.cam.centerOn(60, 26);
    for (auto& u : g.units) if (u.team == 0 && u.kind == UK_ATGUN) { u.selected = true; break; }
    shot(a, win, batch, dir, "u14_battle.png");
    closeAll();
    a.speed = 0;
    shot(a, win, batch, dir, "u15_paused.png");
    a.speed = 1;
    g.victory = true;
    g.victoryShown = false;
    shot(a, win, batch, dir, "u16_victory.png");
    g.victoryShown = true;
    g.gameOver = true;
    shot(a, win, batch, dir, "u17_defeat.png");
    g.gameOver = false;
    fclose(LOG);
}
