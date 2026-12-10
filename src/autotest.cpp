// Scripted self-test: `iron_arsenal --autotest <dir>` builds a small factory through the
// normal game API, fast-forwards the simulation, writes a log and PNG screenshots.
#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "app.h"
#include "models.h"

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
    LOGF("  t=%.0fs money=%d workers=%d/%d eff=%.2f train=%d\n", g.time, g.my().money, g.my().workers, g.workersNeeded(), g.workEff(), g.my().train.state);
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
    for (int i = 1; i < I_COUNT; i++) if (g.my().stock[i]) LOGF(" %s=%d", ITEMS[i].name, g.my().stock[i]);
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
    g.my().trainRepeat = true;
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
    while (g.my().stock[I_RIFLE] >= 5 && g.recruit(0)) rec++;
    LOGF("== recruited %d squads\n", rec);
    while (!g.wave.active() && g.time < 2000) sim(a, win, batch, 1);
    LOGF("== wave %d started at t=%.0f\n", g.wave.number - 1, g.time);
    sim(a, win, batch, 40);
    a.cam.zoom = 1.1f;
    a.cam.centerOn(58, 26);
    shot(a, win, batch, dir, "04_wave1.png");
    dumpUnits(g);
    for (int i = 0; i < 240 && g.wavesSurvived < 1; i++) sim(a, win, batch, 1);
    LOGF("== wave 1 done=%d at t=%.0f, money %d, gameOver=%d\n", g.wavesSurvived >= 1, g.time, g.my().money, g.gameOver);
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
    g.my().tech.gunTier = 5; g.my().tech.medium = g.my().tech.heavy = g.my().tech.cast = g.my().tech.large = g.my().tech.wide = g.my().tech.torsion = g.my().tech.halftrack = true;
    Design pak = g.my().designs[0];
    pak.gun = 4; pak.name = "7.5 cm PaK 40";
    g.my().trucks = 2;
    g.spawnVehicle(pak, 54, 20); g.spawnVehicle(pak, 54, 32);
    g.spawnVehicle(presetDesign(3, g.my().faction), 53, 26);
    g.spawnVehicle(presetDesign(2, g.my().faction), 52, 29);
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
    g.my().money += 5000;
    int hall = mustPlace(g, B_ASSEMBLY, 24, 24);
    if (hall >= 0) {
        g.buildings[hall].design = 0; // AT gun
        g.update(0.01f);
        Building& h = g.buildings[hall];
        LOGF("  hall need:");
        for (int i = 1; i < I_COUNT; i++) if (h.need[i]) LOGF(" %s=%d", ITEMS[i].name, h.need[i]);
        LOGF("  valid=%d\n", h.designValid);
        for (int i = 1; i < I_COUNT; i++) h.in[i] = h.need[i];
        g.my().workers += 20; // fully staff it so the timing is predictable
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
        int coal0 = g.my().stock[I_COAL], steel0 = g.my().stock[I_STEEL];
        int i0 = g.at(SX(24), SY(38));
        int cleared = g.clearBeltLine(i0);
        int left = 0;
        for (int y = 36; y <= 41; y++)
            for (int x = 20; x <= 30; x++)
                if (Building* b = g.bAt(SX(x), SY(y))) if (b->type == B_BELT) left += b->beltCount();
        LOGF("  clear line: %d items to the HQ (coal +%d, steel +%d), %d left on these belts\n", cleared,
             g.my().stock[I_COAL] - coal0, g.my().stock[I_STEEL] - steel0, left);
    }

    // 6. design bureau
    a.showDesign = true;
    a.designSel = 3;
    a.cam.zoom = 0.8f;
    a.cam.centerOn(30, 28);
    shot(a, win, batch, dir, "06_design.png");
    a.designSel = 0;
    g.my().designs[0].gun = 4;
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
        g.my().trainOrder = {{I_ORE, 2}, {I_COAL, 2}, {I_WOOD, 1}};
        g.my().trainRepeat = true;
    }});
    plan.push_back({520, "furnace 2 + steel lane", [&](Game& g) {
        int p;
        p = mustPlace(g, B_PLATFORM, 2, 16); if (p >= 0) g.buildings[p].filter = I_ORE;
        p = mustPlace(g, B_PLATFORM, 2, 20); if (p >= 0) g.buildings[p].filter = I_COAL;
        mustPlace(g, B_FURNACE, 10, 17);
        belt(g, 4, 16, 9, 16, 0); belt(g, 10, 16, 10, 16, 1);
        belt(g, 4, 20, 9, 20, 0); belt(g, 10, 20, 10, 19, 3);
        belt(g, 12, 18, 32, 18, 0); // steel lane, ends in the gun works
        g.my().trainOrder = {{I_ORE, 3}, {I_COAL, 3}, {I_WOOD, 1}};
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
        if (gw >= 0) setRecipe(gw, gunItem(std::min(g.my().tech.gunTier, 4)));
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
        g.my().trainOrder = {{I_ORE, 3}, {I_COAL, 3}, {I_WOOD, 1}, {I_RUBBER, 1}};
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
        int trainStateBefore = g.my().train.state;
        sim(a, win, batch, 1.0f);
        if (trainStateBefore == 0 && g.my().train.state != 0) {
            trainSpent += 40;
            for (auto& w : g.my().train.wagons) trainSpent += ITEMS[w.first].importPrice * ITEMS[w.first].wagonCap;
        }
        botT += 1; logT += 1;
        int sq, men, guns, veh, en;
        countUnits(g, sq, men, guns, veh, en);
        if (botT >= 5) {
            botT = 0;
            if (next < plan.size() && g.my().money >= plan[next].cost + 60) {
                int m0 = g.my().money;
                plan[next].fn(g);
                LOGF("[%s] BUILD %s (spent %d)\n", fmtTime(g.time).c_str(), plan[next].name, m0 - g.my().money);
                next++;
            }
            int miss = g.workersNeeded() - g.my().workers;
            if (miss > 0 && g.my().money >= miss * 8 + 40) { g.my().money -= miss * 8; g.my().workers += miss; }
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
                Item want = (atTeams + g.my().stock[I_ATRIFLE] < wantAT && g.my().stock[I_RIFLE] >= (onAT ? 2 : 12)) ? I_ATRIFLE : I_RIFLE;
                if (RECIPES[b.recipe].out != want) {
                    setRecipe(i, want);
                    LOGF("[%s] small arms -> %s\n", fmtTime(g.time).c_str(), want == I_ATRIFLE ? "AT rifles" : "carbines");
                }
            }
            // a sensible player stops building guns once their crews eat the budget
            int netNow = g.incomePerMin() - g.upkeepPerMin();
            for (auto& b : g.buildings)
                if (b.alive && b.type == B_ASSEMBLY && !b.working) {
                    if (b.design >= 0 && netNow < 25 && g.my().money < 1500) b.design = -1;
                    else if (b.design < 0 && (netNow >= 45 || g.my().money >= 1500)) b.design = 0;
                }
            bool soon = g.wave.timer < 100 || g.wave.active();
            if (sq < 2) soon = true;
            while (soon && atTeams < wantAT && g.my().stock[I_ATRIFLE] >= 1 && g.my().stock[I_RIFLE] >= 1 && g.my().money >= 60) { g.recruit(2); atTeams++; LOGF("[%s] recruited AT rifle team (%d)\n", fmtTime(g.time).c_str(), atTeams); }
            while (soon && sq < wantSq && g.my().stock[I_RIFLE] >= 5 && g.my().money >= 60 + (g.wave.timer < 100 || g.wave.active() ? 0 : reserve)) { g.recruit(0); sq++; }
            if (g.my().trucks < std::min(guns + 1, 5) && g.my().money > 600 && next >= plan.size()) g.buyTruck();
            int tier = std::min(g.my().tech.gunTier, 4);
            if (g.my().designs[0].gun != tier) {
                g.my().designs[0].gun = tier;
                g.my().designs[0].name = gunDesignName(tier, f);
                g.my().designs[0].shield = 8;
                for (int i = 0; i < (int)g.buildings.size(); i++)
                    if (g.buildings[i].alive && g.buildings[i].type == B_GUNWORKS) { setRecipe(i, gunItem(tier)); g.buildings[i].in.fill(0); g.buildings[i].prodEff = 0.6f; }
                LOGF("[%s] AT gun design now uses %s\n", fmtTime(g.time).c_str(), gunName(tier, f));
            }
            if (g.my().stock[I_STEEL] > 100) { g.my().money += (g.my().stock[I_STEEL] - 100) * ITEMS[I_STEEL].sellPrice; g.my().stock[I_STEEL] = 100; }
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
            for (auto& kv : c) comp += std::to_string(kv.second) + "x " + enemyName(kv.first, g.foe().faction) + ", ";
            LOGF("[%s] WAVE %d attacks: %s\n", fmtTime(g.time).c_str(), lastLaunched, comp.c_str());
            LOGF("         defenders: %d squads (%d men), %d AT guns (%s), %d vehicles | money %d | %d enemies already on field\n", sq,
                 men, guns, guns ? gunName(g.my().designs[0].gun, f) : "-", veh, g.my().money, en);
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
                 fmtTime(g.time).c_str(), g.my().money, g.incomePerMin() - g.upkeepPerMin(), trainSpent, g.my().workers, g.workersNeeded(),
                 g.my().produced[I_STEEL], g.my().produced[I_RIFLE], g.my().produced[I_GUN1] + g.my().produced[I_GUN2] + g.my().produced[I_GUN3] + g.my().produced[I_GUN4],
                 g.my().produced[I_PLATE], g.my().produced[I_MECH], g.my().produced[I_WHEEL], g.my().vehiclesBuilt, sq, men, guns, g.my().stock[I_PLATE],
                 g.my().stock[I_MECH], g.my().stock[I_WHEEL], g.my().stock[I_GUN1] + g.my().stock[I_GUN2] + g.my().stock[I_GUN3] + g.my().stock[I_GUN4], en);
        }
        if (!shotFactory && g.time > 25 * 60) {
            shotFactory = true;
            a.cam.zoom = 0.62f; a.cam.centerOn(28, 22);
            shot(a, win, batch, dir, f == F_GERMANY ? "pt_factory_de.png" : "pt_factory_su.png");
        }
    }
    LOGF("END t=%s nextWave=%d gameOver=%d survived=%d money=%d\n", fmtTime(g.time).c_str(), g.wave.number, g.gameOver, g.wavesSurvived, g.my().money);
    for (int i = 0; i < (int)g.buildings.size(); i++) {
        auto& b = g.buildings[i];
        if (b.alive && isMachine(b.type)) LOGF("  %-20s @%d,%d %s eff %.2f\n", BDEFS[b.type].name, b.x, b.y, b.status.c_str(), b.prodEff);
    }
    for (auto& m : g.my().log) LOGF("  msg: %s\n", m.text.c_str());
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
        Design d = g.my().designs[0]; d.gun = tier; d.shield = 8;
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
        {"3 Pz III-ish tanks vs 3 T-34/76", [&](Game& g) { for (int i = 0; i < 3; i++) { g.spawnVehicle(presetDesign(3, g.my().faction), 44, 16.0f + i * 3); g.units.back().hasMove = false; }
             for (int i = 0; i < 3; i++) addEnemy(g, E_MED1, 60, 16.0f + i * 3); }},
        {"3 medium tanks (gun IV, 60mm) vs 3 T-34/76", [&](Game& g) { Design d = presetDesign(3, g.my().faction); d.gun = 4; setRoleThick(d, PL_UFP, 60); setRoleThick(d, PL_TF, 60); d.bp.turret = TB_CAST;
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
        b.my().tech = all;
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
        b.my().squads.push_back(sd);
        b.my().money = 1000;
        b.my().stock[I_RIFLE] = 10; b.my().stock[I_MG] = 2; b.my().stock[I_ATRIFLE] = 1;
        int before = (int)b.units.size();
        bool ok = b.recruit((int)b.my().squads.size() - 1);
        check(ok && (int)b.units.size() == before + 1, "a squad designed by hand is recruited");
        if (ok) {
            const Unit& u = b.units.back();
            LOGF("    %s: %d men, w1 %d w2 %d w3 %d, money left %d, MGs left %d\n", u.name.c_str(), u.men, u.w1, u.w2, u.w3, b.my().money, b.my().stock[I_MG]);
            check(u.designed && u.w1 == W_ATRIFLE && u.w2 == W_MG && u.w3 == W_RIFLE, "every weapon of the squad fires");
            check(b.my().money == 1000 - squadMoney(sd) && b.my().stock[I_MG] == 0 && b.my().stock[I_RIFLE] == 8, "it took its money and its weapons");
            check(std::fabs(b.infScale(u, W_MG) - 2) < 0.01f && std::fabs(b.infScale(u, W_RIFLE) - 0.4f) < 0.01f, "two MGs, two rifles' worth of fire");
        }
        check(!b.recruit((int)b.my().squads.size() - 1), "a second one: no MGs left in the armory");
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
    a.designSel = (int)g.my().designs.size() - 1; // the free-form tank
    a.pvXray = false;
    fakeFrames(a, win, batch, 3);
    Design& d = g.my().designs[a.designSel];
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
    DesignStats st = computeStats(d, g.my().tech, g.my().faction);
    LOGF("    after editing: %d corners, %d wheels, %.1f t, errors: %s\n", (int)d.bp.hull.side.size(), d.roadWheels, st.weight,
         st.errors.empty() ? "none" : st.errors[0].c_str());
    shot(a, win, batch, dir, "e3_after_edits.png");
    // the other tabs of the right panel (where they sit at 1600x900)
    a.designSel = (int)g.my().designs.size() - 2; // a clean preset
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
        g.foe().faction = f;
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
    g.foe().faction = F_USSR;
    // player designs: AT guns of every tier, a half-track, a casemate, a sloped Soviet-style tank
    for (int t = 1; t <= 5; t++) {
        Design d = g.my().designs[0]; d.gun = t; d.shield = 8; d.splitTrail = t >= 2;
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
        Design p = g.my().designs[0]; p.gun = 4;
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
    g.my().faction = F_USSR;
    {
        Unit& u = g.spawnPlayerInfantry(0);
        u.x = 67; u.y = 36; u.facing = u.turret = 0.35f; u.hasMove = false; u.lastFired = 99.5f; u.team = 1;
    }
    g.my().faction = F_GERMANY;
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
    // every soldier pose, both armies, close up (rows: German rifle, Soviet rifle, MG / AT rifle)
    {
        const int poses[] = {SP_STAND, SP_WALK, SP_RUN, SP_CROUCH, SP_CROUCHWALK, SP_AIM, SP_KNEEL, SP_PRONE, SP_CRAWL, SP_DIG, SP_DEAD, SP_DEAD, SP_DEAD};
        const float phases[] = {0, 0.9f, 2.2f, 0, 1.2f, 0, 0, 0, 1.0f, 1.2f, 0, 1, 2};
        int n = (int)(sizeof(poses) / sizeof(poses[0]));
        for (int r = 0; r < 4; r++)
            for (int i = 0; i < n; i++) {
                int fac = r == 1 || r == 3 ? F_USSR : F_GERMANY;
                int w = r < 2 ? W_RIFLE : (i % 2 ? W_ATRIFLE : W_MG);
                g_poseDemo.push_back({76.0f + i * 0.75f, 12.0f + r * 1.1f, 0.35f, fac, poses[i], w, phases[i]});
            }
        struct V2s { const char* name; float x, y, zoom; };
        V2s pv[] = {{"g11_poses.png", 80.5f, 13.6f, 2.6f}, {"g12_soldiers_close.png", 77.6f, 12.4f, 4.5f}, {"g13_soldiers_far.png", 80.5f, 13.6f, 1.0f},
                    {"g14_zoom_a.png", 77.2f, 12.6f, 11}, {"g15_zoom_b.png", 80.2f, 12.6f, 11}, {"g16_zoom_c.png", 83.2f, 12.6f, 11},
                    {"g17_zoom_d.png", 77.2f, 14.8f, 11}, {"g18_zoom_e.png", 81.2f, 14.8f, 11}, {"g19_zoom_f.png", 84.2f, 14.8f, 11}};
        for (auto& v : pv) {
            a.cam.zoom = v.zoom;
            a.cam.centerOn(v.x, v.y);
            shot(a, win, batch, dir, v.name);
        }
        g_poseDemo.clear();
    }
    // the train, unloading at the platforms, then leaving
    g.my().train.state = 3;
    g.my().train.y = 30;
    g.my().train.wagons = {{I_ORE, 30}, {I_COAL, 20}, {I_WOOD, 30}, {I_RUBBER, 20}, {I_ENGINE, 2}};
    g.my().train.dist = 1.3f;
    a.cam.zoom = 1.6f;
    a.cam.centerOn(3, 24);
    shot(a, win, batch, dir, "g7_train.png");
    a.cam.zoom = 3.5f;
    a.cam.centerOn(2, 28.5f);
    shot(a, win, batch, dir, "g8_loco.png");
    // the Design Bureau: the example tank, things built by hand, the old presets, an AT gun
    g.my().designs.push_back(presetDesign(3, F_GERMANY)); // 2
    g.my().designs.push_back(presetDesign(4, F_GERMANY)); // 3
    g.my().designs.push_back(presetDesign(2, F_GERMANY)); // 4
    g.my().designs.push_back(handBuiltCar());             // 5
    g.my().designs.push_back(handBuiltHalftrack());       // 6
    g.my().designs.push_back(blankDesign(DK_TANK, F_GERMANY)); // 7
    g.my().designs.push_back(presetDesign(3, F_USSR));
    g.my().designs.push_back(presetDesign(5, F_GERMANY));
    g.my().designs.push_back(freeFormTank());
    a.showDesign = true;
    a.bureauMode = 0;
    struct DShot { int sel; const char* name; };
    DShot ds[] = {{1, "d0_example.png"}, {2, "d1_medium.png"}, {(int)g.my().designs.size() - 3, "d2_t34.png"}, {3, "d3_casemate.png"},
                  {4, "d4_halftrack.png"}, {0, "d5_atgun.png"}, {(int)g.my().designs.size() - 2, "d6_heavy.png"},
                  {(int)g.my().designs.size() - 1, "d7_freeform.png"}, {7, "d8_blank.png"}, {5, "d9_car.png"}, {6, "d10_handbuilt_halftrack.png"}};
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
    Design pak = presetDesign(0, g.my().faction);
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

// ================================================================ versus self-test
// `iron_arsenal --mptest <dir>`: two versus games in one process, joined by a pretend network that delays and
// bunches messages, each driven by a bot that only gives orders (as players do). Both run their own copy of the
// simulation through the lockstep; the test compares the two copies after every tick.
#include <chrono>
#include <deque>
#include <memory>
#include <thread>

#include "lockstep.h"

using HashParts = std::vector<std::pair<std::string, uint32_t>>;

// orders in the bot's own coordinates (as side 0 sees the map): turned round for side 1
struct MpBot {
    int s = 0;
    std::vector<Cmd> out;
    size_t next = 0;
    float botT = -1, assaultT = 60;
    int assaults = 0;
    bool splitDone = false, mergeDone = false, designNew = false, designEdit = false, designDel = false;
    bool squadNew = false, squadDel = false, misc = false, paused = false;
    int hallX = -1, hallY = -1, shopX = -1, shopY = -1;

    void tile(Game& g, int type, BType t, int x, int y, int a, int dir, int* wxOut = nullptr, int* wyOut = nullptr) {
        x = SX(x); y = SY(y);
        int wx = g.sideTX(s, x, BDEFS[t].w), wy = g.sideTY(s, y, BDEFS[t].h);
        out.push_back(tileCmd(type, wx, wy, a, Game::sideDir(s, dir)));
        if (wxOut) { *wxOut = wx; *wyOut = wy; }
    }
    void place(Game& g, BType t, int x, int y, int dir = 0) { tile(g, CMD_PLACE, t, x, y, t, dir); }
    void recipe(Game& g, BType t, int x, int y, Item it) { tile(g, CMD_RECIPE, t, x, y, recipeOut(it), 0); }
    void filter(Game& g, int x, int y, Item it) { tile(g, CMD_FILTER, B_PLATFORM, x, y, it, 0); }
    void belt(Game& g, int x0, int y0, int x1, int y1, int dir) {
        int dx = x1 > x0 ? 1 : (x1 < x0 ? -1 : 0), dy = y1 > y0 ? 1 : (y1 < y0 ? -1 : 0);
        for (int x = x0, y = y0;; x += dx, y += dy) {
            place(g, B_BELT, x, y, dir);
            if (x == x1 && y == y1) break;
        }
    }
    void train(int item, int n) { out.push_back(makeCmd(CMD_TRAINADD, item, n)); }
    Cmd units(int type, bool infOnly, int max, const Game& g) {
        Cmd c = makeCmd(type);
        for (auto& u : g.units)
            if (u.alive && u.team == s && (!infOnly || u.kind == UK_INF) && (int)c.ids.size() < max) c.ids.push_back(u.id);
        return c;
    }

    void think(Game& g) {
        if (g.time < botT + 5) return;
        botT = g.time;
        const Side& S = g.sd[s];
        static const int cost[8] = {1050, 520, 290, 400, 590, 290, 340, 790};
        if (next < 8 && S.money >= cost[next] + 60) {
            switch (next) {
                case 0:
                    place(g, B_PLATFORM, 2, 4); filter(g, 2, 4, I_ORE);
                    place(g, B_PLATFORM, 2, 8); filter(g, 2, 8, I_COAL);
                    place(g, B_PLATFORM, 2, 12); filter(g, 2, 12, I_WOOD);
                    place(g, B_FURNACE, 10, 5);
                    belt(g, 4, 4, 9, 4, 0); belt(g, 10, 4, 10, 4, 1);
                    belt(g, 4, 8, 9, 8, 0); belt(g, 10, 8, 10, 7, 3);
                    place(g, B_MACHINESHOP, 16, 5); recipe(g, B_MACHINESHOP, 16, 5, I_RBARREL);
                    belt(g, 12, 5, 15, 5, 0);
                    place(g, B_WOODSHOP, 10, 12);
                    belt(g, 4, 12, 9, 12, 0);
                    place(g, B_SMALLARMS, 16, 10);
                    belt(g, 16, 7, 16, 9, 1);
                    belt(g, 12, 12, 15, 12, 0); belt(g, 16, 12, 16, 12, 3);
                    belt(g, 18, 10, 36, 10, 0); belt(g, 37, 10, 37, 17, 1);
                    train(I_ORE, 2); train(I_COAL, 2); train(I_WOOD, 1);
                    out.push_back(makeCmd(CMD_TRAINREPEAT, 1));
                    break;
                case 1:
                    place(g, B_PLATFORM, 2, 16); filter(g, 2, 16, I_ORE);
                    place(g, B_PLATFORM, 2, 20); filter(g, 2, 20, I_COAL);
                    place(g, B_FURNACE, 10, 17);
                    belt(g, 4, 16, 9, 16, 0); belt(g, 10, 16, 10, 16, 1);
                    belt(g, 4, 20, 9, 20, 0); belt(g, 10, 20, 10, 19, 3);
                    belt(g, 12, 18, 32, 18, 0);
                    train(I_ORE, 1); train(I_COAL, 1);
                    break;
                case 2:
                    place(g, B_MACHINESHOP, 18, 15); recipe(g, B_MACHINESHOP, 18, 15, I_MECH);
                    place(g, B_INSERTER, 18, 17, 3);
                    place(g, B_INSERTER, 19, 14, 3);
                    belt(g, 14, 13, 36, 13, 0);
                    tile(g, CMD_LIMIT, B_MACHINESHOP, 18, 15, 40, 0);
                    break;
                case 3:
                    for (int k = 0; k < 8; k++) { place(g, B_TRENCH, 45, 12 + 2 * k); place(g, B_TRENCH, 46, 13 + 2 * k); }
                    break;
                case 4:
                    place(g, B_GUNWORKS, 33, 18); recipe(g, B_GUNWORKS, 33, 18, gunItem(1));
                    place(g, B_INSERTER, 36, 18, 0);
                    place(g, B_INSERTER, 36, 19, 2);
                    break;
                case 5:
                    place(g, B_ROLLING, 14, 15); recipe(g, B_ROLLING, 14, 15, I_PLATE);
                    place(g, B_INSERTER, 14, 17, 3);
                    place(g, B_INSERTER, 15, 14, 3);
                    break;
                case 6:
                    place(g, B_PLATFORM, 2, 22); filter(g, 2, 22, I_RUBBER);
                    belt(g, 4, 22, 21, 22, 0); belt(g, 22, 22, 22, 22, 3);
                    place(g, B_WHEELSHOP, 22, 20); recipe(g, B_WHEELSHOP, 22, 20, I_WHEEL);
                    place(g, B_INSERTER, 22, 19, 1);
                    belt(g, 24, 21, 36, 21, 0); belt(g, 37, 21, 37, 21, 3);
                    train(I_RUBBER, 1);
                    break;
                case 7:
                    place(g, B_ASSEMBLY, 37, 22);
                    tile(g, CMD_BUILDDESIGN, B_ASSEMBLY, 37, 22, 0, 0, &hallX, &hallY);
                    place(g, B_INSERTER, 38, 21, 1);
                    place(g, B_INSERTER, 39, 21, 1);
                    break;
            }
            next++;
        }
        if (g.workersNeeded(s) > S.workers) out.push_back(makeCmd(CMD_HIRE, 1));
        if (S.research < 0)
            for (int r = 0; r < RS_COUNT; r++) {
                bool ok = !((S.researched >> r) & 1u) && (RESEARCH[r].needs < 0 || ((S.researched >> RESEARCH[r].needs) & 1u));
                if (ok && S.money >= RESEARCH[r].cost + 400 && next >= 4) { out.push_back(makeCmd(CMD_RESEARCH, r)); break; }
            }
        int squads = 0;
        for (auto& u : g.units) if (u.alive && u.team == s && u.kind == UK_INF) squads++;
        if (S.stock[I_RIFLE] >= 5 && S.money >= 160 && squads < 5 + (int)(g.time / 100)) out.push_back(makeCmd(CMD_RECRUIT, 0));
        // the army: forward to the enemy headquarters every so often, dig in or take cover in between
        if (g.time >= assaultT) {
            assaultT = g.time + (s == 0 ? 80.0f : 95.0f);
            int hq = g.hqIndex(1 - s);
            if (hq >= 0) {
                const Building& h = g.buildings[hq];
                Cmd c = units(CMD_MOVE, false, 400, g);
                c.fx = h.x + BDEFS[B_HQ].w * 0.5f;
                c.fy = h.y + BDEFS[B_HQ].h * 0.5f;
                c.a = (assaults & 1) | 2;   // faced every other time; plain (no taking cover on the way)
                c.fz = g.sideFacing(s);
                out.push_back(c);
            }
            assaults++;
        } else if (g.time >= assaultT - 30 && g.time < assaultT - 25) {
            Cmd c = units(assaults % 2 ? CMD_DIG : CMD_COVER, true, 3, g);
            if (!c.ids.empty()) out.push_back(c);
        }
        if (!splitDone && g.time > 100) {
            for (auto& u : g.units)
                if (u.alive && u.team == s && u.kind == UK_INF && u.w1 == W_RIFLE && u.men >= 4) {
                    Cmd c = makeCmd(CMD_SPLIT);
                    c.ids.push_back(u.id);
                    out.push_back(c);
                    splitDone = true;
                    break;
                }
        } else if (splitDone && !mergeDone && g.time > 130) {
            Cmd c = makeCmd(CMD_MERGE);
            for (auto& u : g.units)
                if (u.alive && u.team == s && u.kind == UK_INF && u.w1 == W_RIFLE && u.men <= 5 && c.ids.size() < 2) c.ids.push_back(u.id);
            if (c.ids.size() == 2) out.push_back(c);
            mergeDone = true;
        }
        // the Design Bureau's orders: a new design, an edited one, one deleted; the same for squads
        if (!designNew && g.time > 60) {
            Design d = S.designs[0];
            d.name = s ? "Bot side 1" : "Bot side 0";
            Cmd c = makeCmd(CMD_DESIGN, (int)S.designs.size());
            c.blob = designBytes(d);
            out.push_back(c);
            designNew = true;
        } else if (designNew && !designEdit && g.time > 90) {
            Design d = S.designs.back();
            d.name += " mk2";
            Cmd c = makeCmd(CMD_DESIGN, (int)S.designs.size() - 1);
            c.blob = designBytes(d);
            out.push_back(c);
            designEdit = true;
        } else if (designEdit && !designDel && g.time > 150) {
            out.push_back(makeCmd(CMD_DESIGNDEL, (int)S.designs.size() - 1));
            designDel = true;
        }
        if (!squadNew && g.time > 70) {
            SquadDesign q = S.squads[0];
            q.name = "Bot squad";
            Cmd c = makeCmd(CMD_SQUAD, (int)S.squads.size());
            c.blob = squadBytes(q);
            out.push_back(c);
            squadNew = true;
        } else if (squadNew && !squadDel && g.time > 160) {
            out.push_back(makeCmd(CMD_SQUADDEL, (int)S.squads.size() - 1));
            squadDel = true;
        }
        if (!misc && g.time > 250) {
            misc = true;
            out.push_back(makeCmd(CMD_SELL, I_RIFLE, 1));
            out.push_back(makeCmd(CMD_TRUCK));
            Cmd r = makeCmd(CMD_RALLY);
            r.fx = g.sideX(s, 50.5f);
            r.fy = g.sideY(s, 30.5f);
            out.push_back(r);
            place(g, B_BELT, 30, 30, 0);
            tile(g, CMD_ROTATE, B_BELT, 30, 30, B_BELT, 1);
            tile(g, CMD_CLEARBELT, B_BELT, 18, 10, 1, 0);
            tile(g, CMD_DEMOLISH, B_BELT, 30, 30, 0, 0);
            out.push_back(makeCmd(CMD_EARLYWAVE)); // (nothing in a versus game)
        }
        if (s == 1 && !paused && g.time > 200) {
            out.push_back(makeCmd(CMD_PAUSE, 1));
            paused = true;
        }
    }
};

struct MpPipe {
    std::deque<std::pair<double, std::vector<uint8_t>>> q;
    double last = 0;
};

struct MpResult {
    int ticks[2] = {0, 0};
    int compared = 0, firstDiff = -1;
    int lsDesync[2] = {-1, -1};
    double maxFreeze = 0;  // longest time a game ran no tick at all
    double seconds = 0;    // time passed on the pretend clock
};

static MpResult mpRun(App& a, GLFWwindow* win, Batch& batch, const std::string& dir, unsigned seed, float minutes, int corruptAt,
                      bool shots) {
    MpResult res;
    if (shots) {
        a.screen = SCR_GAME;
        a.showHelp = a.showIntel = false;
        a.showResearch = true;
    }
    std::unique_ptr<Game> G[2] = {std::make_unique<Game>(), std::make_unique<Game>()};
    G[0]->initVersus(F_GERMANY, seed);
    G[1]->initVersus(F_GERMANY, seed);
    G[0]->me = 0;
    G[1]->me = 1;
    Lockstep L[2];
    const double latMean = 0.05; // one way: 30-70 ms, and now and then a packet that had to be sent again
    int delay = lockstepDelay((float)(2 * latMean * 1000));
    L[0].start(0, delay);
    L[1].start(1, delay);
    MpBot bot[2];
    bot[0].s = 0;
    bot[1].s = 1;
    MpPipe pipe[2];
    std::mt19937 nr(seed ^ 0x5eed);
    std::uniform_real_distribution<double> U(0, 1);
    std::map<int, std::pair<uint32_t, HashParts>> H[2];
    double now = 0, lastFrame[2] = {0, 0}, hitchUntil[2] = {0, 0}, lastStep[2] = {0, 0};
    float acc[2] = {0, 0};
    const double frameDt[2] = {1 / 60.0, 1 / 41.0};
    double pausedAt = -1;
    bool shotBattle = false;
    while (now < minutes * 60 + 30 && !(G[0]->gameOver && G[1]->gameOver && L[0].done > 0 && L[0].done == L[1].done)) {
        now += 1 / 480.0;
        for (int k = 0; k < 2; k++) {
            if (now < hitchUntil[k] || now - lastFrame[k] < frameDt[k]) continue;
            float dt = (float)(now - lastFrame[k]);
            lastFrame[k] = now;
            if (U(nr) < 0.002) hitchUntil[k] = now + (U(nr) < 0.2 ? 1.5 : 0.2); // a slow frame now and then, sometimes long
            Game& g = *G[k];
            MpPipe& in = pipe[1 - k];
            while (!in.q.empty() && in.q.front().first <= now) {
                L[k].receive(in.q.front().second);
                in.q.pop_front();
            }
            bot[k].think(g);
            for (Cmd& c : bot[k].out) L[k].local(c);
            bot[k].out.clear();
            if (k == 0 && g.paused) {
                if (pausedAt < 0) pausedAt = now;
                if (now - pausedAt > 3) { L[0].local(makeCmd(CMD_PAUSE, 0)); pausedAt = 1e9; }
            }
            acc[k] = std::min(acc[k] + dt, 0.5f);
            int steps = 0;
            while (steps < 8 && (acc[k] >= LS_TICK || L[k].behind()) && L[k].canStep()) {
                res.maxFreeze = std::max(res.maxFreeze, now - lastStep[k]);
                lastStep[k] = now;
                L[k].step(g);
                acc[k] = std::max(0.0f, acc[k] - LS_TICK);
                steps++;
                if (corruptAt > 0 && k == 1 && L[k].done == corruptAt) g.sd[0].money += 1; // a deliberate difference
                auto& e = H[k][L[k].done];
                e.first = stateHash(g, &e.second);
            }
            for (auto& m : L[k].out) {
                double lat = latMean - 0.02 + 0.04 * U(nr) + (U(nr) < 0.01 ? 0.25 : 0.0);
                double t = std::max(pipe[k].last, now + lat);
                pipe[k].last = t;
                pipe[k].q.push_back({t, std::move(m)});
            }
            L[k].out.clear();
        }
        // both copies after the same tick
        while (!H[0].empty() && !H[1].empty() && H[0].begin()->first == H[1].begin()->first) {
            auto& x = *H[0].begin();
            auto& y = *H[1].begin();
            if (x.second.first != y.second.first && res.firstDiff < 0) {
                res.firstDiff = x.first;
                LOGF("  !! the two games differ after tick %d:\n", x.first);
                for (size_t i = 0; i < x.second.second.size() && i < y.second.second.size(); i++)
                    LOGF("     %-10s %08x %08x%s\n", x.second.second[i].first.c_str(), x.second.second[i].second, y.second.second[i].second,
                         x.second.second[i].second != y.second.second[i].second ? "  <--" : "");
            }
            res.compared++;
            H[0].erase(H[0].begin());
            H[1].erase(H[1].begin());
        }
        if (shots && !shotBattle && G[0]->time > 560) {
            shotBattle = true;
            a.g = *G[0];
            a.cam.zoom = 0.5f;
            a.cam.centerOn(MAP_W * 0.5f, MAP_H * 0.5f);
            shot(a, win, batch, dir, "mp_battle_mid.png");
        }
        if ((int)(now * 480) % (480 * 60) == 0) {
            const Game& g = *G[0];
            int u[2] = {0, 0}, b[2] = {0, 0};
            for (auto& x : g.units) if (x.alive) u[x.team]++;
            for (auto& x : g.buildings) if (x.alive) b[x.owner]++;
            LOGF("  [%s] tick %d/%d  money %d/%d  units %d/%d  buildings %d/%d  research %d/%d done %x/%x  grants %d%s\n",
                 fmtTime(g.time).c_str(), L[0].done, L[1].done, g.sd[0].money, g.sd[1].money, u[0], u[1], b[0], b[1],
                 g.sd[0].research, g.sd[1].research, g.sd[0].researched, g.sd[1].researched, g.sd[0].grants, g.paused ? " PAUSED" : "");
        }
    }
    res.ticks[0] = L[0].done;
    res.ticks[1] = L[1].done;
    res.seconds = now;
    res.lsDesync[0] = L[0].desyncTick;
    res.lsDesync[1] = L[1].desyncTick;
    LOGF("  end: time %s, gameOver %d winner %d, hq hp %.0f / %.0f\n", fmtTime(G[0]->time).c_str(), (int)G[0]->gameOver, G[0]->winner,
         G[0]->hqIndex(0) >= 0 ? G[0]->buildings[G[0]->hqIndex(0)].hp : 0.0f, G[0]->hqIndex(1) >= 0 ? G[0]->buildings[G[0]->hqIndex(1)].hp : 0.0f);
    int tail = 0;
    for (int k = 0; k < 2; k++)
        for (int i = std::max(0, (int)G[k]->sd[k].log.size() - 6); i < (int)G[k]->sd[k].log.size(); i++, tail++)
            LOGF("  side %d msg: %s\n", k, G[k]->sd[k].log[i].text.c_str());
    if (shots) {
        for (int k = 0; k < 2; k++) {
            a.g = *G[k];
            a.cam.zoom = 0.85f;
            a.lookHome();
            shot(a, win, batch, dir, k ? "mp_home_side1.png" : "mp_home_side0.png");
        }
    }
    return res;
}

void runMpTest(App& a, GLFWwindow* win, Batch& batch, const char* dirC) {
    std::string dir = dirC;
    LOG = fopen((dir + "/mptest.log").c_str(), "w");
    if (!LOG) return;
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        LOGF("%s %s\n", ok ? "  ok  " : "  FAIL", what);
        if (!ok) fails++;
    };
    // designs and squads survive the trip through the wire unchanged
    for (Faction f : {F_GERMANY, F_USSR}) {
        Game t;
        t.init(f, TEST_SEED);
        bool same = true;
        for (auto& d : t.sd[0].designs) {
            std::vector<uint8_t> b = designBytes(d);
            Design back;
            ByteReader r(b);
            same = same && readDesign(r, back) && r.done() && designBytes(back) == b;
        }
        for (auto& q : t.sd[0].squads) {
            std::vector<uint8_t> b = squadBytes(q);
            SquadDesign back;
            ByteReader r(b);
            same = same && readSquad(r, back) && r.done() && squadBytes(back) == b;
        }
        check(same, f == F_GERMANY ? "German designs and squads: bytes -> design -> the same bytes" : "Soviet designs and squads: the same");
    }
    {   // an order survives the trip
        Cmd c = tileCmd(CMD_PLACE, 12, 34, B_BELT, 3);
        c.ids = {5, 6, 7};
        c.fx = 1.5f;
        c.blob = {1, 2, 3};
        ByteWriter w;
        writeCmd(w, c);
        Cmd back;
        ByteReader r(w.b);
        check(readCmd(r, back) && r.done() && back.type == c.type && back.x == 12 && back.y == 34 && back.dir == 3 && back.ids == c.ids &&
                  back.fx == 1.5f && back.blob == c.blob,
              "an order: bytes and back");
        ByteReader bad(w.b.data(), w.b.size() - 2);
        Cmd junk;
        check(!readCmd(bad, junk), "a cut-off order is refused");
    }
    {   // both computers build the same battlefield, each side the other's mirror image
        Game x, y;
        x.initVersus(F_USSR, 99);
        y.initVersus(F_USSR, 99);
        check(stateHash(x) == stateHash(y), "the same seed: the same versus battlefield");
        int h0 = x.hqIndex(0), h1 = x.hqIndex(1);
        bool mirrored = h0 >= 0 && h1 >= 0 && x.buildings[h1].x == MAP_W - x.buildings[h0].x - BDEFS[B_HQ].w &&
                        x.buildings[h1].y == MAP_H - x.buildings[h0].y - BDEFS[B_HQ].h;
        check(mirrored, "the two headquarters face each other");
        check(x.sd[0].faction == F_USSR && x.sd[1].faction == F_GERMANY, "the host chose the Soviet side, the guest is German");
        int u0 = 0, u1 = 0;
        for (auto& u : x.units) (u.team == 0 ? u0 : u1)++;
        check(u0 == u1 && u0 > 0, "both start with the same squads");
        std::string why;
        int fw = BDEFS[B_FURNACE].w, fh = BDEFS[B_FURNACE].h;
        int mx = x.sideTX(1, SX(10), fw), my = x.sideTY(1, SY(5), fh);
        check(x.canPlace(B_FURNACE, SX(10), SY(5), 0, &why, 0), "side 0 builds a furnace by its railway");
        check(x.canPlace(B_FURNACE, mx, my, 0, &why, 1), "side 1 builds one in the same place on its side");
        check(!x.canPlace(B_FURNACE, mx, my, 0, &why, 0), "side 0 can't build on the enemy's half");
    }
    LOGF("== two games, 25 minutes, bots on both sides\n");
    MpResult r = mpRun(a, win, batch, dir, TEST_SEED, 25, -1, true);
    float pace = (float)(r.ticks[0] * LS_TICK / r.seconds);
    LOGF("  ticks %d / %d, compared %d, first difference %d, lockstep desync %d / %d; the game ran at %.0f%% of real time, "
         "longest freeze %.2f s\n", r.ticks[0], r.ticks[1], r.compared, r.firstDiff, r.lsDesync[0], r.lsDesync[1], pace * 100, r.maxFreeze);
    check(r.firstDiff < 0 && r.compared > 1000, "the two copies stayed identical after every tick");
    check(r.lsDesync[0] < 0 && r.lsDesync[1] < 0, "the lockstep's own hash check agrees");
    check(pace > 0.9f, "the game keeps pace with the clock (over 90%) despite slow frames and late packets");
    check(r.maxFreeze < 2.5, "it never freezes for longer than the slowest frame (1.5 s) and a late packet");
    LOGF("== the same with a deliberate difference at tick 300\n");
    MpResult bad = mpRun(a, win, batch, dir, TEST_SEED + 1, 0.5f, 300, false);
    LOGF("  first difference %d, lockstep desync %d / %d\n", bad.firstDiff, bad.lsDesync[0], bad.lsDesync[1]);
    check(bad.firstDiff == 300, "the test sees the difference at once");
    int det = std::max(bad.lsDesync[0], bad.lsDesync[1]);
    check(det >= 300 && det <= 300 + LS_HASH_EVERY, "the lockstep spots it within a second");
    LOGF("== versus self-test: %d failures\n", fails);
    fclose(LOG);
    LOG = nullptr;
}

// `iron_arsenal --mpnet host|join DIR`: the whole versus path between two processes on this computer: the codes
// (swapped through files in DIR), the direct link, the hello and start, and three minutes of play by two bots
// through the lockstep, whose own hash check compares the two games every second. Start both at once.
bool vsTestHost(App& a, Faction f);
bool vsTestJoin(App& a, const std::string& code);
bool vsTestAccept(App& a, const std::string& code);
void vsTestPump(App& a);
void vsTestLeave(App& a);
std::string vsTestStatus(App& a, bool& playing, bool& failed, int& done, int& matched);
bool vsTestInStep(App& a);
std::string vsTestCode(App& a);
extern int g_vsTickLimit;

static bool readFile(const std::string& p, std::string& out) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    out = buf;
    return n > 0;
}
static void writeFileAtomic(const std::string& p, const std::string& s) {
    std::string tmp = p + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    fwrite(s.data(), 1, s.size(), f);
    fclose(f);
    std::remove(p.c_str());
    std::rename(tmp.c_str(), p.c_str());
}

void runMpNet(App& a, GLFWwindow* win, Batch& batch, const char* role, const char* dirC) {
    std::string dir = dirC;
    bool host = std::strcmp(role, "host") == 0;
    LOG = fopen((dir + (host ? "/mpnet_host.log" : "/mpnet_join.log")).c_str(), "w");
    if (!LOG) return;
    using clk = std::chrono::steady_clock;
    auto t0 = clk::now();
    auto secs = [&]() { return std::chrono::duration<double>(clk::now() - t0).count(); };
    auto nap = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    const int LIMIT = 30 * 180; // three minutes of play
    g_vsTickLimit = LIMIT;
    bool ok = false;
    std::string code;
    if (host) {
        if (!vsTestHost(a, F_USSR)) { LOGF("host() failed\n"); fclose(LOG); return; }
        while (vsTestCode(a).empty() && secs() < 20) { vsTestPump(a); nap(5); }
        writeFileAtomic(dir + "/host_code.txt", vsTestCode(a));
        LOGF("[%.1f] host code %s\n", secs(), vsTestCode(a).c_str());
        while (!readFile(dir + "/reply_code.txt", code) && secs() < 60) { vsTestPump(a); nap(20); }
        LOGF("[%.1f] reply code %s, accept %d\n", secs(), code.c_str(), (int)vsTestAccept(a, code));
    } else {
        while (!readFile(dir + "/host_code.txt", code) && secs() < 60) nap(20);
        LOGF("[%.1f] host code %s, join %d\n", secs(), code.c_str(), (int)vsTestJoin(a, code));
        while (vsTestCode(a).empty() && secs() < 30) { vsTestPump(a); nap(5); }
        writeFileAtomic(dir + "/reply_code.txt", vsTestCode(a));
        LOGF("[%.1f] reply code %s\n", secs(), vsTestCode(a).c_str());
    }
    MpBot bot;
    bool playing = false, failed = false, started = false;
    int done = 0, matched = 0;
    double last = secs(), lastLog = 0, reached = -1;
    while (secs() < 400) {
        double now = secs();
        float dt = (float)(now - last);
        last = now;
        std::string st = vsTestStatus(a, playing, failed, done, matched);
        if (failed && reached >= 0 && vsTestInStep(a)) {
            // the other game reached the end first and closed: fine, as long as the two stayed in step
            ok = matched >= LIMIT / LS_HASH_EVERY - 2;
            LOGF("[%.1f] the other game finished first: %s\n", now, st.c_str());
            break;
        }
        if (failed) { LOGF("[%.1f] FAILED: %s\n", now, st.c_str()); break; }
        if (!playing) vsTestPump(a);
        else {
            if (!started) {
                started = true;
                bot.s = a.g.me;
                LOGF("[%.1f] the battle starts: side %d, %s\n", now, a.g.me, factionName(a.g.my().faction));
            }
            versusFrame(a, dt);
            bot.think(a.g);
            for (Cmd& c : bot.out) a.cmd(c);
            bot.out.clear();
            if (done >= LIMIT && reached < 0) reached = now;
            if (reached >= 0 && now - reached > 5) { ok = matched >= LIMIT / LS_HASH_EVERY - 2; LOGF("[%.1f] %s\n", now, st.c_str()); break; }
        }
        if (now - lastLog > 15) {
            lastLog = now;
            LOGF("[%.1f] %s, money %d, units %d\n", now, st.c_str(), a.g.my().money, (int)a.g.units.size());
        }
        if ((int)(now * 10) % 30 == 0) glfwPollEvents();
        nap(4);
    }
    LOGF("%s\n", ok ? "PASS" : "FAIL");
    vsTestLeave(a);
    g_vsTickLimit = 0;
    fclose(LOG);
    LOG = nullptr;
    (void)win; (void)batch;
}

// ------------------------------------------------------------------ HE shells and direct control (--hetest dir)
// 1. how many men one HE shell kills, by distance and by how they lie (statistics over many bursts)
// 2. a tank fires at a squad in the open on its own; 3. a player drives a tank and an infantry squad by hand
// (direct control orders), shoots at a point; screenshots of a burst frame by frame and of the direct-control view
void runHeTest(App& a, GLFWwindow* win, Batch& batch, const char* dirC) {
    std::string dir = dirC;
    LOG = fopen((dir + "/hetest.log").c_str(), "w");
    if (!LOG) return;
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        LOGF("  %s %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok) fails++;
    };
    a.startGame(F_GERMANY, TEST_SEED);
    a.showHelp = false;
    a.showIntel = false;
    Game& g = a.g;
    g.wave.timer = 1e9f;
    g.units.clear();
    g.fallen.clear();
    // a shooter far away (only its weapon matters for heBlast)
    Design td = presetDesign(3, F_GERMANY);
    td.gun = 4;
    g.spawnVehicle(td, 52, 10);
    int tankId = g.units.back().id;
    auto squadAt = [&](float x, float y, int stance, bool trench) {
        g.my().faction = F_USSR;
        Unit& u = g.spawnPlayerInfantry(0, 1);
        g.my().faction = F_GERMANY;
        u.x = x; u.y = y; u.facing = u.turret = PI_F; u.hasMove = false;
        u.stance = stance;
        (void)trench;
        return u.id;
    };
    // 1. statistics
    LOGF("== one 75 mm HE shell (Gun IV), 5-man squad, 300 bursts each: average killed\n");
    struct Case { const char* name; int stance; bool trench; float off; };
    Case cases[] = {{"standing, burst in the middle", ST_STAND, false, 0}, {"standing, 1 tile (4.5 m) off", ST_STAND, false, 1},
                    {"standing, 2 tiles off", ST_STAND, false, 2}, {"standing, 3 tiles off", ST_STAND, false, 3},
                    {"prone, in the middle", ST_PRONE, false, 0}, {"prone, 1 tile off", ST_PRONE, false, 1},
                    {"in a trench, in the middle", ST_AUTO, true, 0}, {"in a trench, 1 tile off", ST_AUTO, true, 1}};
    float avg[8];
    g.place(B_TRENCH, 66, 40, 0, true); g.place(B_TRENCH, 67, 40, 0, true); g.place(B_TRENCH, 65, 40, 0, true);
    for (int ci = 0; ci < 8; ci++) {
        const Case& C = cases[ci];
        int killed = 0, n = 300;
        for (int k = 0; k < n; k++) {
            float sx = C.trench ? 66.5f : 70.0f, sy = C.trench ? 40.5f : 30.0f;
            int id = squadAt(sx, sy, C.stance, C.trench);
            Unit* u = g.unitById(id);
            g.updateTroops(0);
            for (auto& m : u->troops) { m.x = sx + (m.x - sx) * 0.5f; m.y = sy + (m.y - sy) * 0.5f; m.moving = false; } // a tight group (about 2 m apart)
            if (C.trench) for (auto& m : u->troops) { m.x = std::clamp(m.x, 65.1f, 67.9f); m.y = 40.5f; }
            int before = u->men;
            Unit* shooter = g.unitById(tankId);
            g.heBlast(sx + C.off, sy, W_GUN4, *shooter);
            u = g.unitById(id);
            killed += before - (u && u->alive ? u->men : 0);
            g.units.erase(std::remove_if(g.units.begin(), g.units.end(), [&](const Unit& q) { return q.id == id; }), g.units.end());
        }
        avg[ci] = killed / (float)n;
        LOGF("  %-32s %.2f of 5\n", C.name, avg[ci]);
    }
    check(avg[0] > 4.0f, "a burst in the middle of a standing group kills nearly everyone");
    check(avg[1] > 2.0f, "4.5 m off still kills most of them");
    check(avg[3] < avg[2] && avg[2] < avg[1], "fewer die the farther off it bursts");
    check(avg[5] < avg[1] * 0.6f, "lying down saves many");
    check(avg[7] < avg[1] * 0.25f, "a trench saves most");
    g.fallen.clear();
    g.blasts.clear(); g.debris.clear(); g.craters.clear(); g.puffs.clear();

    // 2. a tank against a squad in the open, by itself
    LOGF("== a tank (75 mm) against a rifle squad standing in the open, 40 s\n");
    {
        Unit* t = g.unitById(tankId);
        t->x = 60; t->y = 24; t->facing = t->turret = 0; t->hasMove = false;
        int id = squadAt(68.5f, 24, ST_STAND, false);
        Unit* s = g.unitById(id);
        s->fireMode = FM_HOLD; // they just stand there
        g.updateTroops(0);
        int shots = 0;
        float lastF = -100;
        for (int i = 0; i < 40 * 30; i++) {
            g.update(1.0f / 30);
            Unit* tt = g.unitById(tankId);
            if (tt && tt->lastFired != lastF) { lastF = tt->lastFired; shots++; }
            s = g.unitById(id);
            if (!s) break;
        }
        s = g.unitById(id);
        LOGF("  after %d shots: squad %s (%d men left), %d dead on the field, %d craters\n", shots, s ? "alive" : "wiped out",
             s ? s->men : 0, (int)g.fallen.size(), (int)g.craters.size());
        check(!s || s->men <= 2, "HE fire wrecks a squad standing in the open");
        int thrown = 0;
        for (auto& f : g.fallen) thrown += f.x != 0 && f.lie >= 0 ? 1 : 0;
        check(!g.fallen.empty(), "the dead lie on the field");
    }
    // 3. direct control: a tank
    LOGF("== direct control: tank\n");
    {
        Unit* t = g.unitById(tankId);
        t->x = 60; t->y = 30; t->facing = 0; t->turret = 0; t->hasMove = false;
        int id = squadAt(67.5f, 34, ST_STAND, false);
        Unit* s = g.unitById(id);
        s->fireMode = FM_HOLD;
        g.updateTroops(0);
        for (auto& u : g.units) u.selected = u.id == tankId;
        toggleDirect(a);
        t = g.unitById(tankId);
        check(t && t->dc && a.dcUnit == tankId, "E takes control of the selected tank");
        float x0 = t->x;
        Cmd c = makeCmd(CMD_DRIVE, 0, 0);
        c.ids.push_back(tankId);
        c.fx = 1; c.fy = 0; c.x = 6800; c.y = 3400;
        a.cmd(c);
        for (int i = 0; i < 60; i++) g.update(1.0f / 30);
        t = g.unitById(tankId);
        LOGF("  W held 2 s: moved %.2f tiles (speed %.2f), turret %.2f rad toward aim %.2f\n", t->x - x0, t->speed, t->turret,
             std::atan2(34 - t->y, 67.5f - t->x));
        check(t->x - x0 > t->speed * 1.5f, "W drives forward");
        float f0 = t->facing;
        c.fx = 0; c.fy = 1; a.cmd(c);
        for (int i = 0; i < 30; i++) g.update(1.0f / 30);
        t = g.unitById(tankId);
        check(t->facing > f0 + 0.3f, "A turns the hull");
        c.fx = 0; c.fy = 0; a.cmd(c);
        for (int i = 0; i < 60; i++) g.update(1.0f / 30);
        t = g.unitById(tankId);
        check(std::fabs(std::remainder(t->turret - std::atan2(34 - t->y, 67.5f - t->x), 2 * PI_F)) < 0.05f, "the turret follows the mouse");
        // the squad has been walking on (the computer's men march on the HQ): aim where it is now
        float ax = 67.5f, ay = 34;
        if (Unit* sq = g.unitById(id)) {
            sq->x = 66; sq->y = 33; sq->hasMove = false;
            sq->stance = ST_STAND;
            for (int k = 0; k < (int)sq->troops.size(); k++) { sq->troops[k].x = 66 + 0.5f * (k % 3); sq->troops[k].y = 33 + 0.5f * (k / 3); }
            ax = 66.5f; ay = 33.25f;
        }
        c.x = (int)(ax * 100); c.y = (int)(ay * 100);
        a.cmd(c);
        for (int i = 0; i < 20; i++) {
            g.update(1.0f / 30);
            if (Unit* sq = g.unitById(id)) { // hold them there
                sq->x = 66; sq->y = 33;
                for (int k = 0; k < (int)sq->troops.size(); k++) { sq->troops[k].x = 66 + 0.5f * (k % 3); sq->troops[k].y = 33 + 0.5f * (k / 3); sq->troops[k].moving = false; }
            }
        }
        int before = g.unitById(id) ? g.unitById(id)->men : 0;
        size_t craters0 = g.craters.size();
        c.a = 1; a.cmd(c); // left button: fire
        g.update(1.0f / 30);
        c.a = 0; a.cmd(c);
        check(g.craters.size() == craters0 + 1, "left click fires an HE shell at the cross-hair");
        if (g.craters.size() > craters0) {
            const Crater& cr = g.craters.back();
            LOGF("  shell landed %.2f tiles from the aim point\n", std::hypot(cr.x - ax, cr.y - ay));
            check(std::hypot(cr.x - ax, cr.y - ay) < 1.5f, "it lands near the aim point");
            Unit* sq = g.unitById(id);
            if (sq) for (auto& m : sq->troops) LOGF("    man at %.2f tiles from the burst (posture %d)\n", std::hypot(m.x - cr.x, m.y - cr.y), g.manPosture(*sq, (int)(&m - &sq->troops[0])));
            for (auto& f : g.fallen) LOGF("    dead at %.2f tiles\n", std::hypot(f.x - cr.x, f.y - cr.y));
        }
        Unit* s2 = g.unitById(id);
        LOGF("  squad at the aim point: %d -> %d men\n", before, s2 ? s2->men : 0);
        check(!s2 || s2->men < before, "the shell kills men where it bursts");
        // screenshots: the burst frame by frame (a fresh one, the camera on it)
        a.cam.zoom = 3.2f;
        a.cam.centerOn(66.5f, 33);
        a.speed = 0;
        g.blasts.clear(); g.debris.clear();
        Unit* sh = g.unitById(tankId);
        g.heBlast(66.5f, 33.2f, W_GUN4, *sh);
        const char* names[5] = {"h1_burst_0.03s.png", "h2_burst_0.15s.png", "h3_burst_0.4s.png", "h4_burst_1.2s.png", "h5_burst_4s.png"};
        float at[5] = {0.03f, 0.15f, 0.4f, 1.2f, 4.0f};
        float tt = 0;
        for (int k = 0; k < 5; k++) {
            while (tt < at[k]) { g.update(1.0f / 60); tt += 1.0f / 60; }
            shot(a, win, batch, dir, names[k]);
        }
        // the direct-control view: cross-hair on the enemy
        g_fakeMouse.on = true;
        V2 p = a.cam.toScreen(67.5f, 34, 0);
        a.cam.zoom = 2.2f;
        for (int k = 0; k < 4; k++) frame(a, win, batch, 1.0f / 30, true);
        p = a.cam.toScreen(66.5f, 33.5f, 0);
        g_fakeMouse.x = p.x; g_fakeMouse.y = p.y;
        for (int k = 0; k < 30; k++) frame(a, win, batch, 1.0f / 30, true);
        g_capturePath = dir + "/h6_direct_tank.png";
        frame(a, win, batch, 1.0f / 30, true);
        g_capturePath.clear();
        LOGF("screenshot h6_direct_tank.png\n");
        g_fakeMouse.on = false;
        toggleDirect(a);
        g.update(1.0f / 30);
        t = g.unitById(tankId);
        check(t && !t->dc && a.dcUnit < 0, "E again lets go");
    }
    // 4. direct control: an infantry squad, camera-relative WASD
    LOGF("== direct control: infantry\n");
    {
        Unit& me = g.spawnPlayerInfantry(0, 0);
        me.x = 58; me.y = 40; me.hasMove = false;
        int id = me.id;
        g.updateTroops(0);
        for (auto& u : g.units) u.selected = u.id == id;
        toggleDirect(a);
        Cmd c = makeCmd(CMD_DRIVE, 0, 0);
        c.ids.push_back(id);
        c.fx = 1; c.fy = 0; c.x = 6500; c.y = 4000;
        a.cmd(c);
        for (int i = 0; i < 60; i++) g.update(1.0f / 30);
        Unit* u = g.unitById(id);
        float walked = u->x - 58;
        c.b = 1; a.cmd(c); // Shift: sprint
        float xs = u->x;
        for (int i = 0; i < 60; i++) g.update(1.0f / 30);
        u = g.unitById(id);
        float sprinted = u->x - xs;
        LOGF("  2 s walking: %.2f tiles, 2 s sprinting: %.2f tiles\n", walked, sprinted);
        check(walked > 0.5f && sprinted > walked * 1.4f, "the squad walks with WASD and sprints with Shift");
        c.b = 0; a.cmd(c);
        orderSelected(a, CMD_STANCE, ST_PRONE);
        xs = u->x;
        for (int i = 0; i < 60; i++) g.update(1.0f / 30);
        u = g.unitById(id);
        LOGF("  2 s crawling: %.2f tiles\n", u->x - xs);
        check(u->x - xs < walked * 0.5f, "prone, they crawl");
        int prone = 0;
        for (int i = 0; i < (int)u->troops.size(); i++) prone += g.manPosture(*u, i) == PO_PRONE;
        check(prone == (int)u->troops.size(), "every man is down");
        toggleDirect(a);
    }
    // 5. orders: fire modes, ammunition
    LOGF("== orders\n");
    {
        Unit* t = g.unitById(tankId);
        for (auto& u : g.units) u.selected = u.id == tankId;
        orderSelected(a, CMD_AMMO, AM_AP);
        check(t->ammo == AM_AP && !g.fireHE(*t, nullptr, t->w1), "AP chosen: no HE even at buildings");
        orderSelected(a, CMD_AMMO, AM_AUTO);
        check(g.fireHE(*t, nullptr, t->w1), "by target: HE at a building");
        orderSelected(a, CMD_FIREMODE, FM_HOLD);
        check(t->fireMode == FM_HOLD, "hold fire set");
        orderSelected(a, CMD_FIREMODE, FM_FREE);
    }
    // drawing cost of the new men: 20 squads (100 men) on screen, vsync off, average over 60 frames
    {
        LOGF("== drawing 100 men\n");
        auto timeFrames = [&](const char* what) {
            glfwSwapInterval(0);
            float zooms[3] = {1.0f, 2.2f, 4.5f};
            for (float z : zooms) {
                a.cam.zoom = z;
                a.cam.centerOn(60.4f, 21.3f);
                for (int k = 0; k < 5; k++) frame(a, win, batch, 0, false);
                double t0 = glfwGetTime();
                for (int k = 0; k < 60; k++) frame(a, win, batch, 0, false);
                LOGF("  %s, zoom %.1f: %.2f ms per frame\n", what, z, (glfwGetTime() - t0) * 1000 / 60);
            }
            glfwSwapInterval(1);
        };
        for (auto& u : g.units) u.selected = false;
        timeFrames("no men");
        for (int k = 0; k < 20; k++) {
            Unit& u = g.spawnPlayerInfantry(0, 0);
            u.x = 56 + (k % 5) * 2.2f; u.y = 18 + (k / 5) * 2.2f; u.hasMove = false;
        }
        g.updateTroops(0);
        timeFrames("100 men");
        shot(a, win, batch, dir, "h7_hundred_men.png");
    }
    LOGF("== HE test: %d failures\n", fails);
    fclose(LOG);
    LOG = nullptr;
}
