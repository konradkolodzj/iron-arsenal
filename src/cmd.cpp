// Players' orders (Game::exec), their bytes for the network, and the state hash that checks the two copies agree.
#include "cmd.h"

#include <algorithm>
#include <cmath>

#include "lang.h"

// ============================================================ bytes
void writeCmd(ByteWriter& w, const Cmd& c) {
    w.u8(c.type); w.u8(c.side);
    w.i32(c.a); w.i32(c.b); w.i32(c.x); w.i32(c.y); w.i32(c.dir);
    w.f32(c.fx); w.f32(c.fy); w.f32(c.fz);
    w.i32((int32_t)c.ids.size());
    for (int32_t id : c.ids) w.i32(id);
    w.bytes(c.blob);
}

bool readCmd(ByteReader& r, Cmd& c) {
    c.type = r.u8(); c.side = r.u8();
    c.a = r.i32(); c.b = r.i32(); c.x = r.i32(); c.y = r.i32(); c.dir = r.i32();
    c.fx = r.f32(); c.fy = r.f32(); c.fz = r.f32();
    int n = r.count(4096);
    c.ids.resize(n);
    for (int i = 0; i < n; i++) c.ids[i] = r.i32();
    c.blob = r.bytes();
    return !r.bad && c.type < CMD_COUNT && c.side < 2;
}

static void writeBody(ByteWriter& w, const Body& b) {
    w.i32((int32_t)b.side.size());
    for (auto& p : b.side) { w.f32(p.u); w.f32(p.v); w.f32(p.t); }
    w.i32((int32_t)b.cross.size());
    for (auto& p : b.cross) { w.f32(p.u); w.f32(p.v); w.f32(p.t); }
}
static void readBody(ByteReader& r, Body& b) {
    b.side.resize(r.count(256));
    for (auto& p : b.side) { p.u = r.f32(); p.v = r.f32(); p.t = r.f32(); }
    b.cross.resize(r.count(256));
    for (auto& p : b.cross) { p.u = r.f32(); p.v = r.f32(); p.t = r.f32(); }
}

// every field of a Design (a new field must be added here too, or the other computer builds a different tank:
// the "design bytes round trip" check of --mptest catches a forgotten one only if it changes the stats)
void writeDesign(ByteWriter& w, const Design& d) {
    w.u8(1); // format
    w.str(d.name);
    w.i32(d.kind); w.i32(d.gun); w.u8(d.coaxMG);
    w.i32(d.tracks); w.i32(d.roadWheels); w.i32(d.wheelStyle);
    w.i32((int32_t)d.wheelX.size());
    for (float x : d.wheelX) w.f32(x);
    w.i32((int32_t)d.wheelT.size());
    for (int t : d.wheelT) w.i32(t);
    w.i32(d.rollers); w.i32(d.susp); w.i32(d.engine);
    const Blueprint& b = d.bp;
    w.f32(b.len); w.f32(b.wid); w.f32(b.lowH); w.f32(b.upH);
    w.f32(b.aUFP); w.f32(b.aLFP); w.f32(b.aSide); w.f32(b.aRear); w.f32(b.aRearL);
    w.u8(b.openTop);
    w.i32(b.turret); w.f32(b.tx); w.f32(b.tLen); w.f32(b.tWid); w.f32(b.tH);
    w.f32(b.aTF); w.f32(b.aTS); w.f32(b.aTR);
    for (int i = 0; i < PL_COUNT; i++) w.f32(b.thick[i]);
    w.i32((int32_t)b.parts.size());
    for (auto& p : b.parts) { w.i32(p.type); w.f32(p.x); w.f32(p.y); w.f32(p.z); }
    writeBody(w, b.hull);
    writeBody(w, b.tur);
    w.f32(b.trackH); w.f32(b.gunZ);
    w.i32(d.atWheels); w.i32(d.shield);
    w.f32(d.shieldA); w.f32(d.shieldW); w.f32(d.shieldH);
    w.u8(d.splitTrail);
}

bool readDesign(ByteReader& r, Design& d) {
    d = Design();
    if (r.u8() != 1) return false;
    d.name = r.str();
    d.kind = (DKind)std::clamp(r.i32(), 0, 2); d.gun = r.i32(); d.coaxMG = r.u8() != 0;
    d.tracks = r.i32(); d.roadWheels = r.i32(); d.wheelStyle = r.i32();
    d.wheelX.resize(r.count(64));
    for (auto& x : d.wheelX) x = r.f32();
    d.wheelT.resize(r.count(64));
    for (auto& t : d.wheelT) t = r.i32();
    d.rollers = r.i32(); d.susp = r.i32(); d.engine = r.i32();
    Blueprint& b = d.bp;
    b.len = r.f32(); b.wid = r.f32(); b.lowH = r.f32(); b.upH = r.f32();
    b.aUFP = r.f32(); b.aLFP = r.f32(); b.aSide = r.f32(); b.aRear = r.f32(); b.aRearL = r.f32();
    b.openTop = r.u8() != 0;
    b.turret = r.i32(); b.tx = r.f32(); b.tLen = r.f32(); b.tWid = r.f32(); b.tH = r.f32();
    b.aTF = r.f32(); b.aTS = r.f32(); b.aTR = r.f32();
    for (int i = 0; i < PL_COUNT; i++) b.thick[i] = r.f32();
    b.parts.resize(r.count(256));
    for (auto& p : b.parts) { p.type = r.i32(); p.x = r.f32(); p.y = r.f32(); p.z = r.f32(); }
    readBody(r, b.hull);
    readBody(r, b.tur);
    b.trackH = r.f32(); b.gunZ = r.f32();
    d.atWheels = r.i32(); d.shield = r.i32();
    d.shieldA = r.f32(); d.shieldW = r.f32(); d.shieldH = r.f32();
    d.splitTrail = r.u8() != 0;
    // never trust the numbers that index tables
    d.gun = std::clamp(d.gun, 0, 5);
    d.tracks = std::clamp(d.tracks, 0, (int)TR_NONE);
    d.wheelStyle = std::clamp(d.wheelStyle, 0, WHEEL_TYPES - 1);
    for (auto& t : d.wheelT) t = std::clamp(t, 0, WHEEL_TYPES - 1);
    d.susp = std::clamp(d.susp, 0, 2);
    d.engine = std::clamp(d.engine, 0, ENGINE_COUNT - 1);
    b.turret = std::clamp(b.turret, 0, (int)TB_CAST);
    for (auto& p : b.parts) p.type = std::clamp(p.type, 0, PA_COUNT - 1);
    return !r.bad;
}

void writeSquad(ByteWriter& w, const SquadDesign& s) {
    w.u8(1);
    w.str(s.name);
    w.i32((int32_t)s.men.size());
    for (auto& m : s.men) { w.f32(m.x); w.f32(m.y); w.i32(m.weapon); }
}

bool readSquad(ByteReader& r, SquadDesign& s) {
    s = SquadDesign();
    if (r.u8() != 1) return false;
    s.name = r.str();
    s.men.resize(r.count(32));
    for (auto& m : s.men) {
        m.x = r.f32(); m.y = r.f32();
        m.weapon = r.i32();
        if (m.weapon != W_RIFLE && m.weapon != W_MG && m.weapon != W_ATRIFLE) m.weapon = W_RIFLE;
    }
    return !r.bad;
}

std::vector<uint8_t> designBytes(const Design& d) { ByteWriter w; writeDesign(w, d); return w.b; }
std::vector<uint8_t> squadBytes(const SquadDesign& s) { ByteWriter w; writeSquad(w, s); return w.b; }

// ============================================================ orders
// the building of side s on tile (x, y), or -1
static int ownBuilding(const Game& g, int s, int x, int y) {
    int i = g.at(x, y);
    return i >= 0 && g.buildings[i].alive && g.buildings[i].owner == s ? i : -1;
}

// the units of side s among ids, as indices (gone or foreign ones left out)
static std::vector<int> ownUnits(const Game& g, int s, const std::vector<int32_t>& ids) {
    std::vector<int> out;
    for (int32_t id : ids) {
        int i = g.unitIndex(id);
        if (i >= 0 && g.units[i].team == s && std::find(out.begin(), out.end(), i) == out.end()) out.push_back(i);
    }
    return out;
}

void Game::exec(const Cmd& c) {
    const int s = c.side & 1;
    Side& S = sd[s];
    if (gameOver && c.type != CMD_PAUSE) return;
    const Color bad(1, 0.5f, 0.4f), info(0.8f, 0.9f, 1), good(0.7f, 0.9f, 0.7f);
    switch (c.type) {
        case CMD_PLACE: {
            if (c.a <= B_NONE || c.a >= B_COUNT || c.a == B_HQ) break;
            if (canPlace((BType)c.a, c.x, c.y, c.dir & 3, nullptr, s)) place((BType)c.a, c.x, c.y, c.dir & 3, false, s);
            break;
        }
        case CMD_ROTATE: {
            int i = ownBuilding(*this, s, c.x, c.y);
            if (i >= 0 && buildings[i].type == c.a && (c.a == B_BELT || c.a == B_INSERTER)) buildings[i].dir = c.dir & 3;
            break;
        }
        case CMD_DEMOLISH: {
            int i = ownBuilding(*this, s, c.x, c.y);
            if (i >= 0 && buildings[i].type != B_HQ) demolish(i, true);
            break;
        }
        case CMD_CLEARBELT: {
            int i = ownBuilding(*this, s, c.x, c.y);
            if (i < 0 || buildings[i].type != B_BELT) break;
            int n = c.a ? clearBeltLine(i) : clearBelt(i);
            if (c.a) notify(s, trf("Line emptied: %d items back to the HQ.", n), info);
            break;
        }
        case CMD_CLEARALL: {
            int n = 0;
            for (int i = 0; i < (int)buildings.size(); i++)
                if (buildings[i].alive && buildings[i].owner == s && buildings[i].type == B_BELT) n += clearBelt(i);
            notify(s, trf("Emptied all belts: %d items back to the HQ.", n), info);
            break;
        }
        case CMD_RECIPE: {
            int i = ownBuilding(*this, s, c.x, c.y);
            if (i < 0 || !isMachine(buildings[i].type) || buildings[i].type == B_ASSEMBLY) break;
            Building& b = buildings[i];
            auto rs = recipesFor(b.type);
            if (std::find(rs.begin(), rs.end(), c.a) == rs.end() || RECIPES[c.a].gunTier > S.tech.gunTier || b.recipe == c.a) break;
            b.recipe = c.a;
            b.limit = defaultLimit(RECIPES[c.a].out);
            b.working = false;
            b.progress = 0;
            b.prodEff = 0.6f;
            b.in.fill(0);
            break;
        }
        case CMD_BUILDDESIGN: {
            int i = ownBuilding(*this, s, c.x, c.y);
            if (i < 0 || buildings[i].type != B_ASSEMBLY || c.a < -1 || c.a >= (int)S.designs.size()) break;
            Building& b = buildings[i];
            if (b.design != c.a) { b.prodEff = 0.6f; b.working = false; b.progress = 0; }
            b.design = c.a;
            break;
        }
        case CMD_LIMIT: {
            int i = ownBuilding(*this, s, c.x, c.y);
            if (i >= 0 && isMachine(buildings[i].type)) buildings[i].limit = std::clamp(c.a, 0, 200);
            break;
        }
        case CMD_FILTER: {
            int i = ownBuilding(*this, s, c.x, c.y);
            if (i >= 0 && buildings[i].type == B_PLATFORM && c.a > 0 && c.a < I_COUNT && ITEMS[c.a].importPrice > 0) buildings[i].filter = (Item)c.a;
            break;
        }
        case CMD_TRAINADD: {
            if (c.a <= 0 || c.a >= I_COUNT || ITEMS[c.a].importPrice <= 0) break;
            int total = 0;
            for (auto& p : S.trainOrder) total += p.second;
            int add = std::clamp(c.b, -8, 8);
            if (add > 0) add = std::min(add, 8 - total);
            if (add == 0) break;
            bool found = false;
            for (auto& p : S.trainOrder)
                if (p.first == c.a) { p.second = std::max(0, p.second + add); found = true; }
            if (!found && add > 0) S.trainOrder.push_back({(Item)c.a, add});
            break;
        }
        case CMD_TRAINREPEAT: S.trainRepeat = c.a != 0; break;
        case CMD_TRAINGO: orderTrain(false, s); break;
        case CMD_RECRUIT: recruit(c.a, s); break;
        case CMD_TRUCK: buyTruck(s); break;
        case CMD_HIRE: {
            int need = workersNeeded(s);
            if (c.a == 0) {
                if (S.money >= 40) { S.money -= 40; S.workers += 5; }
                else notify(s, tr("Not enough money."), bad);
            } else if (c.a == 1) {
                int miss = std::max(0, need - S.workers), cost = miss * 8;
                if (miss == 0) notify(s, tr("Already fully staffed."), Color(1, 1, 1));
                else if (S.money >= cost) { S.money -= cost; S.workers += miss; }
                else notify(s, trf("Not enough money (%d).", cost), bad);
            } else if (c.a == 2 && S.workers >= 5) S.workers -= 5;
            break;
        }
        case CMD_SELL: {
            if (c.a <= 0 || c.a >= I_COUNT) break;
            int n = c.b < 0 ? S.stock[c.a] : std::min(c.b, S.stock[c.a]);
            S.stock[c.a] -= n;
            S.money += n * ITEMS[c.a].sellPrice;
            break;
        }
        case CMD_RESEARCH: if (versus) startResearch(s, c.a); break;
        case CMD_RALLY:
            if (c.fx >= 0 && c.fy >= 0 && c.fx < MAP_W && c.fy < MAP_H) {
                S.rallyX = c.fx; S.rallyY = c.fy;
                notify(s, tr("Rally point set. New units will gather there."), Color(1, 1, 1));
            }
            break;
        case CMD_MOVE: {
            auto us = ownUnits(*this, s, c.ids);
            moveOrder(s, us, c.fx, c.fy, (c.a & 1) != 0, c.fz, (c.a & 2) != 0);
            for (int i : us) units[i].running = (c.a & 4) != 0 && units[i].kind == UK_INF && units[i].hasMove;
            break;
        }
        case CMD_STANCE: {
            int st = std::clamp((int)c.a, (int)ST_AUTO, (int)ST_PRONE);
            int n = 0;
            for (int i : ownUnits(*this, s, c.ids)) {
                Unit& u = units[i];
                if (u.kind != UK_INF) continue;
                u.stance = st;
                if (st != ST_AUTO && u.order == ORD_PRONE) u.order = ORD_NONE; // the stance replaces "go prone"
                n++;
            }
            static const char* names[4] = {N_("Stance: the men decide"), N_("Stance: stand"), N_("Stance: crouch"), N_("Stance: prone")};
            if (n) notify(s, tr(names[st]), Color(0.8f, 0.9f, 1));
            break;
        }
        case CMD_FIREMODE: {
            int fm = std::clamp((int)c.a, (int)FM_FREE, (int)FM_HOLD);
            int n = 0;
            for (int i : ownUnits(*this, s, c.ids)) { units[i].fireMode = fm; n++; }
            static const char* names[3] = {N_("Fire at will"), N_("Return fire only"), N_("Hold fire")};
            if (n) notify(s, tr(names[fm]), Color(0.8f, 0.9f, 1));
            break;
        }
        case CMD_AMMO: {
            int am = std::clamp((int)c.a, (int)AM_AUTO, (int)AM_HE);
            int n = 0;
            for (int i : ownUnits(*this, s, c.ids))
                if (units[i].w1 >= W_GUN1) { units[i].ammo = am; n++; }
            static const char* names[3] = {N_("Ammunition: by target (AP for armour, HE for the rest)"), N_("Ammunition: AP"), N_("Ammunition: HE")};
            if (n) notify(s, tr(names[am]), Color(0.8f, 0.9f, 1));
            break;
        }
        case CMD_STOP:
            for (int i : ownUnits(*this, s, c.ids)) {
                Unit& u = units[i];
                u.hasMove = u.hasFace = u.running = false;
                u.hasPost = true; u.postX = u.x; u.postY = u.y;
            }
            break;
        case CMD_DIRECT: {
            auto us = ownUnits(*this, s, c.ids);
            if (us.empty()) break;
            for (auto& u : units) // one unit at a time per player
                if (u.team == s && u.dc && (c.a == 0 || u.id != units[us[0]].id)) { u.dc = false; u.dcFire = 0; u.dcMx = u.dcMy = 0; u.running = false; }
            Unit& u = units[us[0]];
            if (c.a) {
                if (u.towed && u.moving) break;
                u.dc = true;
                clearOrder(u);
                u.hasMove = u.hasFace = false;
                u.dcAx = u.x + std::cos(u.turret) * 3; u.dcAy = u.y + std::sin(u.turret) * 3;
                u.dcMx = u.dcMy = 0; u.dcFire = 0; u.dcSprint = false;
            }
            break;
        }
        case CMD_DRIVE: {
            auto us = ownUnits(*this, s, c.ids);
            if (us.empty() || !units[us[0]].dc) break;
            Unit& u = units[us[0]];
            u.dcMx = std::clamp(c.fx, -1.0f, 1.0f);
            u.dcMy = std::clamp(c.fy, -1.0f, 1.0f);
            u.dcAx = std::clamp(c.x / 100.0f, 0.0f, (float)MAP_W);
            u.dcAy = std::clamp(c.y / 100.0f, 0.0f, (float)MAP_H);
            u.dcFire = c.a & 3;
            u.dcSprint = c.b != 0;
            break;
        }
        case CMD_DIG: {
            int n = 0, inTrench = 0;
            for (int i : ownUnits(*this, s, c.ids)) {
                if (units[i].kind != UK_INF) continue;
                if (orderDig(i)) n++;
                else inTrench++;
            }
            if (n) notify(s, n == 1 ? std::string(tr("Digging foxholes.")) : trn(n, "%d squad digging foxholes.", "%d squads digging foxholes."), Color(1, 0.8f, 0.5f));
            else if (inTrench) notify(s, tr("Already in a trench."), Color(1, 0.6f, 0.4f));
            break;
        }
        case CMD_COVER: {
            int cover = 0, prone = 0;
            for (int i : ownUnits(*this, s, c.ids)) {
                if (units[i].kind != UK_INF) continue;
                if (takeCover(i)) cover++; else prone++;
            }
            if (cover + prone == 0) break;
            if (prone && !cover) notify(s, tr("No cover nearby - the men go prone."), Color(0.6f, 0.85f, 1));
            else notify(s, tr("Taking cover."), Color(0.6f, 0.85f, 1));
            break;
        }
        case CMD_SPLIT: {
            auto us = ownUnits(*this, s, c.ids);
            if (us.size() == 1 && splitSquad(us[0])) notify(s, tr("Squad split: the new half moves out to the flank."), good);
            break;
        }
        case CMD_MERGE: {
            auto us = ownUnits(*this, s, c.ids);
            if (us.size() < 2) break;
            if (mergeSquads(us)) notify(s, tr("Squads merged."), good);
            else notify(s, tr("Can't merge: a squad has at most 10 men."), Color(1, 0.6f, 0.4f));
            break;
        }
        case CMD_DESIGN: {
            Design d;
            ByteReader r(c.blob);
            if (!readDesign(r, d)) break;
            if (c.a >= 0 && c.a < (int)S.designs.size()) S.designs[c.a] = d;
            else if (c.a == (int)S.designs.size() && S.designs.size() < 64) S.designs.push_back(d);
            break;
        }
        case CMD_DESIGNDEL: deleteDesign(s, c.a); break;
        case CMD_SQUAD: {
            SquadDesign q;
            ByteReader r(c.blob);
            if (!readSquad(r, q)) break;
            if (c.a >= 0 && c.a < (int)S.squads.size()) S.squads[c.a] = q;
            else if (c.a == (int)S.squads.size() && S.squads.size() < 64) S.squads.push_back(q);
            break;
        }
        case CMD_SQUADDEL:
            if (c.a >= 0 && c.a < (int)S.squads.size() && S.squads.size() > 1) S.squads.erase(S.squads.begin() + c.a);
            break;
        case CMD_PAUSE:
            if (!versus || paused == (c.a != 0)) break;
            paused = c.a != 0;
            for (int k = 0; k < 2; k++)
                notify(k, paused ? (k == s ? tr("You paused the game.") : tr("The other player paused the game."))
                                 : (k == s ? tr("You resumed the game.") : tr("The other player resumed the game.")), Color(1, 0.85f, 0.5f));
            break;
        case CMD_SURRENDER:
            if (!versus) break;
            gameOver = true;
            winner = 1 - s;
            notify(s, tr("You gave up the fight."), Color(1, 0.3f, 0.25f));
            notify(1 - s, tr("The enemy has given up!"), Color(0.5f, 1, 0.5f));
            break;
        case CMD_EARLYWAVE:
            if (versus || wave.active() || wave.timer <= 0.01f) break;
            {
                int bonus = (int)(wave.timer * 0.5f);
                S.money += bonus;
                notify(s, trf("Early engagement bonus: %d", bonus), Color(0.6f, 1, 0.6f));
                wave.timer = 0.01f;
            }
            break;
        default: break;
    }
}

// Send units to (px, py): infantry sent right next to cover takes cover there, like in Call to Arms (plain = just
// move); the rest form a line abreast across the direction of the move (faced: across `ang`).
void Game::moveOrder(int s, const std::vector<int>& us, float px, float py, bool faced, float ang, bool plain) {
    px = std::clamp(px, 0.5f, MAP_W - 0.5f);
    py = std::clamp(py, 0.5f, MAP_H - 0.5f);
    std::vector<int> inf, sel;
    for (int i : us) (units[i].kind == UK_INF ? inf : sel).push_back(i);
    bool cover = false;
    if (!plain && !faced && !inf.empty()) {
        std::vector<CoverObj> objs;
        gatherCover(objs);
        for (auto& o : objs) if (std::hypot(o.x - px, o.y - py) < 1.3f) { cover = true; break; }
    }
    if (cover) {
        int n = orderCover(inf, px, py, 3.5f);
        ftexts.push_back({px, py, 0.8f, n > 0 ? tr("Take cover") : tr("No cover - prone"), Color(0.6f, 0.85f, 1)});
    } else sel.insert(sel.end(), inf.begin(), inf.end());
    if (sel.empty()) return;
    float fa = moveFacing(sel, px, py, faced, ang);
    std::vector<std::pair<float, float>> dst;
    formation(sel, px, py, fa, dst);
    for (size_t k = 0; k < sel.size(); k++) {
        Unit& u = units[sel[k]];
        clearOrder(u);
        u.mx = dst[k].first; u.my = dst[k].second;
        u.hasMove = true;
        u.hasPost = false;
        u.hasFace = faced;
        u.faceAng = fa;
    }
    ftexts.push_back({px, py, 0.8f, faced ? tr("Move & face") : tr("Move"), Color(0.6f, 1, 0.6f)});
    (void)s;
}

// which way a group faces when sent somewhere: the way it moves (or the right-drag)
float Game::moveFacing(const std::vector<int>& sel, float px, float py, bool faced, float ang) const {
    if (faced || sel.empty()) return ang;
    float cx = 0, cy = 0;
    for (int i : sel) { cx += units[i].x; cy += units[i].y; }
    cx /= sel.size(); cy /= sel.size();
    return std::hypot(px - cx, py - cy) > 0.5f ? std::atan2(py - cy, px - cx) : units[sel[0]].facing;
}

// ============================================================ state hash
namespace {
struct Hasher {
    uint32_t h = 2166136261u;
    void bytes(const void* p, size_t n) {
        const uint8_t* c = (const uint8_t*)p;
        for (size_t i = 0; i < n; i++) { h ^= c[i]; h *= 16777619u; }
    }
    void i(int64_t v) { int32_t x = (int32_t)v; bytes(&x, 4); }
    void f(float v) { bytes(&v, 4); }
};
}

uint32_t stateHash(const Game& g, std::vector<std::pair<std::string, uint32_t>>* parts) {
    Hasher all;
    auto mark = [&](const char* name, Hasher& h) {
        all.i(h.h);
        if (parts) parts->push_back({name, h.h});
    };
    {
        Hasher h;
        h.f(g.time); h.i(g.nextUnitId); h.i(g.gameOver); h.i(g.winner); h.i(g.paused);
        std::mt19937 r = g.rng; // a copy: drawing from it shows where the real one stands
        h.i((int64_t)r()); h.i((int64_t)r());
        mark("time+rng", h);
    }
    for (int s = 0; s < 2; s++) {
        Hasher h;
        const Side& S = g.sd[s];
        h.i(S.money); h.f(S.moneyAcc); h.i(S.workers); h.i(S.trucks); h.i(S.trucksUsed);
        for (int k = 0; k < I_COUNT; k++) h.i(S.stock[k]);
        h.i(S.research); h.f(S.researchLeft); h.i(S.researched); h.i(S.grants); h.i(S.tech.gunTier);
        h.i(S.train.state); h.f(S.train.y); h.f(S.train.timer); h.i(S.trainRepeat);
        for (auto& p : S.trainOrder) { h.i(p.first); h.i(p.second); }
        h.f(S.rallyX); h.f(S.rallyY);
        for (auto& d : S.designs) { auto b = designBytes(d); h.bytes(b.data(), b.size()); }
        for (auto& q : S.squads) { auto b = squadBytes(q); h.bytes(b.data(), b.size()); }
        mark(s == 0 ? "side 0" : "side 1", h);
    }
    {
        Hasher h;
        for (auto& b : g.buildings) {
            h.i(b.alive);
            if (!b.alive) continue;
            h.i(b.type); h.i(b.owner); h.i(b.x); h.i(b.y); h.i(b.dir); h.f(b.hp);
            h.i(b.recipe); h.i(b.design); h.f(b.progress); h.i(b.working); h.f(b.prodEff); h.i(b.limit); h.i(b.filter);
            for (int k = 0; k < I_COUNT; k++) { h.i(b.in[k]); h.i(b.out[k]); }
            for (int l = 0; l < 2; l++) for (auto& it : b.lane[l]) { h.i(it.item); h.f(it.pos); }
            h.i(b.held); h.f(b.armT);
        }
        mark("buildings", h);
    }
    {
        Hasher h;
        for (auto& u : g.units) {
            h.i(u.id); h.i(u.team); h.i(u.alive); h.f(u.x); h.f(u.y); h.f(u.facing); h.f(u.turret);
            h.i(u.stance); h.i(u.fireMode); h.i(u.ammo); h.i(u.dc); h.i(u.men);
            h.f(u.hp); h.i(u.men); h.i(u.target); h.i(u.targetB); h.i(u.hasMove); h.f(u.mx); h.f(u.my);
            h.f(u.rl1); h.f(u.rl2); h.f(u.rl3); h.i(u.order); h.f(u.dig); h.i(u.crewAlive); h.f(u.burnT);
            for (auto& m : u.troops) { h.f(m.x); h.f(m.y); }
        }
        mark("units", h);
    }
    {
        Hasher h;
        h.i((int64_t)g.wrecks.size()); h.i((int64_t)g.foxholes.size()); h.i((int64_t)g.fallen.size());
        for (auto& f : g.foxholes) { h.f(f.x); h.f(f.y); h.f(f.depth); h.i(f.owner); }
        mark("field", h);
    }
    return all.h;
}
