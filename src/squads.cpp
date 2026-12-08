// Infantry squads designed in the Design Bureau: put each man where he should stand in the formation and drag a
// weapon onto him (rifle, machine gun, anti-tank rifle). The squads are recruited in the Armory; every man takes
// his own weapon from the armory stock and fires it in battle.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "app.h"
#include "imgui.h"
#include "lang.h"

// ---------------------------------------------------------------- data
std::vector<SquadDesign> defaultSquads(Faction f) {
    bool de = f == F_GERMANY;
    SquadDesign r;
    r.name = tr(de ? N_("Grenadier squad") : N_("Rifle squad")); // the names become the player's own: in his language
    r.men = {{0, 0, W_RIFLE}, {-0.35f, 1, W_RIFLE}, {-0.35f, -1, W_RIFLE}, {-0.7f, 2, W_RIFLE}, {-0.7f, -2, W_RIFLE}};
    SquadDesign m;
    m.name = tr(de ? N_("MG 34 team") : N_("DP-27 MG team"));
    m.men = {{0, 0, W_MG}, {-0.3f, 0.75f, W_RIFLE}, {-0.3f, -0.75f, W_RIFLE}};
    SquadDesign t;
    t.name = tr(de ? N_("PzB 39 AT team") : N_("PTRD AT team"));
    t.men = {{0, 0, W_ATRIFLE}, {-0.3f, 0.75f, W_RIFLE}};
    return {r, m, t}; // keep this order: 0 rifles, 1 MG, 2 AT (the tests recruit by number)
}

static int weaponItem(int w) { return w == W_MG ? I_MG : (w == W_ATRIFLE ? I_ATRIFLE : I_RIFLE); }

int squadMoney(const SquadDesign& s) {
    int m = 10;
    for (auto& man : s.men) m += 10 + (man.weapon == W_MG ? 40 : (man.weapon == W_ATRIFLE ? 30 : 0));
    return m;
}

void squadItems(const SquadDesign& s, ItemCounts& need) {
    need.fill(0);
    for (auto& man : s.men) need[weaponItem(man.weapon)]++;
}

std::string squadProblem(const SquadDesign& s) {
    if (s.men.empty()) return tr("No men in it yet");
    if (s.men.size() > 10) return tr("At most 10 men in a squad");
    for (size_t i = 0; i < s.men.size(); i++)
        for (size_t j = i + 1; j < s.men.size(); j++)
            if (std::hypot(s.men[i].x - s.men[j].x, s.men[i].y - s.men[j].y) < 0.2f) return tr("Two men stand on the same spot");
    return "";
}

const char* infWeaponName(int w, Faction f) { return itemName(weaponItem(w), f); }

// ---------------------------------------------------------------- the editor
namespace {

struct SqItem { int kind = 0, weapon = W_RIFLE; }; // kind 0: a soldier, 1: a weapon (dropped on a man)
const float SNAP = 0.25f;
const float X0 = -3.0f, X1 = 1.5f, Y0 = -3.0f, Y1 = 3.0f; // formation area (tiles; x forward, y left)

struct SqEdit {
    int drag = -1;        // man being moved
    std::string msg;
    float msgT = 0;
    bool msgOk = false;
};
SqEdit Q;

ImU32 weaponCol(int w) {
    return w == W_MG ? IM_COL32(220, 160, 70, 255) : (w == W_ATRIFLE ? IM_COL32(210, 90, 80, 255) : IM_COL32(150, 190, 120, 255));
}
const char* weaponTag(int w) { return tr(w == W_MG ? N_("MG") : (w == W_ATRIFLE ? N_("AT") : N_("R"))); }
const char* roleName(int w) { return tr(w == W_MG ? N_("Machine gunner") : (w == W_ATRIFLE ? N_("Anti-tank rifleman") : N_("Rifleman"))); }

void say(const std::string& m, bool ok) { Q.msg = m; Q.msgT = 2.5f; Q.msgOk = ok; }

float snapq(float v) { return std::round(v / SNAP) * SNAP; }

// a palette chip: drag it into the formation
void chip(const char* label, SqItem it, const char* tip, Faction f, SquadDesign& sd) {
    ImGui::PushID(it.kind * 10 + it.weapon);
    ImVec2 c = ImGui::GetCursorScreenPos();
    float h = ImGui::GetFrameHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (it.kind == 0) dl->AddCircleFilled(ImVec2(c.x + h * 0.3f, c.y + h * 0.5f), h * 0.28f, weaponCol(it.weapon), 12);
    else dl->AddRectFilled(ImVec2(c.x, c.y + h * 0.4f), ImVec2(c.x + h * 0.6f, c.y + h * 0.6f), weaponCol(it.weapon), 2);
    ImGui::SetCursorScreenPos(ImVec2(c.x + h * 0.7f, c.y));
    bool click = ImGui::Button(label, ImVec2(-1, 0));
    if (ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("IA_SQ", &it, sizeof it);
        ImGui::Text("%s", label);
        ImGui::EndDragDropSource();
    }
    if (ImGui::IsItemHovered() && !ImGui::GetDragDropPayload()) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    if (click) { // a man at the first free place behind the others, carrying it
        if (sd.men.size() >= 10) { say(tr("At most 10 men in a squad"), false); return; }
        for (float x = 0; x >= X0; x -= 0.5f)
            for (float y : {0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 3.0f, -3.0f}) {
                bool taken = false;
                for (auto& m : sd.men) taken = taken || std::hypot(m.x - x, m.y - y) < 0.4f;
                if (taken) continue;
                sd.men.push_back({x, y, it.weapon});
                say(trf("%s added (%s)", roleName(it.weapon), infWeaponName(it.weapon, f)), true);
                return;
            }
    }
}

} // namespace

void squadEditor(App& a) {
    Game& g = a.g;
    ImGuiIO& io = ImGui::GetIO();
    if (g.my().squads.empty()) g.my().squads = defaultSquads(g.my().faction);
    a.squadSel = std::clamp(a.squadSel, 0, (int)g.my().squads.size() - 1);
    Q.msgT -= io.DeltaTime;

    // ---------------- left: squads and what can go into one
    ImGui::BeginChild("sqleft", ImVec2(ui(240), 0), ImGuiChildFlags_Borders);
    ImGui::TextDisabled("%s", tr("Squads"));
    for (int i = 0; i < (int)g.my().squads.size(); i++) {
        std::string l = g.my().squads[i].name + "##" + std::to_string(i);
        bool bad = !squadProblem(g.my().squads[i]).empty();
        ImGui::PushStyleColor(ImGuiCol_Text, bad ? ImVec4(0.75f, 0.55f, 0.5f, 1) : ImVec4(0.9f, 0.95f, 0.9f, 1));
        if (ImGui::Selectable(l.c_str(), a.squadSel == i)) a.squadSel = i;
        ImGui::PopStyleColor();
    }
    float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button(tr("+ New squad"), ImVec2(bw, 0))) {
        SquadDesign n;
        n.name = trf("New squad %d", (int)g.my().squads.size() + 1);
        g.my().squads.push_back(n);
        a.squadSel = (int)g.my().squads.size() - 1;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("An empty squad: drag soldiers into the formation, then weapons onto them."));
    ImGui::SameLine();
    if (ImGui::Button(tr("Duplicate##sq"), ImVec2(bw, 0))) {
        SquadDesign n = g.my().squads[a.squadSel];
        n.name += " mod.";
        g.my().squads.push_back(n);
        a.squadSel = (int)g.my().squads.size() - 1;
    }
    ImGui::BeginDisabled(g.my().squads.size() <= 1);
    if (ImGui::Button(tr("Delete squad"), ImVec2(-1, 0))) {
        a.deleteSquad(a.squadSel);
        a.squadSel = std::max(0, a.squadSel - 1);
    }
    ImGui::EndDisabled();
    SquadDesign& sd = g.my().squads[std::clamp(a.squadSel, 0, (int)g.my().squads.size() - 1)];
    ImGui::Separator();
    ImGui::TextDisabled("%s", tr("Palette: drag into the formation"));
    if (ImGui::CollapsingHeader(trw("Soldiers").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        chip(tr("Soldier with a rifle"), SqItem{0, W_RIFLE}, tr("A soldier with a rifle. Drop him where he should stand."), g.my().faction, sd);
        chip(tr("Machine gunner"), SqItem{0, W_MG}, tr("A soldier carrying a machine gun."), g.my().faction, sd);
        chip(tr("Anti-tank rifleman"), SqItem{0, W_ATRIFLE}, tr("A soldier carrying an anti-tank rifle."), g.my().faction, sd);
    }
    if (ImGui::CollapsingHeader(trw("Weapons").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextDisabled("%s", tr("Drop on a man to hand it to him"));
        std::string tip = trf("%s: every man with one adds a fifth of a full squad's rifle fire. Cheap.", infWeaponName(W_RIFLE, g.my().faction));
        chip(infWeaponName(W_RIFLE, g.my().faction), SqItem{1, W_RIFLE}, tip.c_str(), g.my().faction, sd);
        tip = trf("%s: a stream of fire that pins and cuts down infantry. +40 to recruit, and an MG from the armory.\n"
                  "If its gunner falls, a rifleman of the squad picks it up.", infWeaponName(W_MG, g.my().faction));
        chip(infWeaponName(W_MG, g.my().faction), SqItem{1, W_MG}, tip.c_str(), g.my().faction, sd);
        tip = trf("%s: punches through the thin armour of cars and light tanks. +30 to recruit.\n"
                  "Several in one squad fire together.", infWeaponName(W_ATRIFLE, g.my().faction));
        chip(infWeaponName(W_ATRIFLE, g.my().faction), SqItem{1, W_ATRIFLE}, tip.c_str(), g.my().faction, sd);
    }
    ImGui::EndChild();
    ImGui::SameLine();

    // ---------------- middle: the formation, seen from above (the front is up)
    float rightW = ui(330);
    ImGui::BeginChild("sqmid", ImVec2(ImGui::GetContentRegionAvail().x - rightW - 8, 0), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        char name[64];
        snprintf(name, sizeof name, "%s", sd.name.c_str());
        ImGui::SetNextItemWidth(ui(240));
        if (ImGui::InputText("##sqname", name, sizeof name)) sd.name = name;
        ImGui::SameLine();
        ImGui::TextDisabled("%s", trn((int)sd.men.size(), "%d man", "%d men").c_str());
    }
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float statusH = ui(30);
    ImVec2 o = ImGui::GetCursorScreenPos();
    ImVec2 sz(avail.x, avail.y - statusH);
    float sc = std::min(sz.x / (Y1 - Y0 + 0.6f), sz.y / (X1 - X0 + 0.6f));
    ImVec2 c0(o.x + sz.x * 0.5f, o.y + ui(10) + (X1 + 0.3f) * sc);
    auto toS = [&](float x, float y) { return ImVec2(c0.x - y * sc, c0.y - x * sc); };
    auto toF = [&](ImVec2 p, float& x, float& y) { x = (c0.y - p.y) / sc; y = (c0.x - p.x) / sc; };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(o, ImVec2(o.x + sz.x, o.y + sz.y), IM_COL32(48, 56, 42, 255));
    for (float x = X0; x <= X1 + 0.001f; x += SNAP)
        dl->AddLine(toS(x, Y0), toS(x, Y1), std::fabs(x - std::round(x)) < 0.01f ? IM_COL32(90, 104, 80, 255) : IM_COL32(64, 74, 58, 255), 1);
    for (float y = Y0; y <= Y1 + 0.001f; y += SNAP)
        dl->AddLine(toS(X0, y), toS(X1, y), std::fabs(y - std::round(y)) < 0.01f ? IM_COL32(90, 104, 80, 255) : IM_COL32(64, 74, 58, 255), 1);
    dl->AddText(ImVec2(toS(X1, 0).x - ui(40), toS(X1, 0).y - ui(2)), IM_COL32(220, 220, 180, 255), tr("^ the enemy ^"));
    dl->AddText(ImVec2(o.x + 6, o.y + sz.y - ui(20)), IM_COL32(170, 180, 160, 255), tr("1 square = a quarter of a map tile (about 1 m)"));
    // the squad leader's spot, which the squad moves to
    dl->AddCircle(toS(0, 0), 0.5f * sc, IM_COL32(200, 200, 150, 90), 24, 1);

    ImGui::SetCursorScreenPos(o);
    ImGui::InvisibleButton("formation", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    bool hovered = ImGui::IsItemHovered();
    ImVec2 mp = io.MousePos;
    float mx, my;
    toF(mp, mx, my);
    float manR = std::max(ui(9), 0.17f * sc);
    int hov = -1;
    for (int i = 0; i < (int)sd.men.size(); i++) {
        ImVec2 p = toS(sd.men[i].x, sd.men[i].y);
        if (std::hypot(p.x - mp.x, p.y - mp.y) < manR + 2) hov = i;
    }
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) Q.drag = hov;
    if (Q.drag >= 0 && Q.drag < (int)sd.men.size() && ImGui::IsItemActive()) {
        sd.men[Q.drag].x = std::clamp(snapq(mx), X0, X1);
        sd.men[Q.drag].y = std::clamp(snapq(my), Y0, Y1);
    }
    if (ImGui::IsItemDeactivated()) Q.drag = -1;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && hov >= 0) {
        say(trf("%s taken out of the squad", roleName(sd.men[hov].weapon)), true);
        sd.men.erase(sd.men.begin() + hov);
        hov = -1;
    }
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    bool carrying = pl && pl->IsDataType("IA_SQ");
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("IA_SQ")) {
            SqItem it = *(const SqItem*)p->Data;
            if (it.kind == 1 && hov >= 0) {
                sd.men[hov].weapon = it.weapon;
                say(trf("He carries the %s now", infWeaponName(it.weapon, g.my().faction)), true);
            } else if (sd.men.size() >= 10) say(tr("At most 10 men in a squad"), false);
            else {
                float x = std::clamp(snapq(mx), X0, X1), y = std::clamp(snapq(my), Y0, Y1);
                bool taken = false;
                for (auto& m : sd.men) taken = taken || std::hypot(m.x - x, m.y - y) < 0.2f;
                if (taken) say(tr("Someone stands there already"), false);
                else {
                    sd.men.push_back({x, y, it.weapon});
                    say(trf("%s placed", roleName(it.weapon)), true);
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
    // the men
    for (int i = 0; i < (int)sd.men.size(); i++) {
        const SquadMan& m = sd.men[i];
        ImVec2 p = toS(m.x, m.y);
        bool hi = i == hov || i == Q.drag;
        dl->AddCircleFilled(p, manR, weaponCol(m.weapon), 20);
        dl->AddCircle(p, manR, hi ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 20, 20, 255), 20, hi ? 2.5f : 1.2f);
        // the weapon he points forward
        float wl = m.weapon == W_ATRIFLE ? 0.38f : (m.weapon == W_MG ? 0.3f : 0.24f);
        dl->AddLine(ImVec2(p.x + manR * 0.35f, p.y - manR * 0.2f), ImVec2(p.x + manR * 0.35f, p.y - manR - wl * sc), IM_COL32(30, 30, 30, 255), std::max(2.0f, 0.03f * sc));
        const char* tag = weaponTag(m.weapon);
        ImVec2 ts = ImGui::CalcTextSize(tag);
        dl->AddText(ImVec2(p.x - ts.x * 0.5f, p.y - ts.y * 0.5f), IM_COL32(15, 15, 15, 255), tag);
        if (i == 0) dl->AddText(ImVec2(p.x + manR + 2, p.y - manR - 2), IM_COL32(230, 230, 190, 255), tr("leader"));
    }
    if (carrying && hovered) {
        SqItem it = *(const SqItem*)pl->Data;
        if (it.kind == 1 && hov >= 0) {
            ImVec2 p = toS(sd.men[hov].x, sd.men[hov].y);
            dl->AddCircle(p, manR + 4, IM_COL32(255, 235, 120, 255), 20, 3);
        } else {
            dl->AddCircle(toS(std::clamp(snapq(mx), X0, X1), std::clamp(snapq(my), Y0, Y1)), manR, IM_COL32(255, 255, 255, 200), 20, 2);
        }
    }
    if (hovered && hov >= 0 && !carrying && Q.drag < 0)
        ImGui::SetTooltip(tr("%s (%s)\nDrag to move him, right-click to take him out.\nDrop a weapon on him to swap his."), roleName(sd.men[hov].weapon),
                          infWeaponName(sd.men[hov].weapon, g.my().faction));
    if (sd.men.empty()) {
        const char* t = tr("Drag soldiers here from the palette");
        ImVec2 ts = ImGui::CalcTextSize(t);
        dl->AddText(ImVec2(o.x + (sz.x - ts.x) * 0.5f, o.y + sz.y * 0.5f), IM_COL32(230, 220, 160, 255), t);
    }
    dl->AddRect(o, ImVec2(o.x + sz.x, o.y + sz.y), IM_COL32(80, 90, 100, 255));
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + sz.y + 4));
    std::string why = squadProblem(sd);
    if (Q.msgT > 0) ImGui::TextColored(Q.msgOk ? ImVec4(0.6f, 0.9f, 1, 1) : ImVec4(1, 0.75f, 0.35f, 1), "%s", Q.msg.c_str());
    else if (why.empty()) ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "%s", tr("Ready: recruit it in the Armory."));
    else ImGui::TextColored(ImVec4(1, 0.45f, 0.35f, 1), "X %s", why.c_str());
    ImGui::EndChild();
    ImGui::SameLine();

    // ---------------- right: what it costs and what it can do
    ImGui::BeginChild("sqright", ImVec2(0, 0), ImGuiChildFlags_Borders);
    int n[4] = {};
    for (auto& m : sd.men) n[std::clamp(m.weapon, 0, 3)]++;
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "%s", tr("Recruiting one"));
    ImGui::Text("%d %s", squadMoney(sd), currencyName(g.my().faction));
    ItemCounts need{};
    squadItems(sd, need);
    for (int k = 1; k < I_COUNT; k++)
        if (need[k] > 0) {
            bool ok = g.my().stock[k] >= need[k];
            ImGui::TextColored(ok ? ImVec4(0.85f, 0.9f, 0.85f, 1) : ImVec4(1, 0.6f, 0.45f, 1), tr("%d x %s  (armory: %d)"), need[k], itemName(k, g.my().faction), g.my().stock[k]);
        }
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "%s", tr("In battle"));
    ImGui::Text(tr("Men %d, hit points %d"), (int)sd.men.size(), (int)sd.men.size() * 10);
    ImGui::Text(tr("Rifle fire: %d%% of a full squad"), n[W_RIFLE] * 20);
    if (n[W_MG]) ImGui::Text(tr("Machine guns: %d (each a full stream of fire)"), n[W_MG]);
    if (n[W_ATRIFLE]) ImGui::Text(tr("Anti-tank rifles: %d (pen %d mm)"), n[W_ATRIFLE], (int)WEAPONS[W_ATRIFLE].pen);
    ImGui::Text(tr("Target size %.2f"), std::clamp(0.45f + 0.07f * (float)sd.men.size(), 0.5f, 1.0f));
    ImGui::Spacing();
    ImGui::TextWrapped("%s", tr("The men keep the places you give them when the squad moves; the leader (the first man) is where you send it. "
                                "If a man with a machine gun or an anti-tank rifle falls, a rifleman picks it up."));
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", tr("Up to 10 men. Drag to move, right-click to take one out."));
    ImGui::PopStyleColor();
    ImGui::EndChild();
}
