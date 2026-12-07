#include "defs.h"
#include "lang.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

// ---------------------------------------------------------------- items
const ItemInfo ITEMS[I_COUNT] = {
    {"-",              Color(0, 0, 0),            0,  0,  0},
    {N_("Iron ore"),       Color(0.55f, 0.32f, 0.25f), 1, 30,  0},
    {N_("Coal"),           Color(0.12f, 0.12f, 0.13f), 1, 30,  0},
    {N_("Timber"),         Color(0.62f, 0.45f, 0.24f), 1, 30,  0},
    {N_("Rubber"),         Color(0.20f, 0.20f, 0.30f), 3, 20,  1},
    {N_("Steel ingot"),    Color(0.70f, 0.72f, 0.76f), 0,  0,  2},
    {N_("Steel plate"),    Color(0.52f, 0.62f, 0.72f), 0,  0,  3},
    {N_("Bent hull section"), Color(0.38f, 0.48f, 0.60f), 0, 0, 6},
    {N_("Turret casting"), Color(0.86f, 0.52f, 0.22f), 0,  0, 13},
    {N_("Track links"),    Color(0.30f, 0.30f, 0.30f), 0,  0,  1},
    {N_("Road wheel"),     Color(0.15f, 0.15f, 0.15f), 0,  0, 3},
    {N_("Mechanical parts"), Color(0.90f, 0.80f, 0.30f), 0, 0, 3},
    {N_("Engine"),         Color(0.80f, 0.25f, 0.20f), 60, 2, 15},
    {N_("Rifle barrel"),   Color(0.55f, 0.55f, 0.60f), 0,  0,  3},
    {N_("Rifle stock"),    Color(0.75f, 0.55f, 0.30f), 0,  0,  0},
    {N_("Rifle"),          Color(0.45f, 0.30f, 0.15f), 0,  0, 4},
    {N_("Machine gun"),    Color(0.25f, 0.25f, 0.22f), 0,  0, 9},
    {N_("AT rifle"),       Color(0.35f, 0.40f, 0.25f), 0,  0, 12},
    {N_("Gun I"),          Color(0.60f, 0.85f, 0.60f), 70, 2, 12},
    {N_("Gun II"),         Color(0.40f, 0.80f, 0.50f), 110, 2, 15},
    {N_("Gun III"),        Color(0.30f, 0.70f, 0.80f), 150, 2, 21},
    {N_("Gun IV"),         Color(0.40f, 0.50f, 0.95f), 220, 2, 27},
    {N_("Gun V"),          Color(0.75f, 0.40f, 0.95f), 320, 2, 40},
};

// (translated: the name in the player's language)
const char* itemName(int it, Faction f) {
    if (it == I_RIFLE) return f == F_GERMANY ? tr("Kar98k carbine") : tr("Mosin M38 carbine");
    if (it == I_MG) return f == F_GERMANY ? "MG 34" : tr("DP-27 MG");
    if (it == I_ATRIFLE) return f == F_GERMANY ? tr("PzB 39 AT rifle") : tr("PTRD-41 AT rifle");
    if (it >= I_GUN1 && it <= I_GUN5) return gunShort(it - I_GUN1 + 1, f);
    return tr(ITEMS[it].name);
}

const char* currencyName(Faction f) { return f == F_GERMANY ? "RM" : "Rbl"; }
const char* factionName(Faction f) { return f == F_GERMANY ? tr("Germany") : tr("Soviet Union"); }

// ---------------------------------------------------------------- buildings
const BuildingDef BDEFS[B_COUNT] = {
    {"-", 1, 1, 0, 0, 0, Color(), 1, ""},
    {N_("Headquarters & Armory"), 3, 3, 0, 0, 1.6f, Color(0.55f, 0.50f, 0.42f), 2500,
     N_("Your HQ. Belts leading in deliver goods into the armory stock (rifles, MGs... anything). Lose it and you lose the war.")},
    {N_("Conveyor belt"), 1, 1, 2, 0, 0.05f, Color(0.25f, 0.25f, 0.27f), 40,
     N_("Moves items. Drag to lay a line. Belts pointing into a machine feed it; belts leading away take its output.")},
    {N_("Inserter arm"), 1, 1, 15, 0, 0.5f, Color(0.85f, 0.70f, 0.20f), 40,
     N_("Grabs an item from behind it and drops it in front - only items the target can use. Pulls from belts or machine outputs.")},
    {N_("Unloading platform"), 2, 2, 60, 0, 0.3f, Color(0.50f, 0.50f, 0.52f), 300,
     N_("Must touch the railway. Pick which cargo it takes from arriving trains, then belts carry it away.")},
    {N_("Blast furnace"), 2, 2, 300, 4, 1.8f, Color(0.45f, 0.28f, 0.22f), 400,
     N_("Smelts iron ore with coal into steel ingots.")},
    {N_("Rolling mill"), 2, 2, 250, 3, 1.0f, Color(0.35f, 0.42f, 0.50f), 350,
     N_("Rolls steel ingots into steel plate.")},
    {N_("Bending press"), 2, 2, 300, 3, 1.2f, Color(0.30f, 0.38f, 0.55f), 350,
     N_("Bends plates into hull sections for chassis.")},
    {N_("Foundry"), 3, 3, 500, 6, 1.4f, Color(0.55f, 0.35f, 0.18f), 500,
     N_("Casts turrets and track links from steel.")},
    {N_("Machine shop"), 2, 2, 200, 3, 1.0f, Color(0.45f, 0.45f, 0.35f), 300,
     N_("Lathes: mechanical parts and rifle barrels.")},
    {N_("Woodshop"), 2, 2, 100, 2, 0.9f, Color(0.55f, 0.42f, 0.25f), 250,
     N_("Cuts timber into rifle stocks.")},
    {N_("Small arms workshop"), 2, 2, 200, 3, 1.0f, Color(0.38f, 0.42f, 0.30f), 300,
     N_("Assembles carbines, machine guns and AT rifles.")},
    {N_("Wheel shop"), 2, 2, 200, 2, 0.9f, Color(0.25f, 0.25f, 0.28f), 300,
     N_("Steel + rubber into road wheels.")},
    {N_("Engine works"), 3, 3, 600, 6, 1.5f, Color(0.50f, 0.22f, 0.20f), 500,
     N_("Builds engines from mechanical parts and steel.")},
    {N_("Gun works"), 3, 3, 550, 6, 1.5f, Color(0.30f, 0.45f, 0.30f), 500,
     N_("Bores and rifles gun barrels. Bigger calibres unlock as you survive attacks.")},
    {N_("Assembly hall"), 4, 4, 750, 10, 2.0f, Color(0.42f, 0.44f, 0.40f), 800,
     N_("Assembles one of your designs from parts. Finished vehicles roll out to the front.")},
    {N_("Trench"), 1, 1, 25, 0, 0.0f, Color(0.35f, 0.28f, 0.18f), 999,
     N_("Front line only. Infantry and AT guns inside take far fewer hits.")},
};

// ---------------------------------------------------------------- recipes
const std::vector<Recipe> RECIPES = {
    {B_FURNACE, N_("Steel ingot"), {{I_ORE, 1}, {I_COAL, 1}}, I_STEEL, 1, 2.5f, 0},
    {B_ROLLING, N_("Steel plate"), {{I_STEEL, 1}}, I_PLATE, 1, 2.0f, 0},
    {B_PRESS, N_("Bent hull section"), {{I_PLATE, 2}}, I_HULL, 1, 3.0f, 0},
    {B_FOUNDRY, N_("Turret casting"), {{I_STEEL, 4}, {I_COAL, 1}}, I_CASTING, 1, 8.0f, 0},
    {B_FOUNDRY, N_("Track links"), {{I_STEEL, 1}}, I_TRACK, 2, 3.0f, 0},
    {B_MACHINESHOP, N_("Mechanical parts"), {{I_STEEL, 1}}, I_MECH, 1, 2.0f, 0},
    {B_MACHINESHOP, N_("Rifle barrel"), {{I_STEEL, 1}}, I_RBARREL, 1, 2.5f, 0},
    {B_WOODSHOP, N_("Rifle stock"), {{I_WOOD, 1}}, I_STOCK, 2, 2.0f, 0},
    {B_SMALLARMS, N_("Carbine"), {{I_RBARREL, 1}, {I_STOCK, 1}}, I_RIFLE, 1, 3.0f, 0},
    {B_SMALLARMS, N_("Machine gun"), {{I_RBARREL, 2}, {I_MECH, 1}, {I_STOCK, 1}}, I_MG, 1, 6.0f, 0},
    {B_SMALLARMS, N_("AT rifle"), {{I_RBARREL, 3}, {I_STOCK, 1}}, I_ATRIFLE, 1, 6.0f, 0},
    {B_WHEELSHOP, N_("Road wheels"), {{I_STEEL, 1}, {I_RUBBER, 1}}, I_WHEEL, 2, 3.0f, 0},
    {B_ENGINEWORKS, N_("Engine"), {{I_MECH, 3}, {I_STEEL, 2}}, I_ENGINE, 1, 10.0f, 0},
    {B_GUNWORKS, N_("Gun I"), {{I_STEEL, 3}, {I_MECH, 1}}, I_GUN1, 1, 8.0f, 1},
    {B_GUNWORKS, N_("Gun II"), {{I_STEEL, 4}, {I_MECH, 1}}, I_GUN2, 1, 10.0f, 2},
    {B_GUNWORKS, N_("Gun III"), {{I_STEEL, 5}, {I_MECH, 2}}, I_GUN3, 1, 12.0f, 3},
    {B_GUNWORKS, N_("Gun IV"), {{I_STEEL, 7}, {I_MECH, 2}}, I_GUN4, 1, 15.0f, 4},
    {B_GUNWORKS, N_("Gun V"), {{I_STEEL, 10}, {I_MECH, 3}}, I_GUN5, 1, 20.0f, 5},
};

std::vector<int> recipesFor(int btype) {
    std::vector<int> r;
    for (int i = 0; i < (int)RECIPES.size(); i++)
        if (RECIPES[i].machine == btype) r.push_back(i);
    return r;
}

// ---------------------------------------------------------------- weapons
const Weapon WEAPONS[W_COUNT] = {
    //  name           pen  dmgH dmgS range reload acc   cal    shell     loss/tile
    {"-",              0,   0,   0,   0,    1,    0,     0,     SH_BALL,  0},
    {N_("Rifles"),         4,   1,   7,   7.0f, 1.3f, 0.55f, 7.9f,  SH_BALL,  0.03f},
    {N_("Machine gun"),    9,   2,   3,   8.0f, 0.4f, 0.42f, 7.9f,  SH_AP,    0.03f},
    {N_("AT rifle"),       40,  20,  3,   8.0f, 2.4f, 0.55f, 14.5f, SH_AP,    0.022f},
    {N_("Gun I"),          64,  30,  6,   9.0f, 2.2f, 0.70f, 40,    SH_APHE,  0.012f},
    {N_("Gun II"),         100, 42,  8,   10.0f, 2.6f, 0.70f, 54,   SH_APCBC, 0.010f},
    {N_("Gun III"),        75,  55,  22,  9.0f, 3.0f, 0.70f, 75,    SH_HEAT,  0.0f},
    {N_("Gun IV"),         125, 66,  16,  12.0f, 3.3f, 0.75f, 75,   SH_APCBC, 0.008f},
    {N_("Gun V"),          165, 95,  22,  13.0f, 4.2f, 0.75f, 87,   SH_APCBC, 0.007f},
};

const ShellInfo SHELLS[5] = {
    // name    normalise  rico start / full   after-pen damage
    {N_("ball"), 0,         25, 55,              0.6f},
    {"AP",     5,         45, 70,              1.0f},
    {"APHE",   4,         48, 72,              1.25f},
    {"APCBC",  4,         52, 76,              1.1f},
    {"HEAT",   0,         80, 86,              0.95f},
};

static float deg2rad(float d) { return d * PI_F / 180.0f; }

float losThickness(Plate p) { return p.t / std::max(0.08f, std::cos(deg2rad(std::min(p.a, 85.0f)))); }

ImpactResult resolveImpact(const Weapon& w, Plate p, float horizDeg, float distTiles, float rand01, float randPen) {
    ImpactResult r;
    const ShellInfo& sh = SHELLS[std::clamp(w.shell, 0, 4)];
    r.penNow = w.pen * std::max(0.3f, 1.0f - w.penLoss * distTiles) * randPen;
    if (p.t <= 0.01f) { r.pen = true; return r; }
    // compound angle of a level shot against a plate sloped `a` from vertical, struck `horiz` off its normal
    float c = std::cos(deg2rad(std::min(p.a, 89.0f))) * std::cos(deg2rad(std::min(std::fabs(horizDeg), 89.0f)));
    float E = std::acos(std::clamp(c, 0.0f, 1.0f)) * 180.0f / PI_F;
    r.angle = E;
    // overmatch: a shell far wider than the plate ignores the slope (full at 3x the thickness)
    r.overmatch = std::clamp(w.caliber / p.t - 2.0f, 0.0f, 1.0f);
    float En = std::max(0.0f, E - sh.normalize);
    float eff = p.t / std::max(0.08f, std::cos(deg2rad(std::min(En, 85.0f))));
    r.effective = eff + (p.t - eff) * r.overmatch;
    float pr = std::clamp((E - sh.ricoStart) / std::max(1.0f, sh.ricoFull - sh.ricoStart), 0.0f, 1.0f) * (1.0f - r.overmatch);
    r.ricochet = rand01 < pr;
    r.pen = !r.ricochet && r.penNow >= r.effective;
    return r;
}

// gun names in the player's language; plain model names ("5 cm PaK 38") stay as they are, so only tiers 0 and 3
// (which carry a description) go through tr()
const char* gunName(int tier, Faction f) {
    static const char* de[] = {N_("MG 34 (machine gun only)"), "3.7 cm PaK 36 / KwK 36", "5 cm PaK 38 / KwK 39",
                               N_("7.5 cm KwK 37 L/24 (short, HE)"), "7.5 cm PaK 40 / KwK 40 L/43", "8.8 cm PaK 43 / KwK 36"};
    static const char* su[] = {N_("DT machine gun only"), "45 mm 53-K / 20-K", "57 mm ZiS-2",
                               N_("76 mm KT-28 (short, HE)"), "76 mm ZiS-3 / F-34", "85 mm D-5 / ZiS-S-53"};
    if (tier < 0) tier = 0;
    if (tier > 5) tier = 5;
    const char* s = f == F_GERMANY ? de[tier] : su[tier];
    return tier == 0 || tier == 3 ? tr(s) : s;
}
const char* gunDesignName(int tier, Faction f) {
    static const char* de[] = {N_("MG carriage"), "3.7 cm PaK 36", "5 cm PaK 38", N_("7.5 cm leIG (short)"), "7.5 cm PaK 40", "8.8 cm PaK 43"};
    static const char* su[] = {N_("MG carriage"), "45 mm 53-K", "57 mm ZiS-2", N_("76 mm regimental gun"), "76 mm ZiS-3", "85 mm D-44"};
    if (tier < 0) tier = 0;
    if (tier > 5) tier = 5;
    const char* s = f == F_GERMANY ? de[tier] : su[tier];
    return tier == 0 || tier == 3 ? tr(s) : s;
}
const char* gunShort(int tier, Faction f) {
    static const char* de[] = {N_("MG"), N_("3.7cm barrel"), N_("5cm barrel"), N_("7.5cm L/24 barrel"), N_("7.5cm L/43 barrel"), N_("8.8cm barrel")};
    static const char* su[] = {N_("MG"), N_("45mm barrel"), N_("57mm barrel"), N_("76mm short barrel"), N_("76mm long barrel"), N_("85mm barrel")};
    if (tier < 0) tier = 0;
    if (tier > 5) tier = 5;
    return tr(f == F_GERMANY ? de[tier] : su[tier]);
}

// ---------------------------------------------------------------- enemies
const EnemyDef ENEMIES[E_COUNT] = {
    // cost minW veh men hp   spd    w1         w2      ch  tur size
    {1.0f, 1, false, 5, 50,  0.55f, W_RIFLE,  W_NONE, 0, false, 0.8f},
    {1.5f, 2, false, 3, 30,  0.50f, W_MG,     W_NONE, 0, false, 0.7f},
    {2.0f, 5, false, 2, 20,  0.50f, W_ATRIFLE, W_RIFLE, 0, false, 0.6f},
    {3.0f, 3, true,  0, 120, 1.10f, W_MG,     W_NONE, 0, true, 0.9f},
    {5.0f, 4, true,  0, 170, 0.95f, W_GUN1,   W_MG,   0, true, 1.0f},
    {8.0f, 6, true,  0, 260, 0.85f, W_GUN2,   W_MG,   1, true, 1.15f},
    {11.f, 8, true,  0, 300, 0.80f, W_GUN4,   W_MG,   1, true, 1.15f},
    {16.f, 10, true, 0, 460, 0.55f, W_GUN5,   W_MG,   2, true, 1.3f},
};

// in the player's language (the tanks are model names and stay as they are)
const char* enemyName(int e, Faction ef) {
    static const char* de[] = {N_("Grenadier squad"), N_("MG 34 team"), N_("PzB 39 AT team"), N_("Sd.Kfz. 222 armoured car"),
                               "Panzer II", "Panzer III", "Panzer IV H", "Tiger I"};
    static const char* su[] = {N_("Rifle squad"), N_("DP-27 MG team"), N_("PTRD AT team"), N_("BA-64 armoured car"),
                               "T-26", "T-34/76", "T-34/85", "KV-85"};
    e = std::clamp(e, 0, E_COUNT - 1);
    const char* s = ef == F_GERMANY ? de[e] : su[e];
    return e <= E_ARMCAR ? tr(s) : s;
}

// armour of the real vehicles: {thickness mm, slope from vertical deg}
const ArmorSet& enemyArmor(int e, Faction ef) {
    static ArmorSet de[E_COUNT], su[E_COUNT];
    static bool init = false;
    if (!init) {
        init = true;
        // upper front, side, rear; lower front, side, rear; turret front, side, rear
        auto set = [](ArmorSet& a, Plate hf, Plate hs, Plate hr, Plate hfl, Plate hsl, Plate hrl, Plate tf, Plate ts, Plate trr) {
            a.hf = hf; a.hs = hs; a.hr = hr; a.hfl = hfl; a.hsl = hsl; a.hrl = hrl; a.tf = tf; a.ts = ts; a.tr = trr; a.turret = true;
        };
        set(de[E_ARMCAR], {14.5f, 35}, {8, 35}, {5, 30}, {14.5f, 30}, {8, 0}, {5, 30}, {8, 30}, {8, 30}, {8, 30});     // Sd.Kfz. 222
        set(de[E_LIGHT], {30, 15}, {15, 0}, {15, 10}, {30, 40}, {15, 0}, {15, 30}, {30, 10}, {15, 22}, {15, 10});      // Panzer II
        set(de[E_MED1], {50, 9}, {30, 0}, {50, 10}, {50, 21}, {30, 0}, {50, 10}, {50, 15}, {30, 25}, {30, 15});        // Panzer III J
        set(de[E_MED2], {80, 10}, {35, 0}, {20, 10}, {80, 12}, {30, 0}, {20, 10}, {50, 10}, {30, 26}, {30, 10});       // Panzer IV H (+ skirts)
        set(de[E_HEAVY], {100, 10}, {80, 0}, {80, 8}, {100, 24}, {60, 0}, {80, 8}, {120, 0}, {80, 0}, {80, 0});        // Tiger I
        set(su[E_ARMCAR], {15, 50}, {9, 35}, {6, 30}, {15, 30}, {9, 0}, {6, 30}, {10, 30}, {10, 30}, {10, 30});        // BA-64
        set(su[E_LIGHT], {15, 25}, {15, 0}, {15, 0}, {15, 30}, {15, 0}, {15, 30}, {15, 20}, {15, 20}, {15, 20});       // T-26
        set(su[E_MED1], {45, 60}, {45, 40}, {40, 47}, {45, 53}, {45, 0}, {40, 45}, {52, 25}, {52, 30}, {52, 30});      // T-34/76
        set(su[E_MED2], {45, 60}, {45, 40}, {40, 47}, {45, 53}, {45, 0}, {40, 45}, {90, 15}, {75, 20}, {52, 10});      // T-34/85
        set(su[E_HEAVY], {75, 30}, {75, 0}, {60, 10}, {75, 25}, {75, 0}, {60, 10}, {100, 15}, {100, 15}, {100, 15});   // KV-85
        // where shots land: projected areas from the model's proportions
        for (int f = 0; f < 2; f++)
            for (int i = E_ARMCAR; i < E_COUNT; i++) {
                ArmorSet& a = (f == 0 ? de : su)[i];
                Look L = enemyLook(i, (Faction)f);
                float len = L.len * M_PER_TILE, W = L.wid * M_PER_TILE;
                float upH = L.hullH * M_PER_TILE, lowH = std::max(0.3f, L.trackH * M_PER_TILE - BP_CLEAR);
                float tw = 1.7f * L.turretS, tl = 1.9f * L.turretS, th = 0.66f * L.turretS;
                float wr = std::max(0.6f, W - 2 * upH * std::tan(L.sideSlope * PI_F / 180));
                a.aF[0] = upH * (W + wr) * 0.5f; a.aF[1] = lowH * (W - 0.8f); a.aF[2] = tw * th;
                a.aS[0] = upH * len * 0.9f; a.aS[1] = lowH * len * 0.85f; a.aS[2] = tl * th;
                a.aR[0] = a.aF[0]; a.aR[1] = a.aF[1]; a.aR[2] = a.aF[2];
            }
    }
    return (ef == F_GERMANY ? de : su)[std::clamp(e, 0, E_COUNT - 1)];
}

Look enemyLook(int e, Faction ef) {
    Look L;
    L.faction = ef;
    bool de = ef == F_GERMANY;
    L.paint = de ? PT_GREY : PT_GREEN;
    L.frontDrive = de;
    L.gun = std::clamp(ENEMIES[e].w1 >= W_GUN1 ? ENEMIES[e].w1 - W_GUN1 + 1 : 0, 0, 5);
    switch (e) {
        case E_ARMCAR:
            L.kind = LK_ARMCAR;
            L.len = de ? 1.05f : 0.85f; L.wid = de ? 0.44f : 0.38f;
            L.turret = TS_OPEN; L.gun = 0; L.turretS = de ? 1.0f : 0.8f;
            break;
        case E_LIGHT:
            if (de) { L.len = 1.0f; L.wid = 0.5f; L.trackW = 0.11f; L.trackH = 0.17f; L.hullH = 0.13f; L.glacis = 15;
                      L.wheels = 5; L.wheelStyle = WS_TORSION; L.turret = TS_BOX; L.turretS = 0.7f; L.turretX = 0.03f; }
            else { L.len = 1.0f; L.wid = 0.5f; L.trackW = 0.1f; L.trackH = 0.17f; L.hullH = 0.14f; L.glacis = 25;
                   L.wheels = 8; L.wheelStyle = WS_BOGIE; L.turret = TS_ROUND_SMALL; L.turretS = 0.85f; L.turretX = 0.06f; L.cupola = false; }
            break;
        case E_MED1:
            if (de) { L.len = 1.22f; L.wid = 0.65f; L.trackW = 0.13f; L.trackH = 0.21f; L.hullH = 0.18f; L.glacis = 9;
                      L.wheels = 6; L.wheelStyle = WS_TORSION; L.turret = TS_BOX; L.turretS = 1.0f; }
            else { L.len = 1.3f; L.wid = 0.67f; L.trackW = 0.15f; L.trackH = 0.22f; L.hullH = 0.16f; L.glacis = 60; L.sideSlope = 40;
                   L.rearSlope = 47; L.superstructure = false; L.wheels = 5; L.wheelStyle = WS_CHRISTIE; L.returnRollers = false;
                   L.turret = TS_HEX_CAST; L.turretS = 0.95f; L.turretX = 0.14f; L.cupola = false; }
            break;
        case E_MED2:
            if (de) { L.len = 1.3f; L.wid = 0.64f; L.trackW = 0.13f; L.trackH = 0.21f; L.hullH = 0.18f; L.glacis = 10;
                      L.wheels = 8; L.wheelStyle = WS_BOGIE; L.turret = TS_BOX; L.turretX = 0.03f; L.muzzleBrake = true;
                      L.skirts = true; L.paint = PT_DUNKELGELB; }
            else { L.len = 1.3f; L.wid = 0.67f; L.trackW = 0.15f; L.trackH = 0.22f; L.hullH = 0.16f; L.glacis = 60; L.sideSlope = 40;
                   L.rearSlope = 47; L.superstructure = false; L.wheels = 5; L.wheelStyle = WS_CHRISTIE; L.returnRollers = false;
                   L.turret = TS_ROUND_CAST; L.turretS = 1.15f; L.turretX = 0.08f; }
            break;
        default: // heavy
            if (de) { L.len = 1.42f; L.wid = 0.82f; L.trackW = 0.17f; L.trackH = 0.26f; L.hullH = 0.2f; L.glacis = 10;
                      L.wheels = 8; L.wheelStyle = WS_INTERLEAVED; L.returnRollers = false; L.turret = TS_BIG_BOX; L.turretS = 1.25f;
                      L.muzzleBrake = true; L.paint = PT_DUNKELGELB; }
            else { L.len = 1.4f; L.wid = 0.76f; L.trackW = 0.16f; L.trackH = 0.25f; L.hullH = 0.2f; L.glacis = 30;
                   L.wheels = 6; L.wheelStyle = WS_TORSION; L.turret = TS_ROUND_CAST; L.turretS = 1.2f; L.turretX = 0.02f; }
            break;
    }
    return L;
}
