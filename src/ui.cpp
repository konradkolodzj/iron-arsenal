// Dear ImGui user interface.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

#include "app.h"
#include "imgui.h"

static ImU32 U32(Color c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, c.a)); }
static ImVec4 V4(Color c) { return ImVec4(c.r, c.g, c.b, c.a); }

void App::startGame(Faction f, unsigned seed) {
    g.init(f, seed);
    screen = SCR_GAME;
    cam.zoom = 0.85f;
    cam.centerOn(36, 26);
    speed = 1;
    tool = B_NONE;
    bulldoze = false;
    clearMode = false;
    selB = -1;
    designSel = 0;
    showIntel = true;
    showHelp = true;
}

// ------------------------------------------------------------------ main menu
void drawMenu(App& a) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ui(640), 0));
    ImGui::Begin("##menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PushFont(g_fontTitle);
    ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "IRON ARSENAL");
    ImGui::PopFont();
    ImGui::TextWrapped("Build the war factory. Design the weapons. Hold the line.");
    ImGui::Separator();
    ImGui::TextWrapped(
        "Trains bring ore, coal, timber and rubber. Belts carry them through furnaces, mills, presses and foundries. "
        "Turn steel into carbines for your riflemen, then into gun barrels, turrets, tracks and engines - and "
        "assemble the AT guns, half-tracks and tanks YOU designed.\n\n"
        "Intel tells you what the enemy will throw at you and when. Be ready.");
    ImGui::Spacing();
    ImGui::Text("Choose your side:");
    ImVec2 bs(ui(300), ui(70));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.35f, 0.38f, 0.40f, 1));
    if (ImGui::Button("GERMANY\nKar98k, PaK 40, Panzer grey", bs)) a.startGame(F_GERMANY);
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.15f, 0.12f, 1));
    if (ImGui::Button("SOVIET UNION\nMosin, ZiS-3, Christie hulls", bs)) a.startGame(F_USSR);
    ImGui::PopStyleColor();
    ImGui::Spacing();
    ImGui::TextDisabled("Survive 12 waves to break the offensive. Endless after that.");
    ImGui::End();
}

// ------------------------------------------------------------------ top bar
static void topBar(App& a) {
    Game& g = a.g;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, 0));
    ImGui::Begin("##top", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_AlwaysAutoResize);
    const char* cur = currencyName(g.faction);
    int net = g.incomePerMin() - g.upkeepPerMin();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.45f, 1), "%s %d", cur, g.money);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("State funding +%d/min\nWages & upkeep -%d/min\n(workers 2, soldiers 1 per man, trucks 2,\n AT guns 5, vehicles 8)\nAt zero funds unpaid workers slow to half speed.", g.incomePerMin(),
                          g.upkeepPerMin());
    ImGui::SameLine();
    ImGui::TextColored(net >= 0 ? ImVec4(0.5f, 1, 0.5f, 1) : ImVec4(1, 0.5f, 0.4f, 1), "(%+d/min)", net);
    ImGui::SameLine(0, ui(24));
    float eff = g.workEff();
    int need = g.workersNeeded();
    ImGui::TextColored(eff < 0.999f ? ImVec4(1, 0.6f, 0.3f, 1) : ImVec4(0.85f, 0.9f, 1, 1), "Workers %d/%d  (%d%% output)", g.workers, need,
                       (int)(eff * 100 + 0.5f));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Machines need workers. Too few workers = every machine slows down.\nHire more in the Labour window.");
    ImGui::SameLine(0, ui(24));
    ImGui::Text("Soldiers %d   Trucks %d/%d", g.menCount(), g.trucks - g.trucksUsed, g.trucks);
    ImGui::SameLine(0, ui(24));
    if (g.wave.active()) {
        ImGui::TextColored(ImVec4(1, 0.35f, 0.3f, 1), "UNDER ATTACK - %d enemies", g.enemiesLeft());
        ImGui::SameLine(0, ui(16));
    }
    {
        bool urgent = g.wave.timer < 60;
        ImGui::TextColored(urgent ? ImVec4(1, 0.4f, 0.3f, 1) : ImVec4(1, 0.8f, 0.5f, 1), "Wave %d attacks in %s", g.wave.number,
                           fmtTime(g.wave.timer).c_str());
    }
    ImGui::SameLine(0, ui(24));
    auto spd = [&](const char* l, int s) {
        bool on = a.speed == s;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.5f, 0.15f, 1));
        if (ImGui::SmallButton(l)) a.speed = s;
        if (on) ImGui::PopStyleColor();
        ImGui::SameLine();
    };
    spd("||", 0); spd("1x", 1); spd("2x", 2); spd("4x", 4);
    ImGui::SameLine(0, ui(24));
    auto tog = [&](const char* l, bool& v) {
        if (v) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.45f, 0.65f, 1));
        if (ImGui::SmallButton(l)) v = !v;
        if (v) ImGui::PopStyleColor();
        ImGui::SameLine();
    };
    tog("Intel", a.showIntel);
    tog("Trains", a.showLogistics);
    tog("Labour", a.showLabour);
    tog("Armory", a.showArmory);
    tog("Design Bureau", a.showDesign);
    tog("Help", a.showHelp);
    tog("Options", a.showOptions);
    ImGui::NewLine();
    ImGui::End();
}

// ------------------------------------------------------------------ options
void loadOptions(App& a) {
    FILE* f = fopen("iron_arsenal.cfg", "r");
    if (!f) return;
    char key[64];
    int v;
    while (fscanf(f, " %63[^=]=%d", key, &v) == 2) {
        if (!strcmp(key, "shadows")) a.shadows = std::clamp(v, 0, 2);
        else if (!strcmp(key, "scenery")) a.scenery = v != 0;
    }
    fclose(f);
}

void saveOptions(const App& a) {
    FILE* f = fopen("iron_arsenal.cfg", "w");
    if (!f) return;
    fprintf(f, "shadows=%d\nscenery=%d\n", a.shadows, a.scenery ? 1 : 0);
    fclose(f);
}

static void optionsWindow(App& a) {
    ImGui::SetNextWindowPos(ImVec2(ui(620), ui(40)), uiCond("options"));
    ImGui::SetNextWindowSize(ImVec2(ui(360), 0), uiCond("options"));
    if (!ImGui::Begin("Options", &a.showOptions, ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return; }
    ImGui::TextColored(ImVec4(1, 0.85f, 0.5f, 1), "Graphics");
    const char* sh[] = {"Off", "Soft blobs (fastest)", "Real-time from the sun"};
    bool ch = false;
    ImGui::SetNextItemWidth(ui(200));
    ch |= ImGui::Combo("Shadows", &a.shadows, sh, 3);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Real-time: every building, tree, vehicle and soldier casts its true shadow.\nDraws the scene twice; pick blobs on a slow computer.");
    ch |= ImGui::Checkbox("Countryside scenery (farms, woods)", &a.scenery);
    if (ch) saveOptions(a);
    ImGui::TextDisabled("Saved in iron_arsenal.cfg");
    ImGui::End();
}

// ------------------------------------------------------------------ build palette
static void buildPalette(App& a) {
    Game& g = a.g;
    ImGui::SetNextWindowPos(ImVec2(ui(6), ui(44)), uiCond("build"));
    ImGui::SetNextWindowSize(ImVec2(ui(255), 0), uiCond("build"));
    // never taller than the screen: it scrolls instead
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(1e6f, ImGui::GetIO().DisplaySize.y - ui(52)));
    ImGui::Begin("Build", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    auto btn = [&](BType t) {
        const BuildingDef& d = BDEFS[t];
        char label[96];
        snprintf(label, sizeof label, "%s  (%d)", d.name, d.cost);
        bool on = a.tool == t;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.5f, 0.15f, 1));
        bool afford = g.money >= d.cost;
        if (!afford) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.6f, 0.45f, 0.45f, 1));
        if (ImGui::Button(label, ImVec2(ui(235), 0))) {
            a.tool = on ? B_NONE : t;
            a.bulldoze = false;
            a.clearMode = false;
            a.rallyMode = false;
        }
        if (!afford) ImGui::PopStyleColor();
        if (on) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ui(320));
            ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "%s", d.name);
            ImGui::Text("Size %dx%d   Cost %d   Workers %d", d.w, d.h, d.cost, d.workers);
            ImGui::TextWrapped("%s", d.desc);
            auto rs = recipesFor(t);
            for (int r : rs) {
                const Recipe& R = RECIPES[r];
                std::string s = "  ";
                for (size_t i = 0; i < R.in.size(); i++) {
                    if (i) s += " + ";
                    s += std::to_string(R.in[i].second) + " " + itemName(R.in[i].first, g.faction);
                }
                s += "  ->  " + std::to_string(R.outN) + " " + itemName(R.out, g.faction);
                ImGui::TextDisabled("%s", s.c_str());
            }
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    };
    ImGui::SeparatorText("Logistics");
    btn(B_BELT); btn(B_INSERTER); btn(B_PLATFORM);
    ImGui::SeparatorText("Metalworks");
    btn(B_FURNACE); btn(B_ROLLING); btn(B_PRESS); btn(B_FOUNDRY);
    ImGui::SeparatorText("Workshops");
    btn(B_MACHINESHOP); btn(B_WOODSHOP); btn(B_SMALLARMS); btn(B_WHEELSHOP); btn(B_ENGINEWORKS); btn(B_GUNWORKS);
    ImGui::SeparatorText("Assembly");
    btn(B_ASSEMBLY);
    ImGui::SeparatorText("Front line");
    btn(B_TRENCH);
    ImGui::SeparatorText("Tools");
    if (ImGui::Button(a.bulldoze ? "Bulldoze [ON]" : "Bulldoze (X)", ImVec2(ui(235), 0))) {
        a.bulldoze = !a.bulldoze;
        a.tool = B_NONE;
        a.rallyMode = false;
        a.clearMode = false;
    }
    if (ImGui::Button(a.clearMode ? "Clear belts [ON]" : "Clear belts (C)", ImVec2(ui(235), 0))) {
        a.clearMode = !a.clearMode;
        a.tool = B_NONE;
        a.rallyMode = false;
        a.bulldoze = false;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Click or drag over belts to empty them; Shift+click empties the whole connected line.\n"
                          "The items go back to the HQ warehouse.");
    if (ImGui::Button("Empty ALL belts", ImVec2(ui(235), 0))) {
        int n = g.clearAllBelts();
        g.notify("Emptied all belts: " + std::to_string(n) + " items back to the HQ.");
    }
    if (ImGui::Button(a.rallyMode ? "Click map for rally point" : "Set rally point (T)", ImVec2(ui(235), 0))) {
        a.rallyMode = !a.rallyMode;
        a.tool = B_NONE;
        a.bulldoze = false;
        a.clearMode = false;
    }
    if (a.tool == B_BELT || a.tool == B_INSERTER) ImGui::TextDisabled("R: rotate   drag to lay belts");
    else if (a.tool != B_NONE) ImGui::TextDisabled("R: rotate   RMB/Esc: cancel");
    ImGui::End();
}

// ------------------------------------------------------------------ inspector
static void itemRow(Game& g, int it, int have, int need = -1) {
    Color c = ITEMS[it].col;
    ImGui::ColorButton("##c", V4(c), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder, ImVec2(ui(10), ui(10)));
    ImGui::SameLine();
    if (need >= 0) {
        ImVec4 tc = have >= need ? ImVec4(0.6f, 1, 0.6f, 1) : ImVec4(1, 0.75f, 0.5f, 1);
        ImGui::TextColored(tc, "%s  %d / %d", itemName(it, g.faction), have, need);
    } else ImGui::Text("%s  %d", itemName(it, g.faction), have);
}

static void inspector(App& a) {
    Game& g = a.g;
    ImGuiIO& io = ImGui::GetIO();
    int selUnits = 0;
    for (auto& u : g.units) if (u.selected) selUnits++;
    bool haveB = a.selB >= 0 && a.selB < (int)g.buildings.size() && g.buildings[a.selB].alive;
    if (!haveB) a.selB = -1;
    if (!haveB && selUnits == 0) return;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - ui(340), io.DisplaySize.y - ui(20)), ImGuiCond_Always, ImVec2(0, 1));
    ImGui::SetNextWindowSize(ImVec2(ui(330), 0));
    ImGui::Begin("Inspector", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
    if (haveB) {
        Building& b = g.buildings[a.selB];
        const BuildingDef& d = BDEFS[b.type];
        ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "%s", d.name);
        ImGui::Text("Integrity %d / %d", (int)b.hp, (int)d.hp);
        if (b.type == B_HQ) {
            ImGui::TextWrapped("Armory stock - open the Armory window to recruit and sell.");
            int shown = 0;
            for (int i = 1; i < I_COUNT; i++)
                if (g.stock[i] > 0) { itemRow(g, i, g.stock[i]); shown++; }
            if (!shown) ImGui::TextDisabled("(empty)");
        } else if (b.type == B_PLATFORM) {
            ImGui::Text("Takes cargo:");
            if (ImGui::BeginCombo("##filter", itemName(b.filter, g.faction))) {
                for (int i = 1; i < I_COUNT; i++) {
                    if (ITEMS[i].importPrice <= 0) continue;
                    if (ImGui::Selectable(itemName(i, g.faction), b.filter == i)) {
                        b.filter = (Item)i;
                    }
                }
                ImGui::EndCombo();
            }
            int other = 0;
            for (int i = 1; i < I_COUNT; i++) if (i != b.filter) other += b.out[i];
            itemRow(g, b.filter, b.out[b.filter], PLATFORM_CAP);
            if (other) ImGui::TextDisabled("+%d leftover of other cargo (being unloaded)", other);
            ImGui::TextWrapped("Lay belts leading AWAY from the platform to carry cargo off.");
        } else if (b.type == B_BELT || b.type == B_INSERTER) {
            const char* dn[4] = {"south-east", "south-west", "north-west", "north-east"};
            ImGui::Text("Direction: %s", dn[b.dir]);
            if (ImGui::Button("Rotate (R)")) b.dir = (b.dir + 1) % 4;
            if (b.type == B_BELT) {
                for (int l = 0; l < 2; l++) {
                    ItemCounts c{};
                    for (auto& it : b.lane[l]) c[it.item]++;
                    std::string s;
                    for (int i = 1; i < I_COUNT; i++)
                        if (c[i]) s += (s.empty() ? "" : ", ") + std::to_string(c[i]) + " " + itemName(i, g.faction);
                    ImGui::TextWrapped("%s lane: %s", l == 0 ? "Left" : "Right", s.empty() ? "empty" : s.c_str());
                }
                if (ImGui::Button("Empty belt")) {
                    int n = g.clearBelt(a.selB);
                    g.notify(std::to_string(n) + " items back to the HQ.");
                }
                ImGui::SameLine();
                if (ImGui::Button("Empty whole line")) {
                    int n = g.clearBeltLine(a.selB);
                    g.notify("Line emptied: " + std::to_string(n) + " items back to the HQ.");
                }
                ImGui::TextDisabled("A belt joining from the side fills the near lane.");
            } else ImGui::Text("Holding: %s", b.held == I_NONE ? "-" : itemName(b.held, g.faction));
        } else if (b.type == B_ASSEMBLY) {
            const char* cur = (b.design >= 0 && b.design < (int)g.designs.size()) ? g.designs[b.design].name.c_str() : "(none)";
            ImGui::Text("Producing:");
            if (ImGui::BeginCombo("##design", cur)) {
                for (int i = 0; i < (int)g.designs.size(); i++) {
                    DesignStats s = computeStats(g.designs[i], g.tech, g.faction);
                    std::string l = g.designs[i].name + " [" + kindName(g.designs[i].kind) + "]" + (s.errors.empty() ? "" : "  (not buildable)");
                    if (ImGui::Selectable(l.c_str(), b.design == i)) {
                        if (b.design != i) { b.prodEff = 0.6f; b.working = false; b.progress = 0; }
                        b.design = i;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::Text("Status: %s", b.status.c_str());
            ImGui::Text("Line efficiency %d%%", (int)(b.prodEff * 100));
            if (b.working) ImGui::ProgressBar(b.progress, ImVec2(-1, 0));
            else if (b.designValid) {
                ImGui::Text("Parts (labour cost %d %s):", b.moneyCost, currencyName(g.faction));
                for (int i = 1; i < I_COUNT; i++)
                    if (b.need[i] > 0) itemRow(g, i, b.in[i], b.need[i]);
            }
            if (b.design >= 0 && b.design < (int)g.designs.size()) {
                DesignStats s = computeStats(g.designs[b.design], g.tech, g.faction);
                for (auto& e : s.errors) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "%s", e.c_str());
            }
            ImGui::TextDisabled("Feed parts with belts/inserters.\nVehicles exit on the south-east side.");
        } else if (isMachine(b.type)) {
            auto rs = recipesFor(b.type);
            const char* cur = b.recipe >= 0 ? itemName(RECIPES[b.recipe].out, g.faction) : "(none)";
            ImGui::Text("Recipe:");
            if (ImGui::BeginCombo("##recipe", cur)) {
                for (int r : rs) {
                    const Recipe& R = RECIPES[r];
                    bool locked = R.gunTier > g.tech.gunTier;
                    std::string l = itemName(R.out, g.faction);
                    if (locked) l += " (locked)";
                    if (ImGui::Selectable(l.c_str(), b.recipe == r, locked ? ImGuiSelectableFlags_Disabled : 0)) {
                        if (b.recipe != r) {
                            b.recipe = r;
                            b.limit = defaultLimit(R.out);
                            b.working = false;
                            b.progress = 0;
                            b.prodEff = 0.6f;
                            b.in.fill(0);
                        }
                    }
                }
                ImGui::EndCombo();
            }
            if (b.recipe >= 0) {
                const Recipe& R = RECIPES[b.recipe];
                ImGui::Text("Status: %s", b.status.c_str());
                ImGui::Text("Line efficiency %d%%   Workforce %d%%", (int)(b.prodEff * 100), (int)(g.workEff() * 100));
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Lines get better with practice: +2%% per item made, up to 100%%.\nChanging the recipe resets it to 60%%.");
                ImGui::ProgressBar(b.working ? b.progress : 0.0f, ImVec2(-1, 0));
                ImGui::Text("Inputs:");
                for (auto& p : R.in) itemRow(g, p.first, b.in[p.first], p.second);
                ImGui::Text("Output:");
                itemRow(g, R.out, b.out[R.out]);
                ImGui::SetNextItemWidth(ui(140));
                ImGui::SliderInt("HQ stock limit", &b.limit, 0, 200, b.limit == 0 ? "no limit" : "%d");
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Pause this machine while the HQ warehouse holds at least this many %s.\n"
                                      "Stops lines that end in the HQ from overproducing and eating raw materials.\n"
                                      "HQ currently holds %d.", itemName(R.out, g.faction), g.stock[R.out]);
                float perMin = 60.0f / R.time * R.outN * b.prodEff * g.workEff();
                ImGui::TextDisabled("~%.1f per minute at current efficiency", perMin);
            }
        }
        if (b.type != B_HQ) {
            ImGui::Separator();
            if (ImGui::Button("Demolish (50% refund)")) {
                g.demolish(a.selB, true);
                a.selB = -1;
            }
        }
    }
    if (selUnits > 0) {
        if (haveB) ImGui::Separator();
        ImGui::TextColored(ImVec4(0.6f, 1, 0.6f, 1), "%d unit(s) selected", selUnits);
        std::map<std::string, int> counts;
        for (auto& u : g.units) if (u.selected) counts[u.name]++;
        for (auto& kv : counts) ImGui::BulletText("%dx %s", kv.second, kv.first.c_str());
        {   // infantry orders: dig in, take cover
            int infSel = 0;
            for (auto& u : g.units) if (u.selected && u.team == 0 && u.kind == UK_INF) infSel++;
            if (infSel > 0) {
                if (ImGui::Button("Dig foxholes (G)")) orderDigSelected(a);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Each man digs a foxhole where he stands (about 20 s).\nDug-in men are hard to hit and hard to spot. Moving off leaves the holes for later.");
                ImGui::SameLine();
                if (ImGui::Button("Take cover (V)")) orderCoverSelected(a);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("The men run to the nearest rocks, walls, hedges, trees, craters, wrecks or foxholes\nand get down behind them, facing the enemy. With nothing nearby they go prone.\nOr right-click next to cover to send them into it.");
            }
        }
        {   // split one rifle squad in two, or merge selected rifle squads
            std::vector<int> rifles;
            for (int i = 0; i < (int)g.units.size(); i++) {
                const Unit& u = g.units[i];
                if (u.selected && u.alive && u.team == 0 && u.kind == UK_INF && u.w1 == W_RIFLE) rifles.push_back(i);
            }
            if (rifles.size() == 1 && g.units[rifles[0]].men >= 2) {
                if (ImGui::Button("Split squad")) {
                    if (g.splitSquad(rifles[0])) g.notify("Squad split: the new half moves out to the flank.", Color(0.7f, 0.9f, 0.7f));
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Half the men form a second squad beside this one.");
            }
            if (rifles.size() >= 2) {
                if (ImGui::Button("Merge squads")) {
                    if (g.mergeSquads(rifles)) g.notify("Squads merged.", Color(0.7f, 0.9f, 0.7f));
                    else g.notify("Can't merge: a squad has at most 10 men.", Color(1, 0.6f, 0.4f));
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("The selected rifle squads become one (up to 10 men).");
            }
        }
        if (selUnits == 1) {
            for (auto& u : g.units) {
                if (!u.selected) continue;
                ImGui::Text("HP %d/%d", (int)u.hp, (int)u.maxHp);
                if (u.kind == UK_INF) {
                    ImGui::Text("Men %d/%d", u.men, u.maxMen);
                    int inCover = 0;
                    for (auto& m : u.troops) if (m.cover && std::hypot(m.x - m.fx, m.y - m.fy) < 0.25f) inCover++;
                    if (u.order == ORD_DIG && u.dig < 1) ImGui::TextColored(ImVec4(1, 0.75f, 0.4f, 1), "Digging foxholes: %d%%", (int)(u.dig * 100));
                    else if (u.order == ORD_DIG) ImGui::TextColored(ImVec4(1, 0.75f, 0.4f, 1), "Dug in (foxholes)");
                    else if (u.order == ORD_COVER) ImGui::TextColored(ImVec4(0.5f, 0.85f, 1, 1), "In cover: %d of %d men", inCover, (int)u.troops.size());
                    else if (u.order == ORD_PRONE) ImGui::TextColored(ImVec4(0.6f, 0.85f, 1, 1), "Prone");
                }
                if (u.kind != UK_INF) {
                    ImGui::Text("Hull front %d mm @ %d deg (%d mm LOS)", (int)u.arm.hf.t, (int)u.arm.hf.a, (int)losThickness(u.arm.hf));
                    ImGui::Text("Hull side %d mm @ %d deg (%d mm LOS)", (int)u.arm.hs.t, (int)u.arm.hs.a, (int)losThickness(u.arm.hs));
                    if (u.arm.turret) ImGui::Text("Turret front %d mm @ %d deg", (int)u.arm.tf.t, (int)u.arm.tf.a);
                }
                if (u.kind == UK_VEHICLE && u.hasShape) {
                    // crew and module state, War Thunder style
                    std::string crew, mods;
                    for (auto& p : u.parts) {
                        if (!isCrew(p.type) && p.type != PA_ENGINE && p.type != PA_TRANSMISSION && p.type != PA_AMMO && p.type != PA_FUEL) continue;
                        std::string& dst = isCrew(p.type) ? crew : mods;
                        if (!dst.empty()) dst += ", ";
                        dst += PARTS[p.type].tag;
                        if (p.dead) dst += " (x)";
                    }
                    ImGui::TextWrapped("Crew: %s", crew.c_str());
                    ImGui::TextWrapped("Modules: %s", mods.c_str());
                    if (u.cargo > 0) ImGui::Text("Carrying %d infantry", u.cargo);
                    if (u.burnT > 0) ImGui::TextColored(ImVec4(1, 0.5f, 0.2f, 1), "ON FIRE");
                    if (u.immobile) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), "Immobilised");
                    if (u.gunOut) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), "Main gun unmanned");
                }
                ImGui::Text("Weapon: %s", u.w1 >= W_GUN1 ? gunName(u.w1 - W_GUN1 + 1, g.faction) : WEAPONS[u.w1].name);
                ImGui::Text("Penetration %d mm, range %d", (int)WEAPONS[u.w1].pen, (int)WEAPONS[u.w1].range);
                ImGui::Text("Speed %.2f tiles/s%s", u.speed, u.towed ? " (towed by truck)" : "");
            }
        }
        ImGui::TextWrapped("Right-click to move. Units fire on their own.");
        if (ImGui::Button("Deselect")) for (auto& u : g.units) u.selected = false;
    }
    ImGui::End();
}

// ------------------------------------------------------------------ logistics
static void logisticsWindow(App& a) {
    Game& g = a.g;
    ImGui::SetNextWindowPos(ImVec2(ui(240), ui(60)), uiCond("trains"));
    ImGui::SetNextWindowSize(ImVec2(ui(470), 0), uiCond("trains"));
    if (!ImGui::Begin("Trains & imports", &a.showLogistics)) { ImGui::End(); return; }
    ImGui::TextWrapped("Order a train of wagons. It arrives on the railway at the west edge and unloads each wagon into "
                       "the unloading platforms set to that cargo.");
    const char* st[] = {"At the depot - ready to order", "Dispatched", "Arriving", "Unloading", "Departing"};
    ImGui::Text("Train: %s", st[g.train.state]);
    if (g.train.state == 1) { ImGui::SameLine(); ImGui::Text("(%s)", fmtTime(g.train.timer).c_str()); }
    if (ImGui::BeginTable("ord", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Cargo", ImGuiTableColumnFlags_WidthFixed, 170);
        ImGui::TableSetupColumn("Price/unit");
        ImGui::TableSetupColumn("Per wagon");
        ImGui::TableSetupColumn("Wagons");
        ImGui::TableHeadersRow();
        for (int i = 1; i < I_COUNT; i++) {
            if (ITEMS[i].importPrice <= 0) continue;
            if (i >= I_GUN1 && i - I_GUN1 + 1 > g.tech.gunTier) continue;
            int* n = nullptr;
            for (auto& p : g.trainOrder) if (p.first == i) n = &p.second;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::ColorButton("##c", V4(ITEMS[i].col), ImGuiColorEditFlags_NoTooltip, ImVec2(ui(10), ui(10)));
            ImGui::SameLine();
            ImGui::Text("%s", itemName(i, g.faction));
            ImGui::TableNextColumn();
            ImGui::Text("%d", ITEMS[i].importPrice);
            ImGui::TableNextColumn();
            ImGui::Text("%d", ITEMS[i].wagonCap);
            ImGui::TableNextColumn();
            ImGui::PushID(i);
            int v = n ? *n : 0;
            if (ImGui::SmallButton("-") && v > 0) v--;
            ImGui::SameLine();
            ImGui::Text("%d", v);
            ImGui::SameLine();
            int total = 0;
            for (auto& p : g.trainOrder) total += p.second;
            if (ImGui::SmallButton("+") && total < 8) v++;
            ImGui::PopID();
            if (n) *n = v;
            else if (v > 0) g.trainOrder.push_back({(Item)i, v});
        }
        ImGui::EndTable();
    }
    int total = 0;
    for (auto& p : g.trainOrder) total += p.second;
    ImGui::Text("Wagons %d/8   Cost: %d %s (incl. 40 freight)", total, g.trainOrderCost(), currencyName(g.faction));
    ImGui::BeginDisabled(g.train.state != 0);
    if (ImGui::Button("Order train", ImVec2(ui(160), 0))) g.orderTrain();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox("Standing order (repeat)", &g.trainRepeat);
    ImGui::Separator();
    ImGui::Text("Platforms:");
    int np = 0;
    for (auto& b : g.buildings)
        if (b.alive && b.type == B_PLATFORM) {
            np++;
            itemRow(g, b.filter, b.out[b.filter], PLATFORM_CAP);
        }
    if (!np) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), "None yet! Build Unloading platforms next to the railway (x = 2).");
    ImGui::End();
}

// ------------------------------------------------------------------ labour
static void labourWindow(App& a) {
    Game& g = a.g;
    ImGui::SetNextWindowPos(ImVec2(ui(240), ui(120)), uiCond("labour"));
    if (!ImGui::Begin("Labour", &a.showLabour, ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::End(); return; }
    int need = g.workersNeeded();
    ImGui::Text("Factory workers employed: %d", g.workers);
    ImGui::Text("Workers needed by machines: %d", need);
    ImGui::Text("Workforce efficiency: %d%%", (int)(g.workEff() * 100));
    ImGui::TextDisabled("Wage: 2 %s per worker per minute", currencyName(g.faction));
    ImGui::Spacing();
    if (ImGui::Button("Hire 5 workers (40)")) {
        if (g.money >= 40) { g.money -= 40; g.workers += 5; }
        else g.notify("Not enough money.", Color(1, 0.5f, 0.4f));
    }
    ImGui::SameLine();
    if (ImGui::Button("Hire to match need")) {
        int miss = std::max(0, need - g.workers);
        int cost = miss * 8;
        if (miss == 0) g.notify("Already fully staffed.");
        else if (g.money >= cost) { g.money -= cost; g.workers += miss; }
        else g.notify("Not enough money (" + std::to_string(cost) + ").", Color(1, 0.5f, 0.4f));
    }
    if (ImGui::Button("Dismiss 5 workers") && g.workers >= 5) g.workers -= 5;
    ImGui::Separator();
    ImGui::TextWrapped("Machines without enough workers all slow down equally. Each production line also has its own "
                       "efficiency that improves as it keeps making the same thing.");
    ImGui::End();
}

// ------------------------------------------------------------------ armory
static void armoryWindow(App& a) {
    Game& g = a.g;
    ImGui::SetNextWindowPos(ImVec2(ui(240), ui(160)), uiCond("armory"));
    ImGui::SetNextWindowSize(ImVec2(ui(430), 0), uiCond("armory"));
    if (!ImGui::Begin("Armory & Recruitment", &a.showArmory)) { ImGui::End(); return; }
    ImGui::SeparatorText("Recruit (arms come from the armory stock)");
    bool de = g.faction == F_GERMANY;
    char l[256];
    for (int i = 0; i < (int)g.squads.size(); i++) {
        const SquadDesign& sd = g.squads[i];
        ItemCounts need{};
        squadItems(sd, need);
        std::string arms;
        bool have = true;
        for (int k = 1; k < I_COUNT; k++)
            if (need[k] > 0) {
                arms += (arms.empty() ? "" : " + ") + std::to_string(need[k]) + "x " + itemName(k, g.faction);
                if (g.stock[k] < need[k]) have = false;
            }
        std::string why = squadProblem(sd);
        snprintf(l, sizeof l, "%s - %d men\n%s + %d%s##sq%d", sd.name.c_str(), (int)sd.men.size(), why.empty() ? arms.c_str() : why.c_str(),
                 squadMoney(sd), have ? "" : "  (short of arms)", i);
        ImGui::BeginDisabled(!why.empty());
        if (ImGui::Button(l, ImVec2(ui(400), 0))) g.recruit(i);
        ImGui::EndDisabled();
    }
    if (ImGui::SmallButton("Design squads...")) { a.showDesign = true; a.bureauMode = 1; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("In the Design Bureau: place the men and hand out the weapons.");
    ImGui::SeparatorText("Motor pool");
    snprintf(l, sizeof l, "Buy truck (%s) - 250", de ? "Opel Blitz" : "ZiS-5");
    if (ImGui::Button(l, ImVec2(ui(400), 0))) g.buyTruck();
    ImGui::TextDisabled("Each truck tows one AT gun (4x faster). Trucks: %d, in use %d", g.trucks, g.trucksUsed);
    ImGui::SeparatorText("Armory stock");
    int shown = 0;
    for (int i = 1; i < I_COUNT; i++) {
        if (g.stock[i] <= 0) continue;
        shown++;
        ImGui::PushID(i);
        itemRow(g, i, g.stock[i]);
        ImGui::SameLine(ui(260));
        if (ImGui::SmallButton("Sell 1")) { g.stock[i]--; g.money += ITEMS[i].sellPrice; }
        ImGui::SameLine();
        if (ImGui::SmallButton("Sell all")) { g.money += ITEMS[i].sellPrice * g.stock[i]; g.stock[i] = 0; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%d each", ITEMS[i].sellPrice);
        ImGui::PopID();
    }
    if (!shown) ImGui::TextDisabled("Empty. Route belts with finished goods into the HQ.");
    ImGui::End();
}

// ------------------------------------------------------------------ intel
static void intelWindow(App& a) {
    Game& g = a.g;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - ui(340), ui(44)), uiCond("intel"));
    ImGui::SetNextWindowSize(ImVec2(ui(330), 0), uiCond("intel"));
    if (!ImGui::Begin("Intelligence report", &a.showIntel, ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::End(); return; }
    if (g.wave.active()) {
        std::string ws;
        for (auto& f : g.wave.fronts) ws += (ws.empty() ? "" : ", ") + std::to_string(f.number);
        ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "Fighting wave %s - %d enemies left", ws.c_str(), g.enemiesLeft());
        ImGui::TextDisabled("The next wave comes on schedule, beaten or not.");
    }
    ImGui::TextColored(ImVec4(1, 0.8f, 0.5f, 1), "Wave %d expected in %s", g.wave.number, fmtTime(g.wave.timer).c_str());
    ImGui::Text("Enemy: %s", factionName(g.enemyFaction));
    std::map<int, int> c;
    for (int e : g.wave.intel) c[e]++;
    for (auto& kv : c) {
        const EnemyDef& e = ENEMIES[kv.first];
        ImGui::BulletText("%dx %s", kv.second, enemyName(kv.first, g.enemyFaction));
        if (e.vehicle) {
            ArmorSet A = enemyArmor(kv.first, g.enemyFaction);
            ImGui::TextDisabled("     front %d@%d deg (%d LOS), side %d@%d deg, %s", (int)A.hf.t, (int)A.hf.a, (int)losThickness(A.hf),
                                (int)A.hs.t, (int)A.hs.a, WEAPONS[e.w1].name);
        }
    }
    int maxArmor = 0, maxSide = 0;
    for (int e : g.wave.intel)
        if (ENEMIES[e].vehicle) {
            ArmorSet A = enemyArmor(e, g.enemyFaction);
            maxArmor = std::max(maxArmor, (int)losThickness(A.hf));
            maxSide = std::max(maxSide, (int)losThickness(A.hs));
        }
    if (maxArmor > 0) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.7f, 0.85f, 1, 1), "You need %d+ mm penetration", maxArmor);
        ImGui::TextDisabled("(or hit them from the side: %d mm)", maxSide);
        ImGui::TextDisabled("Sloped plates may also bounce shells.");
    }
    if (!g.wave.active()) {
        ImGui::Spacing();
        if (ImGui::Button("We are ready - attack now")) {
            int bonus = (int)(g.wave.timer * 0.5f);
            g.money += bonus;
            g.notify("Early engagement bonus: " + std::to_string(bonus), Color(0.6f, 1, 0.6f));
            g.wave.timer = 0.01f;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Skip the wait. Bonus: half a coin per second skipped.");
    }
    ImGui::End();
}

// ------------------------------------------------------------------ help
static void helpWindow(App& a) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), uiCond("help"), ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ui(620), ui(560)), uiCond("help"));
    if (!ImGui::Begin("Help - Quick start", &a.showHelp)) { ImGui::End(); return; }
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Controls");
    ImGui::BulletText("WASD / arrows / middle-drag: pan.  Mouse wheel: zoom.");
    ImGui::BulletText("Q / E or Shift + middle-drag: rotate the camera.  PageUp / PageDown: tilt.  Home: reset the view.");
    ImGui::BulletText("Squads: each man finds his own place. Select a rifle squad and press Split squad, or select several and Merge squads.");
    ImGui::BulletText("Right-click: move (green markers show where each man goes). Right-drag: move and face the way you drag.");
    ImGui::BulletText("G: dig foxholes. V: take cover (or right-click next to rocks, walls, hedges, wrecks). Ctrl+right-click: just move.");
    ImGui::BulletText("Space: pause.  1 / 2 / 3: speed 1x / 2x / 4x.");
    ImGui::BulletText("Left click: select building / unit.  Drag: box-select units.");
    ImGui::BulletText("Right click: move selected units (or cancel building tool).");
    ImGui::BulletText("R: rotate placement.  X: bulldoze.  C: empty belts.  T: rally point.  Esc: cancel.");
    ImGui::BulletText("F1: help.  Belts: hold left mouse and drag to lay a line.");
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Your first carbines (before wave 1!)");
    ImGui::TextWrapped(
        "1. Build three Unloading platforms touching the railway (column 2). Click each: set cargo to Iron ore, Coal and Timber.\n"
        "2. Open Trains, order iron ore + coal + timber, tick 'Standing order'.\n"
        "3. Lay belts from the ore and coal platforms into a Blast furnace (belts pointing INTO a machine feed it).\n"
        "4. A belt leading AWAY from the furnace takes the steel. Send it to a Machine shop and set the recipe to Rifle barrel.\n"
        "5. Timber -> Woodshop -> Rifle stocks.\n"
        "6. Barrels + stocks -> Small arms workshop (Carbine) -> belt into the HQ.\n"
        "7. Armory window: recruit squads with 5 carbines each. Hire workers in Labour so machines run at full speed.");
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Armour");
    ImGui::TextWrapped(
        "Intel tells you what comes next. Rifles cannot hurt armour - you need AT rifles, then AT guns.\n"
        "Gun works makes barrels (steel + mechanical parts). Design an AT gun in the Design Bureau "
        "(barrel + wheels + shield plate + mechanical parts) and build it in an Assembly hall.\n"
        "Tanks need hull sections (plate -> bending press), track links and turret castings (foundry), "
        "road wheels (wheel shop, needs rubber), engines (engine works) and a gun.\n"
        "Inserters pick only what the target machine needs, so a mixed 'main belt' running past machines works.");
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Design Bureau");
    ImGui::TextWrapped(
        "Everything is drag and drop. Press '+ Vehicle' for an empty hull (or '+ Example' for a ready Panzer II / T-26), "
        "then drag crew, engine, gun, wheels or tyres, tracks (or none), turret and armour from the palette on the left onto the drawings.\n"
        "A machine gun fires only with a crewman beside it: drop it on him.\n"
        "Armour: drop a thickness chip on a plate (or inside the hull for all its plates), or click a plate and use the sliders in the Selected tab.\n"
        "'Infantry squads' (top left): place the men of a squad and drag weapons onto them; recruit it in the Armory.");
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "Combat");
    ImGui::TextWrapped(
        "Units fire automatically. Frontal armour is thicker - flank tanks with AT guns placed to the side. "
        "Trenches (front line only) protect infantry and gun crews. Trucks tow AT guns quickly into position. "
        "Every wave you survive brings money and new technology. If the HQ falls, the war is lost.");
    ImGui::End();
}

// ------------------------------------------------------------------ messages
static void messageLog(App& a) {
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    // bottom left, but to the right of the build palette so the two never overlap
    float x = ui(272), lh = ImGui::GetTextLineHeightWithSpacing();
    float y = io.DisplaySize.y - lh - ui(6);
    for (int i = (int)a.g.log.size() - 1; i >= 0; i--) {
        Message& m = a.g.log[i];
        float al = std::clamp(1.0f - (m.t - 12.0f) / 3.0f, 0.0f, 1.0f);
        if (al <= 0) continue;
        dl->AddText(ImVec2(x + 1, y + 1), IM_COL32(0, 0, 0, (int)(220 * al)), m.text.c_str());
        dl->AddText(ImVec2(x, y), U32(m.col.withA(al)), m.text.c_str());
        y -= lh;
    }
}

void drawUI(App& a) {
    Game& g = a.g;
    topBar(a);
    buildPalette(a);
    if (a.showIntel) intelWindow(a);
    if (a.showLogistics) logisticsWindow(a);
    if (a.showLabour) labourWindow(a);
    if (a.showArmory) armoryWindow(a);
    if (a.showDesign) designWindow(a);
    if (a.showHelp) helpWindow(a);
    if (a.showOptions) optionsWindow(a);
    inspector(a);
    messageLog(a);
    if (a.speed == 0) {
        ImGuiIO& io = ImGui::GetIO();
        const char* t = "PAUSED (Space)";
        ImVec2 ts = ImGui::CalcTextSize(t);
        ImGui::GetBackgroundDrawList()->AddText(ImVec2(io.DisplaySize.x * 0.5f - ts.x * 0.5f, ui(52)), IM_COL32(255, 220, 120, 255), t);
    }
    if (g.gameOver) {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("Defeat", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
        ImGui::PushFont(g_fontTitle);
        ImGui::TextColored(ImVec4(1, 0.3f, 0.25f, 1), "The headquarters has fallen.");
        ImGui::PopFont();
        ImGui::Text("Waves survived: %d", g.wavesSurvived);
        if (ImGui::Button("Main menu", ImVec2(ui(200), 0))) a.screen = SCR_MENU;
        ImGui::End();
    }
    if (g.victory && !g.victoryShown) {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::Begin("Victory", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
        ImGui::PushFont(g_fontTitle);
        ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "The enemy offensive is broken!");
        ImGui::PopFont();
        ImGui::Text("You held for 12 waves. Keep going for a high score?");
        if (ImGui::Button("Keep fighting", ImVec2(ui(200), 0))) g.victoryShown = true;
        ImGui::SameLine();
        if (ImGui::Button("Main menu", ImVec2(ui(200), 0))) a.screen = SCR_MENU;
        ImGui::End();
    }
}
