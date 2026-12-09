// Versus: two players on one battlefield. The two computers talk directly (net.h: UDP hole punching, no server
// of our own); each runs the whole simulation and the lockstep (lockstep.h) keeps the two copies the same.
// Here: the session, the lobby where the codes are exchanged, the Design Bureau's drafts, and the versus windows.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>

#include "app.h"
#include "imgui.h"
#include "lang.h"
#include "lockstep.h"
#include "net.h"

// both games must have this, the same operating system and the same build of the simulation
// (2: the C runtime is linked into the exe and its FMA3 maths is off, see main(): results differ from 1)
static const char* VS_VERSION = "2";

static std::string platformName() {
    std::string p =
#if defined(_WIN32)
        "windows";
#elif defined(__APPLE__)
        "macos";
#elif defined(__linux__)
        "linux";
#else
        "other";
#endif
#if defined(_MSC_VER)
    p += "-msvc";
#elif defined(__clang__)
    p += "-clang";
#elif defined(__GNUC__)
    p += "-gcc";
#endif
    p += sizeof(void*) == 8 ? "-64" : "-32";
    return p;
}

static double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

enum VsPhase { VP_SETUP, VP_HANDSHAKE, VP_PLAYING, VP_ENDED };

struct Versus {
    NetLink net;
    Lockstep ls;
    bool hosting = false;
    int phase = VP_SETUP;
    Faction faction = F_GERMANY;  // the host's side
    char code[4096] = "";         // the code pasted in the lobby
    bool helloSent = false, helloOk = false;
    double connectedAt = 0;
    std::string problem;          // why the game can't start (English, translated when shown)
    std::string pasteError;       // the pasted code was refused (paste again)
    float acc = 0, waitTime = 0;
    bool otherLeft = false, lost = false;
    std::string desyncFile;
    // the Design Bureau's drafts: what this player has sent (= the simulation's designs once those orders ran)
    std::vector<Design> sentDesigns;
    std::vector<SquadDesign> sentSquads;
    int draftTick = 0;            // the last design order runs at this tick
    double draftSent = -1;
};

static void flush(Versus& v) {
    for (auto& m : v.ls.out) v.net.send(m);
    v.ls.out.clear();
}

// codes pasted from a chat: no spaces or line breaks
static std::string cleanCode(const char* s) {
    std::string r;
    for (; *s; s++)
        if ((unsigned char)*s > ' ') r += *s;
    return r;
}

static void beginGame(App& a, Faction f0, unsigned seed, int side, int delay) {
    Versus& v = *a.vs;
    a.startVersus(f0, seed, side);
    v.ls.start(side, delay);
    v.phase = VP_PLAYING;
    v.acc = 0;
    a.showLobby = false;
}

// the network: messages in, the start of the game, messages out
static void pump(App& a) {
    Versus& v = *a.vs;
    double now = nowSec();
    v.net.poll(now);
    NetState st = v.net.state();
    if (st == NET_CONNECTED && !v.helloSent) {
        ByteWriter w;
        w.u8(MSG_HELLO);
        w.u32(LS_PROTOCOL);
        w.str(VS_VERSION);
        w.str(platformName());
        v.net.send(w.b);
        v.helloSent = true;
        v.connectedAt = now;
        if (v.phase == VP_SETUP) v.phase = VP_HANDSHAKE;
    }
    std::vector<uint8_t> msg;
    while (v.net.receive(msg)) {
        if (msg.empty()) continue;
        uint8_t type = msg[0];
        if (type == MSG_HELLO) {
            ByteReader r(msg);
            r.u8();
            uint32_t proto = r.u32();
            std::string ver = r.str(), plat = r.str();
            if (proto != LS_PROTOCOL || ver != VS_VERSION)
                v.problem = N_("The other player has a different version of Iron Arsenal. Both players need the same version.");
            else if (plat != platformName())
                v.problem = N_("The other player runs Iron Arsenal on a different system. A versus game needs the same system on both "
                               "computers, or the two simulations would drift apart.");
            else v.helloOk = true;
            if (!v.problem.empty()) v.phase = VP_ENDED;
        } else if (type == MSG_START) {
            ByteReader r(msg);
            r.u8();
            uint32_t seed = r.u32();
            int f0 = r.u8(), d = r.u8();
            if (v.hosting || v.phase != VP_HANDSHAKE || !v.helloOk) continue;
            if (!r.done() || f0 > 1 || d < 1 || d > 30) {
                v.problem = N_("The other game sent something this one does not understand.");
                v.phase = VP_ENDED;
                continue;
            }
            beginGame(a, (Faction)f0, seed, 1, d);
        } else if (type == MSG_BYE) {
            v.otherLeft = true;
        } else if (v.phase == VP_PLAYING) {
            if (!v.ls.receive(msg)) v.ls.bad = true;
        }
    }
    // host: start once the other game has said hello and the round trip has been measured
    if (v.hosting && v.phase == VP_HANDSHAKE && v.helloOk && (v.net.rtt() > 0 || now - v.connectedAt > 2.0)) {
        std::random_device rd;
        uint32_t seed = rd() ^ (uint32_t)(now * 1000.0);
        if (seed == 0) seed = 1;
        int d = lockstepDelay(v.net.rtt());
        ByteWriter w;
        w.u8(MSG_START);
        w.u32(seed);
        w.u8((uint8_t)v.faction);
        w.u8((uint8_t)d);
        v.net.send(w.b);
        beginGame(a, v.faction, seed, 0, d);
    }
    if (st == NET_FAILED || st == NET_CLOSED) v.lost = true;
    flush(v);
}

static void leaveVersus(App& a) {
    if (a.vs) {
        if (a.vs->net.state() == NET_CONNECTED) {
            ByteWriter w;
            w.u8(MSG_BYE);
            a.vs->net.send(w.b);
            a.vs->net.poll(nowSec());
        }
        a.vs->net.close();
        delete a.vs;
        a.vs = nullptr;
    }
    a.showLobby = false;
    a.leaveConfirm = false;
    a.screen = SCR_MENU;
}

// ------------------------------------------------------------------ App
void App::cmd(Cmd c) {
    c.side = (uint8_t)g.me;
    if (!g.versus) { g.exec(c); return; }
    if (!vs || vs->phase != VP_PLAYING) return;
    vs->ls.local(std::move(c));
}

void App::startVersus(Faction f0, unsigned seed, int me) {
    g.initVersus(f0, seed);
    g.me = me;
    screen = SCR_GAME;
    speed = 1;
    tool = B_NONE;
    bulldoze = false;
    clearMode = false;
    rallyMode = false;
    selB = -1;
    designSel = 0;
    squadSel = 0;
    markers.clear();
    showIntel = false;
    showResearch = true;
    showHelp = false;
    leaveConfirm = false;
    limitEditB = -1;
    draftDesigns = g.my().designs;
    draftSquads = g.my().squads;
    drafting = false;
    if (vs) {
        vs->sentDesigns = g.my().designs;
        vs->sentSquads = g.my().squads;
        vs->draftTick = 0;
    }
    cam.zoom = 0.85f;
    lookHome();
}

void App::lookHome() {
    cam.centerOn(g.sideX(g.me, 36), g.sideY(g.me, 26));
    cam.yaw = 0.7853982f + (g.me == 1 ? PI_F : 0.0f);
    cam.pitch = 0.72f;
}

void App::deleteDesign(int i) {
    if (!g.versus || !drafting) { cmd(makeCmd(CMD_DESIGNDEL, i)); return; }
    // versus: g.my().designs holds the drafts now
    auto& d = g.my().designs;
    if (i < 0 || i >= (int)d.size() || d.size() <= 1) return;
    d.erase(d.begin() + i);
    if (vs && i < (int)vs->sentDesigns.size()) {
        vs->sentDesigns.erase(vs->sentDesigns.begin() + i);
        cmd(makeCmd(CMD_DESIGNDEL, i));
        vs->draftTick = vs->ls.nextOrderTick();
    }
}

void App::deleteSquad(int i) {
    if (!g.versus || !drafting) { cmd(makeCmd(CMD_SQUADDEL, i)); return; }
    auto& q = g.my().squads;
    if (i < 0 || i >= (int)q.size() || q.size() <= 1) return;
    q.erase(q.begin() + i);
    if (vs && i < (int)vs->sentSquads.size()) {
        vs->sentSquads.erase(vs->sentSquads.begin() + i);
        cmd(makeCmd(CMD_SQUADDEL, i));
        vs->draftTick = vs->ls.nextOrderTick();
    }
}

// ------------------------------------------------------------------ drafts
void beginDrafts(App& a) {
    if (!a.g.versus || !a.vs || a.drafting) return;
    std::swap(a.g.my().designs, a.draftDesigns);
    std::swap(a.g.my().squads, a.draftSquads);
    a.drafting = true;
}

// the drafts that changed go out as orders (a few times a second while being edited)
template <class T, class Bytes, class Read>
static bool syncList(App& a, std::vector<T>& draft, std::vector<T>& sent, int setType, Bytes bytes, Read read) {
    bool any = false;
    for (int i = 0; i < (int)draft.size() && i < 64; i++) {
        std::vector<uint8_t> b = bytes(draft[i]);
        if (i < (int)sent.size() && b == bytes(sent[i])) continue;
        T back;
        ByteReader r(b);
        if (!read(r, back)) continue;
        draft[i] = back; // what the other game will have
        Cmd c = makeCmd(setType, i);
        c.blob = std::move(b);
        if (i < (int)sent.size()) sent[i] = back;
        else if (i == (int)sent.size()) sent.push_back(back);
        else continue;
        a.cmd(std::move(c));
        any = true;
    }
    return any;
}

void endDrafts(App& a) {
    if (!a.drafting) return;
    Game& g = a.g;
    std::swap(g.my().designs, a.draftDesigns);
    std::swap(g.my().squads, a.draftSquads);
    a.drafting = false;
    Versus& v = *a.vs;
    if (v.phase != VP_PLAYING) return;
    double now = nowSec();
    bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (now - v.draftSent > 0.3 || !held) {
        bool any = syncList(a, a.draftDesigns, v.sentDesigns, CMD_DESIGN, designBytes, readDesign);
        any = syncList(a, a.draftSquads, v.sentSquads, CMD_SQUAD, squadBytes, readSquad) || any;
        if (any) {
            v.draftSent = now;
            v.draftTick = v.ls.nextOrderTick();
        }
    }
    // an order the simulation refused (a design still in production, say): start again from what it has
    if (v.ls.done >= v.draftTick && !held) {
        auto same = [](const auto& x, const auto& y, auto bytes) {
            if (x.size() != y.size()) return false;
            for (size_t i = 0; i < x.size(); i++)
                if (bytes(x[i]) != bytes(y[i])) return false;
            return true;
        };
        if (!same(v.sentDesigns, g.my().designs, designBytes)) {
            v.sentDesigns = a.draftDesigns = g.my().designs;
            a.designSel = std::clamp(a.designSel, 0, (int)a.draftDesigns.size() - 1);
        }
        if (!same(v.sentSquads, g.my().squads, squadBytes)) {
            v.sentSquads = a.draftSquads = g.my().squads;
            a.squadSel = std::clamp(a.squadSel, 0, (int)a.draftSquads.size() - 1);
        }
    }
}

// ------------------------------------------------------------------ the game's ticks
static void saveDesync(App& a) {
    Versus& v = *a.vs;
    char name[64];
    std::snprintf(name, sizeof name, "desync_side%d.log", a.g.me);
    FILE* f = std::fopen(name, "w");
    if (!f) return;
    std::fprintf(f, "Iron Arsenal versus: the two games differed after tick %d (this is side %d)\n", v.ls.desyncTick, a.g.me);
    for (auto& p : v.ls.desyncParts) std::fprintf(f, "%-12s %08x\n", p.first.c_str(), p.second);
    std::fclose(f);
    v.desyncFile = name;
}

int g_vsTickLimit = 0; // the self-test: stop at this tick (0: never)

void versusFrame(App& a, float dt) {
    if (!a.vs) return;
    Versus& v = *a.vs;
    pump(a);
    if (v.phase != VP_PLAYING) return;
    if (v.ls.desyncTick >= 0 && v.desyncFile.empty()) saveDesync(a);
    if (v.lost || v.otherLeft || v.ls.bad || v.ls.desyncTick >= 0) {
        v.waitTime = 0;
        return;
    }
    v.acc = std::min(v.acc + dt, 0.5f);
    int steps = 0;
    while (steps < 8 && (v.acc >= LS_TICK || v.ls.behind()) && v.ls.canStep()) {
        if (g_vsTickLimit > 0 && v.ls.done >= g_vsTickLimit) break;
        v.ls.step(a.g);
        v.acc = std::max(0.0f, v.acc - LS_TICK);
        steps++;
    }
    bool waiting = !v.ls.canStep() && v.acc >= LS_TICK;
    v.waitTime = waiting ? v.waitTime + dt : 0;
    flush(v);
}

// ------------------------------------------------------------------ windows
void versusTopBar(App& a) {
    Game& g = a.g;
    const Side& S = g.my();
    if (S.research >= 0) {
        float tot = RESEARCH[S.research].time;
        ImGui::TextColored(ImVec4(0.6f, 0.85f, 1, 1), tr("Research: %s %d%%"), researchName(S.research, S.faction).c_str(),
                           (int)(100 * (1 - S.researchLeft / tot)));
    } else {
        ImGui::TextColored(ImVec4(0.65f, 0.65f, 0.6f, 1), "%s", tr("No research"));
    }
    if (ImGui::IsItemClicked()) a.showResearch = true;
    ImGui::SameLine(0, ui(24));
    int n = S.grants + 1;
    float next = GRANT_FIRST + GRANT_INTERVAL * (n - 1) - g.time;
    ImGui::TextColored(ImVec4(1, 0.8f, 0.5f, 1), tr("Ministry grant (%d) in %s"), 250 + 100 * n, fmtTime(next).c_str());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Every few minutes the ministry sends both sides money,\nand the state funding grows a little each time."));
    ImGui::SameLine(0, ui(24));
    if (a.vs) {
        int ms = (int)a.vs->net.rtt();
        ImGui::TextColored(ms > 250 ? ImVec4(1, 0.6f, 0.4f, 1) : ImVec4(0.7f, 0.8f, 0.7f, 1), tr("Ping %d ms"), ms);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(tr("Orders take effect %d ms after you give them (the same moment on both computers)."),
                              (int)(a.vs->ls.delay * LS_TICK * 1000));
        ImGui::SameLine(0, ui(24));
    }
    if (ImGui::SmallButton(g.paused ? tr("Resume") : tr("Pause"))) a.cmd(makeCmd(CMD_PAUSE, g.paused ? 0 : 1));
    ImGui::SameLine();
    if (ImGui::SmallButton(tr("Give up"))) a.leaveConfirm = true;
    ImGui::SameLine(0, ui(24));
}

static const char* researchHelp(int r) {
    switch (r) {
        case RS_HALFTRACK: return tr("Half-track running gear in the Design Bureau: fast, carries infantry.");
        case RS_GUN2: case RS_GUN5: return tr("A heavier gun for tanks and AT guns.");
        case RS_MEDIUM: return tr("Medium hulls and torsion bar suspension.");
        case RS_GUN3: return tr("A heavier gun, and cast turrets.");
        case RS_GUN4: return tr("A heavier gun, and wide tracks.");
        case RS_HEAVY: return tr("Heavy hulls and large turrets.");
        default: return "";
    }
}

void researchWindow(App& a) {
    Game& g = a.g;
    const Side& S = g.my();
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - ui(380), ui(44)), uiCond("research"));
    ImGui::SetNextWindowSizeConstraints(ImVec2(ui(370), 0), ImVec2(ui(370), io.DisplaySize.y));
    if (!ImGui::Begin(trw("Research").c_str(), &a.showResearch, ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::End(); return; }
    ImGui::TextWrapped("%s", tr("New weapons cost money and time. One project at a time; what you research applies at once "
                                "to the Design Bureau."));
    if (S.research >= 0) {
        float tot = RESEARCH[S.research].time;
        ImGui::Text(tr("In progress: %s"), researchName(S.research, S.faction).c_str());
        ImGui::ProgressBar(1 - S.researchLeft / tot, ImVec2(-1, 0), fmtTime(S.researchLeft).c_str());
    }
    ImGui::Separator();
    const char* cur = currencyName(S.faction);
    for (int r = 0; r < RS_COUNT; r++) {
        const ResearchDef& R = RESEARCH[r];
        ImGui::PushID(r);
        std::string name = researchName(r, S.faction);
        bool done = (S.researched >> r) & 1u;
        bool locked = R.needs >= 0 && !((S.researched >> R.needs) & 1u);
        ImVec4 col = done ? ImVec4(0.5f, 1, 0.5f, 1) : (S.research == r ? ImVec4(0.6f, 0.85f, 1, 1) : (locked ? ImVec4(0.6f, 0.6f, 0.58f, 1) : ImVec4(1, 0.92f, 0.75f, 1)));
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(col, "%s", name.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", researchHelp(r));
        ImGui::Indent(ui(14));
        if (done) {
            ImGui::TextDisabled("%s", tr("Done"));
        } else if (S.research == r) {
            ImGui::TextDisabled("%s", tr("In progress"));
        } else if (locked) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextDisabled(tr("Needs: %s"), researchName(R.needs, S.faction).c_str());
            ImGui::PopTextWrapPos();
        } else {
            ImGui::BeginDisabled(S.research >= 0 || S.money < R.cost);
            std::string l = trf("Research: %d %s, %s", R.cost, cur, fmtTime(R.time).c_str());
            if (ImGui::SmallButton(l.c_str())) a.cmd(makeCmd(CMD_RESEARCH, r));
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", researchHelp(r));
        }
        ImGui::Unindent(ui(14));
        ImGui::PopID();
    }
    ImGui::End();
}

static void centre(ImVec2 pivot = ImVec2(0.5f, 0.5f)) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, pivot);
}

static void banner(const char* t, ImU32 col, float y) {
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 ts = ImGui::CalcTextSize(t);
    ImGui::GetForegroundDrawList()->AddText(ImVec2(io.DisplaySize.x * 0.5f - ts.x * 0.5f, y), col, t);
}

void versusOverlay(App& a) {
    if (!a.vs) return;
    Versus& v = *a.vs;
    Game& g = a.g;
    if (g.paused && !g.gameOver) banner(tr("PAUSED - either player can resume (Space)"), IM_COL32(255, 220, 120, 255), ui(52));
    if (v.waitTime > 1.0f && !g.gameOver)
        banner(trf("Waiting for the other player... (%d s)", (int)v.net.silence(nowSec())).c_str(), IM_COL32(255, 190, 120, 255), ui(70));
    const char* title = nullptr;
    std::string text;
    ImVec4 col(1, 0.4f, 0.3f, 1);
    if (g.gameOver) {
        bool won = g.winner == g.me;
        title = won ? tr("VICTORY") : tr("DEFEAT");
        col = won ? ImVec4(0.5f, 1, 0.5f, 1) : ImVec4(1, 0.3f, 0.25f, 1);
        text = trf("Battle time %s", fmtTime(g.time).c_str());
    } else if (v.ls.desyncTick >= 0) {
        title = tr("Out of step");
        text = trf("The two games no longer show the same battle (after tick %d). This is a bug in Iron Arsenal: "
                   "please send %s from both computers to the developer.", v.ls.desyncTick, v.desyncFile.c_str());
    } else if (v.ls.bad) {
        title = tr("Connection lost");
        text = tr("The other game sent something this one does not understand.");
    } else if (v.otherLeft) {
        title = tr("The other player left");
        text = tr("The other player went back to the main menu.");
    } else if (v.lost) {
        title = tr("Connection lost");
        text = v.net.error().empty() ? std::string(tr("The other computer stopped answering.")) : std::string(tr(v.net.error()));
    }
    if (title) {
        centre();
        ImGui::Begin("##vsend", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration);
        ImGui::PushFont(g_fontTitle);
        ImGui::TextColored(col, "%s", title);
        ImGui::PopFont();
        ImGui::PushTextWrapPos(ui(460));
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button(tr("Main menu"), ImVec2(ui(200), 0))) leaveVersus(a);
        ImGui::End();
        return;
    }
    if (a.leaveConfirm) {
        centre();
        ImGui::Begin(trw("Give up?").c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse);
        ImGui::TextUnformatted(tr("Give up the fight? The other player wins."));
        if (ImGui::Button(tr("Give up"), ImVec2(ui(160), 0))) {
            a.cmd(makeCmd(CMD_SURRENDER));
            a.leaveConfirm = false;
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Keep fighting"), ImVec2(ui(160), 0))) a.leaveConfirm = false;
        ImGui::End();
    }
}

// ------------------------------------------------------------------ lobby
static void codeBox(const std::string& code) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.09f, 0.08f, 1));
    ImGui::BeginChild("##code", ImVec2(-1, ui(86)), true);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(code.c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (ImGui::Button(tr("Copy code"), ImVec2(ui(180), 0))) ImGui::SetClipboardText(code.c_str());
}

static bool pasteBox(Versus& v) {
    ImGui::SetNextItemWidth(-ui(100));
    if (ImGui::InputText("##paste", v.code, sizeof v.code)) v.pasteError.clear();
    ImGui::SameLine();
    if (ImGui::Button(tr("Paste"), ImVec2(-1, 0))) {
        const char* c = ImGui::GetClipboardText();
        if (c) {
            std::strncpy(v.code, c, sizeof v.code - 1);
            v.code[sizeof v.code - 1] = 0;
            v.pasteError.clear();
        }
    }
    if (!v.pasteError.empty()) ImGui::TextColored(ImVec4(1, 0.55f, 0.4f, 1), "%s", tr(v.pasteError));
    return cleanCode(v.code).size() > 0;
}

void lobbyWindow(App& a) {
    static int hostFaction = F_GERMANY;
    if (a.vs) pump(a);
    if (!a.showLobby) return; // (the game started)
    centre();
    ImGui::SetNextWindowSize(ImVec2(ui(640), 0));
    bool open = true;
    ImGui::Begin(trw("Multiplayer").c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PushTextWrapPos(0);
    if (!a.vs) {
        ImGui::TextUnformatted(tr("Play against another person over the internet. No server is needed: the two games connect "
                                  "directly. You swap two codes over any chat: the host sends an invitation code, the other "
                                  "player answers with a reply code."));
        ImGui::Spacing();
        ImGui::TextUnformatted(tr("Both factories stand on one battlefield, facing each other. Destroy the enemy headquarters. "
                                  "New weapons come from research, paid with money."));
        ImGui::Separator();
        ImGui::TextUnformatted(tr("Your side if you host:"));
        ImGui::RadioButton(tr("Germany"), &hostFaction, F_GERMANY);
        ImGui::SameLine();
        ImGui::RadioButton(tr("Soviet Union"), &hostFaction, F_USSR);
        if (ImGui::Button(tr("Host a game"), ImVec2(ui(200), 0))) {
            a.vs = new Versus();
            a.vs->hosting = true;
            a.vs->faction = (Faction)hostFaction;
            if (!a.vs->net.host()) a.vs->problem = a.vs->net.error();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Join a game"), ImVec2(ui(200), 0))) {
            a.vs = new Versus();
            a.vs->hosting = false;
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Back"), ImVec2(ui(150), 0))) open = false;
    } else {
        Versus& v = *a.vs;
        NetState st = v.net.state();
        bool failed = st == NET_FAILED || (st == NET_CLOSED && v.phase != VP_PLAYING) || !v.problem.empty();
        ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", v.hosting ? tr("Hosting a game") : tr("Joining a game"));
        if (v.hosting) ImGui::Text(tr("You play: %s"), v.faction == F_GERMANY ? tr("Germany") : tr("Soviet Union"));
        ImGui::Separator();
        if (failed) {
            std::string why = !v.problem.empty() ? v.problem : v.net.error();
            ImGui::TextColored(ImVec4(1, 0.45f, 0.35f, 1), "%s", why.empty() ? tr("The connection failed.") : tr(why));
            ImGui::TextUnformatted(tr("If both players are behind strict routers (some mobile and office networks), a direct "
                                      "connection may not be possible."));
            if (ImGui::Button(tr("Try again"), ImVec2(ui(200), 0))) {
                delete a.vs;
                a.vs = nullptr;
            }
        } else if (st == NET_GATHERING) {
            ImGui::TextUnformatted(tr("Finding your internet address..."));
        } else if (st == NET_CONNECTED) {
            ImGui::TextColored(ImVec4(0.5f, 1, 0.5f, 1), "%s", v.hosting ? tr("Connected. Starting the battle...")
                                                                        : tr("Connected. Waiting for the host to start..."));
        } else if (v.hosting) {
            ImGui::TextUnformatted(tr("1. Send this invitation code to the other player (by any chat):"));
            codeBox(v.net.localCode());
            if (!v.net.publicAddress())
                ImGui::TextColored(ImVec4(1, 0.7f, 0.4f, 1), "%s",
                                   tr("Your internet address could not be found (no answer from the STUN server). Only a player "
                                      "on the same network can join."));
            ImGui::Spacing();
            if (st == NET_CONNECTING) {
                ImGui::TextUnformatted(tr("Connecting..."));
            } else {
                ImGui::TextUnformatted(tr("2. Paste the reply code the other player sends back:"));
                bool have = pasteBox(v);
                ImGui::BeginDisabled(!have);
                if (ImGui::Button(tr("Connect"), ImVec2(ui(200), 0)) && !v.net.accept(cleanCode(v.code))) v.pasteError = v.net.error();
                ImGui::EndDisabled();
            }
        } else if (st == NET_IDLE) {
            ImGui::TextUnformatted(tr("1. Paste the invitation code the host sent you:"));
            bool have = pasteBox(v);
            ImGui::BeginDisabled(!have);
            if (ImGui::Button(tr("Join"), ImVec2(ui(200), 0)) && !v.net.join(cleanCode(v.code))) {
                std::string e = v.net.error(), keep = v.code;
                delete a.vs; // (a refused code: a fresh link, and the code stays there to be corrected)
                a.vs = new Versus();
                a.vs->pasteError = e.empty() ? N_("That code is not a valid Iron Arsenal code.") : e;
                std::strncpy(a.vs->code, keep.c_str(), sizeof a.vs->code - 1);
            }
            ImGui::EndDisabled();
        } else {
            ImGui::TextUnformatted(tr("2. Send this reply code back to the host. The battle starts when they enter it:"));
            codeBox(v.net.localCode());
            if (!v.net.publicAddress())
                ImGui::TextColored(ImVec4(1, 0.7f, 0.4f, 1), "%s",
                                   tr("Your internet address could not be found (no answer from the STUN server). Only a player "
                                      "on the same network can join."));
            ImGui::TextUnformatted(tr("Waiting for the host..."));
        }
        ImGui::Separator();
        if (ImGui::Button(tr("Cancel"), ImVec2(ui(150), 0))) {
            delete a.vs;
            a.vs = nullptr;
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::End();
    if (!open) {
        if (a.vs) { delete a.vs; a.vs = nullptr; }
        a.showLobby = false;
    }
}

// ------------------------------------------------------------------ the lobby's steps for the self-test (autotest.cpp)
bool vsTestHost(App& a, Faction f) {
    a.vs = new Versus();
    a.vs->hosting = true;
    a.vs->faction = f;
    a.showLobby = true;
    return a.vs->net.host();
}
bool vsTestJoin(App& a, const std::string& code) {
    a.vs = new Versus();
    a.showLobby = true;
    return a.vs->net.join(cleanCode(code.c_str()));
}
bool vsTestAccept(App& a, const std::string& code) { return a.vs->net.accept(cleanCode(code.c_str())); }
void vsTestPump(App& a) { if (a.vs) pump(a); }
void vsTestLeave(App& a) { leaveVersus(a); }
bool vsTestInStep(App& a) { return a.vs && !a.vs->ls.bad && a.vs->ls.desyncTick < 0; }
std::string vsTestStatus(App& a, bool& playing, bool& failed, int& done, int& matched) {
    playing = failed = false;
    done = matched = 0;
    if (!a.vs) return "no session";
    Versus& v = *a.vs;
    playing = v.phase == VP_PLAYING;
    failed = v.lost || v.otherLeft || v.ls.bad || v.ls.desyncTick >= 0 || !v.problem.empty() || v.net.state() == NET_FAILED;
    done = v.ls.done;
    matched = v.ls.hashesMatched;
    char buf[256];
    std::snprintf(buf, sizeof buf, "net %d rtt %.0f ms delay %d, tick %d (other's to %d), hashes matched %d, desync %d, bad %d, lost %d, left %d%s%s",
                  (int)v.net.state(), v.net.rtt(), v.ls.delay, v.ls.done, v.ls.got, v.ls.hashesMatched, v.ls.desyncTick, (int)v.ls.bad,
                  (int)v.lost, (int)v.otherLeft, v.problem.empty() && v.net.error().empty() ? "" : ": ",
                  !v.problem.empty() ? v.problem.c_str() : v.net.error().c_str());
    return buf;
}
std::string vsTestCode(App& a) { return a.vs && (a.vs->net.state() == NET_READY || a.vs->net.state() == NET_CONNECTING) ? a.vs->net.localCode() : ""; }
